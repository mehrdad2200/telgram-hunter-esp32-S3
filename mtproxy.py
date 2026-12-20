# -*- coding: utf-8 -*-
"""
mtproxy.py — جمع‌آوری و تست پروکسی‌های MTProto (MTProxy) از لیست‌های گیت‌هاب (بدون Qt؛ قابل‌تست)

  parse_text(متن)            ← استخراج پروکسی از متن (tg://proxy?... ، https://t.me/proxy?... ، host:port:secret)
  test_proxy(p)              ← تست واقعی: اتصال + (Fake-TLS) + obfuscated2 + req_pq_multi به DC2 تلگرام و دریافت resPQ
  collect(sources, target)   ← منبع‌ها را به ترتیب می‌خواند و می‌تواند؛ از هر منبع می‌خواند تا target پروکسی سالم جمع شود؛ نشد منبع بعدی
انواع secret:  ساده (۳۲ هگز) · dd… (padded) · ee… (Fake-TLS با دامنه)
نیاز: pip install cryptography
"""
import base64, concurrent.futures, hashlib, hmac, os, random, re, socket, struct, threading, time, urllib.parse, urllib.request

DEFAULT_SOURCES = [
    "https://raw.githubusercontent.com/SoliSpirit/mtproto/master/all_proxies.txt",
    "https://raw.githubusercontent.com/ALIILAPRO/MTProtoProxy/main/mtproto.txt",
    "https://raw.githubusercontent.com/Grim1313/mtproto-for-telegram/master/all_proxies.txt",
    "https://raw.githubusercontent.com/Surfboardv2ray/TGProto/main/proxies.txt",
]

# ───────────── تجزیه ─────────────
def secret_bytes(s: str):
    s = (s or "").strip()
    if not s: return None
    if re.fullmatch(r"[0-9a-fA-F]+", s) and len(s) % 2 == 0:
        return bytes.fromhex(s)
    try:
        return base64.urlsafe_b64decode(s + "=" * (-len(s) % 4))
    except Exception:
        return None

def classify(sec: bytes):
    """→ (kind, key16, domain) ؛ kind: plain | dd | ee  یا None"""
    if sec is None: return None
    if len(sec) == 16: return "plain", sec, ""
    if len(sec) == 17 and sec[0] == 0xdd: return "dd", sec[1:], ""
    if len(sec) > 17 and sec[0] == 0xee:
        try: return "ee", sec[1:17], sec[17:].decode("ascii")
        except Exception: return None
    return None

def make_entry(host, port, secret):
    try:
        port = int(port); sb = secret_bytes(secret); c = classify(sb)
        if not c or not (0 < port < 65536) or not host or len(host) > 120: return None
        return {"host": host.strip(), "port": port, "secret": sb.hex(), "kind": c[0]}
    except Exception:
        return None

_LINK = re.compile(r"(?:tg://proxy|https?://t\.me/proxy)\?([^\s\"'<>]+)", re.I)
def parse_text(text):
    out, seen = [], set()
    def add(e):
        if e and (e["host"], e["port"], e["secret"]) not in seen:
            seen.add((e["host"], e["port"], e["secret"])); out.append(e)
    for m in _LINK.finditer(text or ""):
        q = urllib.parse.parse_qs(m.group(1).replace("&amp;", "&"))
        try: add(make_entry(q["server"][0], q["port"][0], q["secret"][0]))
        except Exception: pass
    for ln in (text or "").splitlines():
        ln = ln.strip()
        if "proxy?" in ln: continue
        m = re.match(r"^([A-Za-z0-9.\-]+)[:\s,|]+(\d{2,5})[:\s,|]+([A-Za-z0-9_\-=+/]{16,})\s*$", ln)
        if m: add(make_entry(m.group(1), m.group(2), m.group(3)))
    return out

# ───────────── پروتکل کلاینت (obfuscated2 / Fake-TLS) ─────────────
def _ctr(key, iv):
    from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
    return Cipher(algorithms.AES(key), modes.CTR(iv)).encryptor()

