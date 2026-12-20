"""Mock Telegram DC (abridged transport + MTProto 2.0 server side) + tiny SOCKS5 proxy, for host tests. Uses real Telethon TL objects."""
import gzip, hashlib, os, socket, struct, threading, time, random
from telethon.crypto import AES
from telethon.extensions import BinaryReader
from telethon.tl import types as T, functions as F
from telethon.tl.core import MessageContainer, GzipPacked, RpcResult
from telethon.tl.tlobject import TLObject
import scenario

def sha256(*a): return hashlib.sha256(b"".join(a)).digest()

def calc_key(auth_key, msg_key, client):
    x = 0 if client else 8
    a = sha256(msg_key, auth_key[x:x + 36]); b = sha256(auth_key[x + 40:x + 76], msg_key)
    return a[:8] + b[8:24] + a[24:32], b[:8] + a[8:24] + b[24:32]

def recv_exact(s, n):
    b = b""
    while len(b) < n:
        c = s.recv(n - len(b))
        if not c: raise EOFError
        b += c
    return b

class Mock:
    def __init__(self, data, flood_first_send=False, force_gzip=True):
        self.data = data; self.auth_key = os.urandom(256); self.key_id = hashlib.sha1(self.auth_key).digest()[-8:]
        self.salt = struct.unpack("<q", os.urandom(8))[0]; self.sends = []; self.requests = []; self.flood_first_send = flood_first_send
        self.force_gzip = force_gzip; self.sock = socket.socket(); self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind(("127.0.0.1", 0)); self.sock.listen(5); self.port = self.sock.getsockname()[1]; self.next_id = 1000; self.errors = []
        self.time_skew = 0; self.conns = 0; self.bad_time = 0
        threading.Thread(target=self.accept, daemon=True).start()

    def accept(self):
        while True:
            c, _ = self.sock.accept(); self.conns += 1
            threading.Thread(target=self.serve, args=(c,), daemon=True).start()

    # --- framing
    def send_frame(self, c, payload):
        w = len(payload) // 4
        c.sendall((bytes([w]) if w < 0x7f else b"\x7f" + w.to_bytes(3, "little")) + payload)

    def enc(self, session, body, seq, mid=None):
        mid = mid or (((int(time.time()) + self.time_skew) << 32) | (random.randrange(1 << 20) << 2) | 1)
        inner = struct.pack("<qqqii", self.salt, session, mid, seq, len(body)) + body
        pad = 12 + (-(len(inner) + 12)) % 16
        plain = inner + os.urandom(pad)
        mk = sha256(self.auth_key[88 + 8:88 + 8 + 32], plain)[8:24]
        k, iv = calc_key(self.auth_key, mk, False)
        return self.key_id + mk + AES.encrypt_ige(plain, k, iv)

    def serve(self, c):
        try:
            if recv_exact(c, 1) != b"\xef": return
            session = None; seq = 1; first = True
            while True:
                h = recv_exact(c, 1)[0]; w = h if h != 0x7f else int.from_bytes(recv_exact(c, 3), "little")
                data = recv_exact(c, w * 4)
                assert data[:8] == self.key_id, "bad key id"
                mk = data[8:24]; k, iv = calc_key(self.auth_key, mk, True)
                plain = AES.decrypt_ige(data[24:], k, iv)
                assert sha256(self.auth_key[88:88 + 32], plain)[8:24] == mk, "msg_key mismatch (client crypto)"
                salt, sess, mid, sn, ln = struct.unpack("<qqqii", plain[:32]); body = plain[32:32 + ln]
                session = sess
                if sn % 2 == 0:       # ack etc.
                    continue
                srv_now = int(time.time()) + self.time_skew
                if abs((mid >> 32) - srv_now) > 300:
                    code = 17 if (mid >> 32) > srv_now else 16
                    self.send_frame(c, self.enc(session, struct.pack("<Iqii", 0xa7eff811, mid, sn, code), seq)); seq += 2; self.bad_time += 1; continue
                if salt != self.salt:
                    bs = struct.pack("<Iqiiq", 0xedab447b, mid, sn, 48, self.salt)
                    self.send_frame(c, self.enc(session, bs, seq)); seq += 2; continue
                if first:
                    ns = struct.pack("<Iqqq", 0x9ec20908, mid, 12345, self.salt)
                    self.send_frame(c, self.enc(session, ns, seq)); seq += 2; first = False
                result = self.handle(body)
                rr = struct.pack("<Iq", 0xf35c6d01, mid) + result
                # sometimes wrap in a container with an ack, like the real server
                ack = struct.pack("<IIIq", 0x62d6b459, 0x1cb5c415, 1, mid)
                cont = struct.pack("<Ii", 0x73f1f8dc, 2)
                for b_, cs in ((ack, 0), (rr, 1)):
                    cont += struct.pack("<qii", self.new_id(), cs, len(b_)) + b_
                self.send_frame(c, self.enc(session, cont, seq)); seq += 2
        except (EOFError, ConnectionError, OSError):
            pass
        except Exception as e:  # noqa
            import traceback; traceback.print_exc(); self.errors.append(repr(e))

    def new_id(self):
        self.next_id += 4; return (((int(time.time()) + self.time_skew) << 32) | self.next_id) & ~3 | 1

    def unwrap(self, body):
        obj = BinaryReader(body).tgread_object()
        while True:
            if isinstance(obj, F.InvokeWithLayerRequest): assert obj.layer == __import__("telethon.tl.alltlobjects", fromlist=["LAYER"]).LAYER; obj = obj.query
            elif isinstance(obj, F.InitConnectionRequest): assert obj.api_id; obj = obj.query
            elif isinstance(obj, F.InvokeWithoutUpdatesRequest): obj = obj.query
            else: return obj

    def peer_key(self, p):
        return p.channel_id if isinstance(p, T.InputPeerChannel) else p.chat_id if isinstance(p, T.InputPeerChat) else getattr(p, "user_id", 0)

    def handle(self, body):
        req = self.unwrap(body); self.requests.append(type(req).__name__)
        if isinstance(req, F.messages.GetHistoryRequest):
            msgs = list(self.data[self.peer_key(req.peer)])
            if req.offset_id: msgs = [m for m in msgs if m.id < req.offset_id]
            if req.min_id: msgs = [m for m in msgs if m.id > req.min_id]
            msgs = msgs[:req.limit]
            ch = T.Channel(id=self.peer_key(req.peer), title="Chan", photo=T.ChatPhotoEmpty(), date=scenario.DATE, access_hash=5, username="chan", broadcast=True)
            usr = T.User(id=42, first_name="Bob", access_hash=9, username="bob")
            res = T.messages.ChannelMessages(pts=1, count=len(msgs), messages=msgs, topics=[], chats=[ch], users=[usr])
            raw = bytes(res)
            if self.force_gzip or len(raw) > 512:
                g = bytes(GzipPacked(raw)); return g
            return raw
        if isinstance(req, (F.messages.SendMediaRequest, F.messages.SendMessageRequest)):
            if self.flood_first_send:
                self.flood_first_send = False
                return struct.pack("<Ii", 0x2144ca19, 420) + TLObject.serialize_bytes("FLOOD_WAIT_7")
            self.sends.append(req)
            dest = self.data[self.peer_key(req.peer)]
            nid = max([m.id for m in dest] + [0]) + 1
            if isinstance(req, F.messages.SendMediaRequest):
                md = req.media
                if isinstance(md, T.InputMediaDocument):
                    old = next(m for ml in self.data.values() for m in ml if getattr(getattr(m.media, "document", None), "id", None) == md.id.id and isinstance(m.media, T.MessageMediaDocument))
                    media = old.media
                else:
                    old = next(m for ml in self.data.values() for m in ml if isinstance(m.media, T.MessageMediaPhoto) and m.media.photo.id == md.id.id)
                    media = old.media
                nm = T.Message(id=nid, peer_id=T.PeerChannel(900), date=scenario.DATE, message=req.message, media=media)
            else:
                nm = T.Message(id=nid, peer_id=T.PeerChannel(900), date=scenario.DATE, message=req.message)
            dest.insert(0, nm)
            return bytes(T.UpdateShortSentMessage(out=True, id=nid, pts=1, pts_count=1, date=scenario.DATE))
        if isinstance(req, F.contacts.ResolveUsernameRequest):
            ch = T.Channel(id=101, title="Source One", photo=T.ChatPhotoEmpty(), date=scenario.DATE, access_hash=777, username=req.username, broadcast=True)
            return bytes(T.contacts.ResolvedPeer(peer=T.PeerChannel(101), chats=[ch], users=[]))
        self.errors.append("unknown request " + type(req).__name__)
        return struct.pack("<Ii", 0x2144ca19, 400) + TLObject.serialize_bytes("UNKNOWN_REQUEST")

