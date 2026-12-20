# mock MTProxy (سمت سرور): obfuscated2 ساده/dd + Fake-TLS (ee)؛ بعد از دست‌دادن، جریان را به یک DC موک با abridged وصل می‌کند.
import hashlib, hmac, os, random, socket, struct, threading, time
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

def ctr(key, iv): return Cipher(algorithms.AES(key), modes.CTR(iv)).encryptor()
def rd(c, n):
    b = b""
    while len(b) < n:
        x = c.recv(n - len(b))
        if not x: raise IOError("eof")
        b += x
    return b

class MockMtProxy:
    def __init__(self, secret_hex, dc_port, strict_time=True):
        sb = bytes.fromhex(secret_hex)
        if len(sb) == 16: self.kind, self.key, self.domain = "plain", sb, ""
        elif len(sb) == 17 and sb[0] == 0xdd: self.kind, self.key, self.domain = "dd", sb[1:], ""
        else: self.kind, self.key, self.domain = "ee", sb[1:17], sb[17:].decode()
        self.dc_port, self.strict_time = dc_port, strict_time
        self.s = socket.socket(); self.s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); self.s.bind(("127.0.0.1", 0)); self.s.listen(8); self.port = self.s.getsockname()[1]
        self.log = []; self.ok_handshakes = 0
        threading.Thread(target=self.loop, daemon=True).start()
    def loop(self):
        while True:
            try: c, _ = self.s.accept()
            except Exception: return
            threading.Thread(target=self.one, args=(c,), daemon=True).start()
    # --- TLS ---
    def tls_accept(self, c):
        first = rd(c, 11)
        if first != bytes.fromhex("1603010200010001fc0303"): raise IOError("bad hello prefix %s" % first.hex())
        hello = first + rd(c, 517 - 11)
        digest = hello[11:43]; msg = hello[:11] + b"\0" * 32 + hello[43:]
        x = bytes(a ^ b for a, b in zip(digest, hmac.new(self.key, msg, "sha256").digest()))
        if x[:28] != b"\0" * 28: raise IOError("bad hello hmac")
        ts = struct.unpack("<I", x[28:])[0]
        if self.strict_time and abs(time.time() - ts) > 120: raise IOError("bad timestamp %d" % ts)
        # SNI == domain ؟
        if self.domain.encode() not in hello: raise IOError("domain missing in hello")
        sid = hello[44:76]
        sh = b"\x02\x00\x00\x76\x03\x03" + b"\0" * 32 + b"\x20" + sid + b"\x13\x01\x00\x00\x2e\x00\x33\x00\x24\x00\x1d\x00\x20" + os.urandom(32) + b"\x00\x2b\x00\x02\x03\x04"
        sh = b"\x16\x03\x03" + struct.pack(">H", len(sh)) + sh
        ccs = b"\x14\x03\x03\x00\x01\x01"; app = b"\x17\x03\x03" + struct.pack(">H", 2000) + os.urandom(2000)
        d = hmac.new(self.key, digest + sh + ccs + app, "sha256").digest()
        sh = sh[:11] + d + sh[43:]
        c.sendall(sh + ccs + app)
    def one(self, c):
        try:
            c.settimeout(15); tls = self.kind == "ee"
            if tls: self.tls_accept(c)
            raw = [b""]
            def rraw(n):
                while len(raw[0]) < n:
                    if tls:
                        while True:
                            h = rd(c, 5); body = rd(c, struct.unpack(">H", h[3:5])[0])
                            if h[0] == 0x17: break
                        raw[0] += body
                    else:
                        x = c.recv(65536)
                        if not x: raise IOError("eof")
                        raw[0] += x
                o, raw[0] = raw[0][:n], raw[0][n:]; return o
            init = rraw(64); rev = init[8:56][::-1]
            dk = hashlib.sha256(init[8:40] + self.key).digest(); dec = ctr(dk, init[40:56])
            ek = hashlib.sha256(rev[:32] + self.key).digest(); enc = ctr(ek, rev[32:48])
            plain = dec.update(init); tag = plain[56:60]
            padded = self.kind != "plain"
            if padded and tag != b"\xdd\xdd\xdd\xdd": raise IOError("bad tag %s" % tag.hex())
            if not padded and tag not in (b"\xef\xef\xef\xef", b"\xee\xee\xee\xee"): raise IOError("bad tag %s" % tag.hex())
            if tag == b"\xee\xee\xee\xee": padded = True
            dc = struct.unpack("<h", plain[60:62])[0]; self.log.append(("hs", self.kind, tag.hex(), dc)); self.ok_handshakes += 1
            def wr(b):
                b = enc.update(b)
                if tls:
                    for i in range(0, len(b), 3000): ch = b[i:i + 3000]; c.sendall(b"\x17\x03\x03" + struct.pack(">H", len(ch)) + ch)
                else: c.sendall(b)
            up = socket.create_connection(("127.0.0.1", self.dc_port), timeout=15); up.sendall(b"\xef")
            def cpt():                                 # DC → client
                try:
                    while True:
                        h = rd(up, 1)[0]; w = h if h != 0x7f else int.from_bytes(rd(up, 3), "little"); pl = rd(up, w * 4)
                        if padded: pad = os.urandom(random.randint(0, 3)); wr(struct.pack("<I", len(pl) + len(pad)) + pl + pad)
                        else: wr((bytes([w]) if w < 0x7f else b"\x7f" + struct.pack("<I", w)[:3]) + pl)
                except Exception: pass
            threading.Thread(target=cpt, daemon=True).start()
            while True:                                # client → DC
                if padded:
                    n = struct.unpack("<I", dec.update(rraw(4)))[0]; pl = dec.update(rraw(n))[: n & ~3]; w = len(pl) // 4
                    up.sendall((bytes([w]) if w < 0x7f else b"\x7f" + struct.pack("<I", w)[:3]) + pl)
                else:
                    h = dec.update(rraw(1))[0]
                    if h == 0x7f: ex = dec.update(rraw(3)); w = int.from_bytes(ex, "little"); hb = bytes([0x7f]) + ex
                    else: w = h; hb = bytes([h])
                    up.sendall(hb + dec.update(rraw(w * 4)))
        except Exception as e:
            self.log.append(("err", str(e)[:80]))
        finally:
            try: c.close()
            except Exception: pass

class FakeDC:
    """جواب req_pq_multi را می‌دهد (برای تست test_proxy)."""
    def __init__(self):
        self.s = socket.socket(); self.s.bind(("127.0.0.1", 0)); self.s.listen(8); self.port = self.s.getsockname()[1]
        threading.Thread(target=self.loop, daemon=True).start()
    def loop(self):
        while True:
            try: c, _ = self.s.accept()
            except Exception: return
            threading.Thread(target=self.one, args=(c,), daemon=True).start()
    def one(self, c):
        try:
            rd(c, 1); h = rd(c, 1)[0]; m = rd(c, h * 4); nonce = m[24:40]
            body = struct.pack("<I", 0x05162463) + nonce + os.urandom(60)
            pl = b"\0" * 8 + struct.pack("<Q", int(time.time()) << 32 | 1) + struct.pack("<I", len(body)) + body
            c.sendall(bytes([len(pl) // 4]) + pl)
        except Exception: pass