def tls_client_hello(key16: bytes, domain: str, now=None) -> bytes:
    """ClientHello ۵۱۷ بایتی (مثل Telegram Desktop). random = HMAC(secret, hello) ⊕ timestamp."""
    d = domain.encode()
    def ext(t, body): return struct.pack(">HH", t, len(body)) + body
    exts = [ext(0x0a0a, b""), ext(0x0000, struct.pack(">HBH", len(d) + 3, 0, len(d)) + d), ext(0x0017, b""), ext(0xff01, b"\x00"),
            ext(0x000a, struct.pack(">H", 8) + bytes.fromhex("2a2a001d00170018")), ext(0x000b, b"\x01\x00"), ext(0x0023, b""),
            ext(0x0010, struct.pack(">H", 14) + b"\x02h2\x08http/1.1"), ext(0x0005, bytes.fromhex("010000000000")[:5]),
            ext(0x000d, struct.pack(">H", 16) + bytes.fromhex("0403080404010503080505010806 0601".replace(" ", ""))), ext(0x0012, b""),
            ext(0x0033, struct.pack(">H", 41) + bytes.fromhex("2a2a0001 00".replace(" ", "")) + bytes.fromhex("001d0020") + os.urandom(32)),
            ext(0x002d, b"\x01\x01"), ext(0x002b, b"\x0a" + bytes.fromhex("2a2a0304030303020301")), ext(0x001b, b"\x02\x00\x02"), ext(0x4a4a, b"\x00")]
    body_ext = b"".join(exts)
    hdr = b"\x16\x03\x01\x02\x00" + b"\x01\x00\x01\xfc" + b"\x03\x03" + b"\x00" * 32 + b"\x20" + os.urandom(32)
    suites = bytes.fromhex("0a0a13011302130 3c02bc02fc02cc030cca9cca8c013c014009c009d002f0035".replace(" ", ""))
    mid = struct.pack(">H", len(suites)) + suites + b"\x01\x00"
    fixed = len(hdr) + len(mid) + 2 + len(body_ext)
    pad = 517 - fixed - 4
    if pad < 0: raise ValueError("domain too long")
    body_ext += struct.pack(">HH", 0x0015, pad) + b"\x00" * pad
    hello = hdr + mid + struct.pack(">H", len(body_ext)) + body_ext
    assert len(hello) == 517, len(hello)
    dig = hmac.new(key16, hello, hashlib.sha256).digest()
    ts = int(now if now is not None else time.time())
    rnd = bytearray(dig); t = struct.pack("<I", ts)
    for i in range(4): rnd[28 + i] ^= t[i]
    return hello[:11] + bytes(rnd) + hello[43:]

def make_init(tag: bytes, dc: int = 2):
    while True:
        r = bytearray(os.urandom(64))
        if r[0] == 0xef or bytes(r[:4]) in (b"HEAD", b"POST", b"GET ", b"\xee\xee\xee\xee", b"\xdd\xdd\xdd\xdd", b"\x16\x03\x01\x02") or r[4:8] == b"\0\0\0\0": continue
        break
    r[56:60] = tag; r[60:62] = struct.pack("<h", dc)
    return bytes(r)

class MtpSocket:
    """جریان obfuscated2 (با/بدون Fake-TLS) روی یک سوکت؛ بسته‌بندی abridged (ساده) یا padded-intermediate (dd/ee)."""
    def __init__(self, sock, kind, key16, domain="", dc=2):
        self.s, self.kind, self.tls = sock, kind, kind == "ee"
        self.padded = kind in ("dd", "ee"); self.buf = b""; self.raw = b""
        if self.tls:
            sock.sendall(tls_client_hello(key16, domain))
            got = [0, 0, 0]; seen = []
            while len(seen) < 3:                       # ServerHello(16) + ChangeCipherSpec(14) + AppData(17)
                h = self._rd(5); t = h[0]; n = struct.unpack(">H", h[3:5])[0]; self._rd(n); seen.append(t)
                if t == 0x17: break
            if 0x16 not in seen: raise IOError("bad TLS reply")
            sock.sendall(b"\x14\x03\x03\x00\x01\x01")
        tag = b"\xdd\xdd\xdd\xdd" if self.padded else b"\xef\xef\xef\xef"
        init = make_init(tag, dc)
        rev = init[8:56][::-1]
        ek, eiv, dk, div = init[8:40], init[40:56], rev[:32], rev[32:48]
        ek, dk = hashlib.sha256(ek + key16).digest(), hashlib.sha256(dk + key16).digest()
        self.enc, self.dec = _ctr(ek, eiv), _ctr(dk, div)
        e = self.enc.update(init)
        self._wr(init[:56] + e[56:64])
    # --- لایه‌ی پایین (TLS record در صورت ee) ---
    def _rd(self, n):
        while len(self.raw) < n:
            c = self.s.recv(65536)
            if not c: raise IOError("closed")
            self.raw += c
        o, self.raw = self.raw[:n], self.raw[n:]; return o
    def _wr(self, b):
        if not self.tls: self.s.sendall(b); return
        for i in range(0, len(b), 4096):
            ch = b[i:i + 4096]; self.s.sendall(b"\x17\x03\x03" + struct.pack(">H", len(ch)) + ch)
    def _stream(self, n):
        """n بایت رمزگشایی‌شده"""
        while len(self.buf) < n:
            if self.tls:
                while True:
                    h = self._rd(5); ln = struct.unpack(">H", h[3:5])[0]; body = self._rd(ln)
                    if h[0] == 0x17: break
                self.buf += self.dec.update(body)
            else:
                c = self.s.recv(65536)
                if not c: raise IOError("closed")
                self.buf += self.dec.update(c)
        o, self.buf = self.buf[:n], self.buf[n:]; return o
    def send_packet(self, payload: bytes):
        if self.padded:
            pad = os.urandom(random.randint(0, 3)); b = struct.pack("<I", len(payload) + len(pad)) + payload + pad
        else:
            w = len(payload) // 4
            b = (bytes([w]) if w < 0x7f else b"\x7f" + struct.pack("<I", w)[:3]) + payload
        self._wr(self.enc.update(b))
    def recv_packet(self) -> bytes:
        if self.padded:
            n = struct.unpack("<I", self._stream(4))[0]; return self._stream(n)[: n & ~3]
        h = self._stream(1)[0]; w = h if h != 0x7f else int.from_bytes(self._stream(3), "little")
        return self._stream(w * 4)

