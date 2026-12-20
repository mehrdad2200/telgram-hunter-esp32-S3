"""Mock Telegram DC for the BOT: plain DH (with a test RSA key), encrypted session, auth.importBotAuthorization, updates push, sendMessage capture."""
import hashlib, os, socket, struct, threading, time, random, subprocess
import rsa as _rsa
from telethon.crypto import AES
from telethon.extensions import BinaryReader
from telethon.tl import types as T, functions as F
from telethon.tl.tlobject import TLObject
import mock_server as MS

HERE = os.path.dirname(os.path.abspath(__file__))
def sha1(*a): return hashlib.sha1(b"".join(a)).digest()
def tlb(b): return TLObject.serialize_bytes(b)
def be(n): return n.to_bytes((n.bit_length() + 7) // 8, "big")

def test_keys():
    """RSA test key (cached) + 2048-bit prime for DH; writes rsa_test_keys.h"""
    f = os.path.join(HERE, "_testkeys.py")
    if os.path.exists(f):
        d = {}; exec(open(f).read(), d); return d["N"], d["E"], d["D"], d["P"]
    pub, priv = _rsa.newkeys(2048)
    P = int(subprocess.run(["openssl", "prime", "-generate", "-bits", "2048"], capture_output=True, text=True).stdout.strip())
    open(f, "w").write("N=%d\nE=%d\nD=%d\nP=%d\n" % (pub.n, pub.e, priv.d, P))
    return pub.n, pub.e, priv.d, P

def write_header():
    N, E, D, P = test_keys()
    nb = N.to_bytes(256, "big"); n = tlb(be(N)); e = tlb(be(E)); fp = struct.unpack("<q", sha1(n + e)[-8:])[0]
    open(os.path.join(HERE, "rsa_test_keys.h"), "w").write("#pragma once\n#include <stdint.h>\n#define HK_TEST_RSA 1\n#define HK_RSA_STRUCT 1\nstruct HkRsaKey { int64_t fp; uint8_t n[256]; };\nstatic const int HK_RSA_N = 1;\nstatic const HkRsaKey HK_RSA[1] = {{(int64_t)%dLL, {%s}}};\n" % (fp, ",".join(map(str, nb))))
    return fp

class MockBot:
    def __init__(self):
        self.N, self.E, self.D, self.P = test_keys()
        n = tlb(be(self.N)); e = tlb(be(self.E)); self.fp = struct.unpack("<q", sha1(n + e)[-8:])[0]
        self.sock = socket.socket(); self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); self.sock.bind(("127.0.0.1", 0)); self.sock.listen(5)
        self.port = self.sock.getsockname()[1]; self.errors = []; self.sent = []; self.login = []; self.keys_made = 0; self.next_id = 1000
        self.conn = None; self.lock = threading.Lock(); self.pending_updates = []; self.bad_hash = False
        threading.Thread(target=self.accept, daemon=True).start()
    def accept(self):
        while True:
            c, _ = self.sock.accept(); threading.Thread(target=self.serve, args=(c,), daemon=True).start()
    def send_frame(self, c, payload):
        w = len(payload) // 4; c.sendall((bytes([w]) if w < 0x7f else b"\x7f" + w.to_bytes(3, "little")) + payload)
    def read_frame(self, c):
        h = MS.recv_exact(c, 1)[0]; w = h if h != 0x7f else int.from_bytes(MS.recv_exact(c, 3), "little"); return MS.recv_exact(c, w * 4)
    def plain_send(self, c, body):
        mid = (int(time.time()) << 32) | 1; self.send_frame(c, b"\0" * 8 + struct.pack("<qi", mid, len(body)) + body)
    # ---- DH ----
    def dh(self, c, first):
        nonce = None
        def parse(fr): return fr[20:20 + struct.unpack("<i", fr[16:20])[0]]
        body = parse(first); assert body[:4] == struct.pack("<I", 0xbe7e8ef1), body[:4].hex(); nonce = body[4:20]
        snonce = os.urandom(16); pa, qa = 1000003, 1000033
        p = random.choice([2147483629, 2147483587]); q = random.choice([2147483549, 2147483543]); p, q = min(p, q), max(p, q)
        pq = p * q
        self.plain_send(c, struct.pack("<I", 0x05162463) + nonce + snonce + tlb(be(pq)) + struct.pack("<Iiq", 0x1cb5c415, 1, self.fp))
        body = parse(self.read_frame(c)); assert body[:4] == struct.pack("<I", 0xd712e4be)
        r = BinaryReader(body[4:]); assert r.read(16) == nonce; assert r.read(16) == snonce
        pp = r.tgread_bytes(); qq = r.tgread_bytes(); fp = struct.unpack("<q", r.read(8))[0]; enc = r.tgread_bytes()
        assert fp == self.fp and int.from_bytes(pp, "big") == p and int.from_bytes(qq, "big") == q, "bad p/q"
        dec = pow(int.from_bytes(enc, "big"), self.D, self.N).to_bytes(256, "big")[1:]
        inner_hash, data = dec[:20], dec[20:]
        assert data[:4] == struct.pack("<I", 0x83c95aec); rr = BinaryReader(data[4:]); assert int.from_bytes(rr.tgread_bytes(), "big") == pq
        rr.tgread_bytes(); rr.tgread_bytes(); assert rr.read(16) == nonce and rr.read(16) == snonce; new_nonce = rr.read(32)
        inner_len = 4 + len(tlb(be(pq))) + len(tlb(pp)) + len(tlb(qq)) + 64; assert sha1(data[:inner_len]) == inner_hash, "inner sha1"
        g = 3; a = int.from_bytes(os.urandom(256), "big"); ga = pow(g, a, self.P)
        sdi = struct.pack("<I", 0xb5890dba) + nonce + snonce + struct.pack("<i", g) + tlb(be(self.P)) + tlb(be(ga)) + struct.pack("<i", int(time.time()))
        k = sha1(new_nonce, snonce) + sha1(snonce, new_nonce)[:12]; iv = sha1(snonce, new_nonce)[12:] + sha1(new_nonce, new_nonce) + new_nonce[:4]
        ans = sha1(sdi) + sdi; ans += os.urandom((-len(ans)) % 16)
        self.plain_send(c, struct.pack("<I", 0xd0e8075c) + nonce + snonce + tlb(AES.encrypt_ige(ans, k, iv)))
        body = parse(self.read_frame(c)); assert body[:4] == struct.pack("<I", 0xf5045f1f)
        r = BinaryReader(body[4:]); assert r.read(16) == nonce and r.read(16) == snonce; e2 = r.tgread_bytes()
        d2 = AES.decrypt_ige(e2, k, iv); h2, dd = d2[:20], d2[20:]; assert dd[:4] == struct.pack("<I", 0x6643b654)
        r2 = BinaryReader(dd[4:]); r2.read(32); r2.read(8); gb = int.from_bytes(r2.tgread_bytes(), "big")
        auth_key = pow(gb, a, self.P).to_bytes(256, "big"); aux = sha1(auth_key)[:8]
        nnh1 = sha1(new_nonce, b"\x01", aux)[4:20]
        self.plain_send(c, struct.pack("<I", 0x3bcbf734) + nonce + snonce + nnh1)
        self.keys_made += 1
        salt = struct.unpack("<q", bytes(x ^ y for x, y in zip(new_nonce[:8], snonce[:8])))[0]
        return auth_key, salt
    # ---- encrypted ----
    def enc(self, session, body, seq, mid=None):
        mid = mid or (((int(time.time())) << 32) | (random.randrange(1 << 20) << 2) | 1)
        inner = struct.pack("<qqqii", self.salt, session, mid, seq, len(body)) + body
        pad = 12 + (-(len(inner) + 12)) % 16; plain = inner + os.urandom(pad)
        mk = MS.sha256(self.auth_key[96:96 + 32], plain)[8:24] if False else MS.sha256(self.auth_key[88 + 8:88 + 8 + 32], plain)[8:24]
        k, iv = MS.calc_key(self.auth_key, mk, False)
        return self.key_id + mk + AES.encrypt_ige(plain, k, iv)
    def new_id(self): self.next_id += 4; return ((int(time.time()) << 32) | self.next_id) & ~3 | 1
    def push(self, st, obj):
        with st["lk"]:
            st["seq"] += 2; self.send_frame(st["c"], self.enc(st["session"], bytes(obj) if not isinstance(obj, bytes) else obj, st["seq"] - 1))
    def inject(self, uid, text, access_hash=4242, short=False):
        """push a private message from user uid to the bot"""
        t0 = time.time()
        while self.conn is None and time.time() - t0 < 10: time.sleep(0.05)
        st = self.conn; assert st is not None, "bot not connected"
        if short:
            u = T.UpdateShortMessage(out=False, id=int(time.time()) % 100000, user_id=uid, message=text, pts=1, pts_count=1, date=int(time.time()))
        else:
            m = T.Message(id=int(time.time()) % 100000, peer_id=T.PeerUser(uid), from_id=T.PeerUser(uid), date=int(time.time()), message=text, out=False)
            u = T.Updates(updates=[T.UpdateNewMessage(message=m, pts=1, pts_count=1)], users=[T.User(id=uid, access_hash=access_hash, first_name="Owner")], chats=[], date=int(time.time()), seq=0)
        self.push(st, u)
    def serve(self, c):
        try:
            assert MS.recv_exact(c, 1) == b"\xef"
            first = self.read_frame(c)
            if first[:8] == b"\0" * 8:
                self.auth_key, self.salt = self.dh(c, first); self.key_id = sha1(self.auth_key)[-8:]
                data = self.read_frame(c)
            else:
                data = first
            session = None; seq = 1; seen_new = False
            st = None
            while True:
                assert data[:8] == self.key_id, "bad key id"
                mk = data[8:24]; k, iv = MS.calc_key(self.auth_key, mk, True)
                plain = AES.decrypt_ige(data[24:], k, iv)
                assert MS.sha256(self.auth_key[88:88 + 32], plain)[8:24] == mk, "msg_key"
                salt, sess, mid, sn, ln = struct.unpack("<qqqii", plain[:32]); body = plain[32:32 + ln]
                if st is None:
                    st = {"c": c, "session": sess, "seq": 1, "lk": threading.Lock()}; session = sess
                if sn % 2 == 1:
                    if salt != self.salt:
                        self.push(st, struct.pack("<Iqiiq", 0xedab447b, mid, sn, 48, self.salt)); data = self.read_frame(c); continue
                    if not seen_new:
                        self.push(st, struct.pack("<Iqqq", 0x9ec20908, mid, 12345, self.salt)); seen_new = True
                    self.handle(st, mid, body)
                data = self.read_frame(c)
        except (EOFError, ConnectionError, OSError): pass
        except Exception as e:
            import traceback; traceback.print_exc(); self.errors.append(repr(e))
        finally:
            if self.conn is not None and self.conn.get("c") is c: self.conn = None
    def unwrap(self, body):
        obj = BinaryReader(body).tgread_object()
        while True:
            if isinstance(obj, F.InvokeWithLayerRequest): obj = obj.query
            elif isinstance(obj, F.InitConnectionRequest): obj = obj.query
            elif isinstance(obj, F.InvokeWithoutUpdatesRequest): self.errors.append("bot used invokeWithoutUpdates"); obj = obj.query
            else: return obj
    def result(self, st, mid, res):
        self.push(st, struct.pack("<Iq", 0xf35c6d01, mid) + (res if isinstance(res, bytes) else bytes(res)))
    def handle(self, st, mid, body):
        req = self.unwrap(body)
        if isinstance(req, F.auth.ImportBotAuthorizationRequest):
            self.login.append((req.api_id, req.api_hash, req.bot_auth_token))
            self.result(st, mid, T.auth.Authorization(user=T.User(id=777, bot=True, bot_info_version=1, first_name="TestBot", access_hash=1, username="tbot")))
            self.conn = st
        elif isinstance(req, F.messages.SendMessageRequest):
            kb = []
            if req.reply_markup is not None: kb = [[b.text for b in row.buttons] for row in req.reply_markup.rows]
            self.sent.append({"uid": req.peer.user_id, "hash": req.peer.access_hash, "text": req.message, "kb": kb})
            self.result(st, mid, T.UpdateShortSentMessage(out=True, id=len(self.sent), pts=1, pts_count=1, date=int(time.time())))
        elif isinstance(req, F.PingDelayDisconnectRequest):
            self.result(st, mid, T.Pong(msg_id=mid, ping_id=req.ping_id))
        else:
            self.errors.append("unhandled " + type(req).__name__)

if __name__ == "__main__":
    print(write_header())