def socks_proxy(user=None, pw=None):
    s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); s.bind(("127.0.0.1", 0)); s.listen(5)
    stats = {"connects": 0, "auth": 0}
    def pump(a, b):
        try:
            while True:
                d = a.recv(65536)
                if not d: break
                b.sendall(d)
        except OSError: pass
        for x in (a, b):
            try: x.shutdown(socket.SHUT_RDWR)
            except OSError: pass
    def one(c):
        try:
            v, n = recv_exact(c, 2); meths = recv_exact(c, n)
            if user:
                assert 2 in meths; c.sendall(b"\x05\x02")
                recv_exact(c, 1); ul = recv_exact(c, 1)[0]; u = recv_exact(c, ul).decode(); pl = recv_exact(c, 1)[0]; p = recv_exact(c, pl).decode()
                if (u, p) != (user, pw): c.sendall(b"\x01\x01"); return
                c.sendall(b"\x01\x00"); stats["auth"] += 1
            else: c.sendall(b"\x05\x00")
            h = recv_exact(c, 4); assert h[1] == 1 and h[3] == 1
            ip = socket.inet_ntoa(recv_exact(c, 4)); port = struct.unpack(">H", recv_exact(c, 2))[0]
            up = socket.create_connection((ip, port)); stats["connects"] += 1
            c.sendall(b"\x05\x00\x00\x01" + socket.inet_aton("127.0.0.1") + struct.pack(">H", 1))
            threading.Thread(target=pump, args=(c, up), daemon=True).start(); pump(up, c)
        except Exception: pass
    def loop():
        while True:
            c, _ = s.accept(); threading.Thread(target=one, args=(c,), daemon=True).start()
    threading.Thread(target=loop, daemon=True).start()
    return s.getsockname()[1], stats