def test_proxy(p, timeout=7.0, dc=2):
    """→ (True, ms) اگر پروکسی واقعاً تا DC تلگرام رد می‌کند."""
    t0 = time.time()
    try:
        kind, key16, domain = classify(bytes.fromhex(p["secret"]))
        s = socket.create_connection((p["host"], p["port"]), timeout=timeout); s.settimeout(timeout)
        try:
            m = MtpSocket(s, kind, key16, domain, dc)
            nonce = os.urandom(16)
            body = struct.pack("<I", 0xbe7e8ef1) + nonce
            msg = b"\0" * 8 + struct.pack("<Q", (int(time.time()) << 32) | 4) + struct.pack("<I", len(body)) + body
            m.send_packet(msg)
            r = m.recv_packet()
            ok = len(r) >= 40 and r[20:24] == struct.pack("<I", 0x05162463) and r[24:40] == nonce
            return ok, int((time.time() - t0) * 1000)
        finally:
            s.close()
    except Exception:
        return False, 0

# ───────────── جمع‌آوری ─────────────
def fetch(url, timeout=25):
    req = urllib.request.Request(url, headers={"User-Agent": "Mozilla/5.0"})
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return r.read().decode("utf-8", "replace")

def collect(sources, target=15, log=lambda m: None, workers=48, per_source=500, stop=None, tester=test_proxy, fetcher=fetch):
    """منبع‌ها به ترتیب؛ از هر منبع حداکثر per_source پروکسی (تصادفی) تست می‌شود؛ به target که رسید تمام. → (فهرست سالم‌ها، آمار)"""
    target = max(10, min(20, int(target))); good, stats, seen = [], [], set()
    for src in sources:
        if stop and stop(): break
        if len(good) >= target: break
        try:
            text = fetcher(src)
        except Exception as e:
            log("✘ خواندن منبع ممکن نشد: %s (%s)" % (src.rsplit("/", 3)[-3] if "/" in src else src, str(e)[:60])); stats.append((src, 0, 0)); continue
        cands = [c for c in parse_text(text) if (c["host"], c["port"], c["secret"]) not in seen]
        for c in cands: seen.add((c["host"], c["port"], c["secret"]))
        random.shuffle(cands); cands = cands[:per_source]
        log("منبع %d/%d: %d پروکسی پیدا شد، تست می‌شود…" % (sources.index(src) + 1, len(sources), len(cands)))
        found = 0; tested = 0
        with concurrent.futures.ThreadPoolExecutor(workers) as ex:
            futs = {ex.submit(tester, c): c for c in cands}
            try:
                for f in concurrent.futures.as_completed(futs):
                    tested += 1
                    ok, ms = f.result()
                    if ok:
                        c = dict(futs[f]); c["ms"] = ms; c["src"] = src; good.append(c); found += 1
                        if len(good) >= target or (stop and stop()):
                            for g in futs: g.cancel()
                            break
            finally:
                for g in futs: g.cancel()
        log("  ← %d سالم از %d تست‌شده" % (found, tested)); stats.append((src, len(cands), found))
        if len(good) < target and found == 0: log("  این منبع پروکسی سالم نداشت؛ منبع بعدی…")
    good.sort(key=lambda c: c["ms"])
    return good[:target], stats

# ───────────── SOCKS5 و لیست ترکیبی ─────────────
def test_socks5(p, timeout=7.0, ip="149.154.167.51", port=443):
    """SOCKS5 CONNECT به DC2 تلگرام + req_pq abridged → (True, ms)"""
    t0 = time.time()
    try:
        s = socket.create_connection((p["host"], p["port"]), timeout=timeout); s.settimeout(timeout)
        try:
            user, pw = (p.get("user") or "").encode(), (p.get("pass") or "").encode()
            s.sendall(b"\x05\x02\x00\x02" if user else b"\x05\x01\x00")
            r = s.recv(2)
            if len(r) < 2 or r[0] != 5: return False, 0
            if r[1] == 2:
                s.sendall(b"\x01" + bytes([len(user)]) + user + bytes([len(pw)]) + pw)
                if s.recv(2)[1:2] != b"\x00": return False, 0
            elif r[1] != 0: return False, 0
            s.sendall(b"\x05\x01\x00\x01" + socket.inet_aton(ip) + struct.pack(">H", port))
            h = b""
            while len(h) < 10:
                c = s.recv(10 - len(h))
                if not c: return False, 0
                h += c
            if h[1] != 0: return False, 0
            nonce = os.urandom(16); body = struct.pack("<I", 0xbe7e8ef1) + nonce
            msg = b"\0" * 8 + struct.pack("<Q", (int(time.time()) << 32) | 4) + struct.pack("<I", len(body)) + body
            s.sendall(b"\xef" + bytes([len(msg) // 4]) + msg)
            b = b""
            while len(b) < 41:
                c = s.recv(4096)
                if not c: break
                b += c
            ok = len(b) >= 41 and b[21:25] == struct.pack("<I", 0x05162463) and b[25:41] == nonce
            return ok, int((time.time() - t0) * 1000)
        finally:
            s.close()
    except Exception:
        return False, 0

def parse_any(text):
    """هر خط: SOCKS5 (host:port[:user:pass]، tg://socks…) یا MTProto (host:port:secret، tg://proxy…، t.me/proxy…) → فهرست موارد با فیلد kind (socks5/plain/dd/ee)"""
    out = []; seen = set()
    for e in parse_text(text or ""):
        k = ("m", e["host"], e["port"], e["secret"])
        if k not in seen: seen.add(k); out.append(e)
    for raw in (text or "").splitlines():
        l = raw.strip().replace(" ", "")
        if not l or l.startswith("#") or "proxy?" in l: continue
        d = None
        if "socks?" in l:
            q = urllib.parse.parse_qs(l.split("?", 1)[1]); g = lambda k: (q.get(k) or [""])[0]
            d = (g("server"), g("port"), g("user"), g("pass"))
        else:
            if l.startswith("socks5://"): l = l[9:]
            p = l.split(":")
            if len(p) == 3 and re.fullmatch(r"[0-9a-fA-F]{32,}", p[2]): continue          # MTProto (قبلاً با parse_text آمده)
            if len(p) >= 2: d = (p[0], p[1], p[2] if len(p) > 2 else "", p[3] if len(p) > 3 else "")
        if not d: continue
        try:
            host, port = d[0], int(d[1])
            if not host or not (0 < port < 65536) or not re.fullmatch(r"[\w.\-]+", host): continue
        except Exception: continue
        k = ("s", host, port, d[2], d[3])
        if k not in seen: seen.add(k); out.append({"host": host, "port": port, "kind": "socks5", "user": d[2], "pass": d[3]})
    return out

def test_any(p):
    return test_socks5(p) if p.get("kind") == "socks5" else test_proxy(p)

def to_line(p):
    """سطر قابل‌نوشتن در cfg ‏proxies"""
    if p.get("kind") == "socks5":
        return "%s:%d" % (p["host"], p["port"]) + (":%s:%s" % (p["user"], p["pass"]) if p.get("user") else "")
    return "%s:%d:%s" % (p["host"], p["port"], p["secret"])

def rank(items, tester=test_any, workers=6, log=lambda m: None):
    """تست دوباره‌ی کم‌هم‌زمان و مرتب‌سازی بر اساس پینگ؛ خراب‌ها آخر."""
    res = []
    with concurrent.futures.ThreadPoolExecutor(workers) as ex:
        for p, (ok, ms) in zip(items, ex.map(tester, items)):
            q = dict(p); q["ok"] = bool(ok); q["ms"] = ms if ok else 0; res.append(q)
    res.sort(key=lambda q: (not q["ok"], q["ms"]))
    return res
