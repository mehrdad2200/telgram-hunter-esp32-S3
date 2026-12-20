#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
esp32_manager.py — برنامه‌ی مستقل «مدیریت ESP32 تلگرام»  (به برنامه‌ی قبلی هیچ وابستگی ندارد)

کارها (همه در یک پنجره):
  ۱) حساب   : ورود به تلگرام با کد، ساخت نشست جدید و جدا به نام «esp32» ← کنار همین فایل در پوشه‌ی esp32_data ذخیره می‌شود
  ۲) تنظیمات: انتخاب منابع و کانال مقصد، تنظیمات صید خودکار، پیام‌های خودکار (زمان‌بندی‌شده)، ساخت ایندکس مقصد
  ۳) ESP32  : پیدا کردن دستگاه (مثلاً 192.168.1.50)، وصل‌کردنش به مودم، نوشتن همه‌چیز داخل ESP32، وضعیت زنده
  ۴) صفحه‌ی ESP32: همان صفحه‌ی وب دستگاه، داخل همین برنامه

نیاز:  pip install PyQt6 telethon pysocks      (اختیاری برای نمایش صفحه‌ی ESP32 داخل برنامه: pip install PyQt6-WebEngine)
"""
import asyncio, base64, concurrent.futures, hashlib, json, os, re, socket, struct, sys, threading, time, urllib.parse, urllib.request, uuid

BASE = os.path.dirname(os.path.abspath(__file__))
DATA = os.path.join(BASE, "esp32_data")
F_SET, F_SESS, F_DLG = [os.path.join(DATA, n) for n in ("esp32_settings.json", "esp32.session.txt", "dialogs.json")]
F_CFG, F_HAVE = os.path.join(DATA, "cfg.txt"), os.path.join(DATA, "have.bin")

DEFAULTS = {
    "api_id": "", "api_hash": "", "phone": "",
    "pc_proxy": "",                         # پراکسی SOCKS5 مخصوص همین کامپیوتر برای ورود به تلگرام: host:port[:user:pass]
    "esp_proxies": "",                      # پراکسی‌های SOCKS5 و MTProto برای ESP32 (هر خط)
    "mtp_sources": "", "mtp_own": "", "mtp_target": 15, "bot_token": "", "bot_notify": 2,
    "esp_ip": "tg-hunter.local", "web_user": "admin", "web_pass": "1234",
    "wifi_ssid": "", "wifi_pass": "",
    "minutes": 30, "cap": 10, "per": 15, "kinds": "audio", "tpl": "", "start": 1, "next": 0, "tz": 210,
    "sources": [], "dst": "", "dst_tag": "", "dst_title": "",
    "capmode": "template", "tags": "missing", "gap": "1.5", "rules": "", "rx": False, "prefix": "", "suffix": "",
    "nolinks": False, "nomen": False, "nohash": False,
    "style": "aurora", "mode": "auto",
    "msgs": [],                             # [{"mode":"i"|"d","val":"30"|"21:30","to":"C|id|hash","text":"..."}]
}

DEFAULT_TPL = "● {n}\n\n   | Band: {performer}\n   | Title: {title}\n   | Duration: {duration}\n   | Size: {size}\n\n🆔 {tag}"

# ───────────────────────── تم (همان سبک‌ها و رنگ‌های برنامه‌ی «مدیریت تلگرام») ─────────────────────────
STYLES = {      # (رنگ اصلی, رنگ دوم, (پس‌زمینه‌ی تاریک), (پس‌زمینه‌ی روشن), لکه‌های رنگی)
    "aurora":  ("#5EEAD4", "#A78BFA", ("#0a0f1f", "#171d3a"), ("#e8eeff", "#f7f0ff"), [(0.88, 0.05, 0.55, "#7c5cff", 80), (0.08, 0.95, 0.5, "#2dd4bf", 50), (0.5, 0.5, 0.35, "#f472b6", 22)]),
    "frosted": ("#7DD3FC", "#818CF8", ("#0e1626", "#1d2b45"), ("#dfe9fb", "#eef1ff"), [(0.15, 0.1, 0.6, "#9ec5ff", 60), (0.9, 0.9, 0.55, "#c4b5fd", 50)]),
    "neon":    ("#22E5FF", "#FF4FD8", ("#04050d", "#0c0722"), ("#f3ecff", "#e8fbff"), [(0.9, 0.05, 0.6, "#ff2bd6", 95), (0.05, 0.95, 0.6, "#00e5ff", 85), (0.5, 0.5, 0.3, "#7c5cff", 40)]),
    "sunset":  ("#FDBA74", "#F472B6", ("#1b0f24", "#3a1030"), ("#fff1e6", "#ffe3ef"), [(0.9, 0.05, 0.6, "#ff8a3d", 85), (0.1, 0.95, 0.55, "#ff3d81", 70)]),
    "ocean":   ("#67E8F9", "#60A5FA", ("#04141f", "#073b4c"), ("#e3f6ff", "#d9f0ff"), [(0.9, 0.05, 0.6, "#22d3ee", 80), (0.1, 0.95, 0.55, "#3b82f6", 70)]),
    "forest":  ("#86EFAC", "#BEF264", ("#07160f", "#0f2e1f"), ("#e8f7ec", "#f3fbe9"), [(0.9, 0.05, 0.6, "#34d399", 75), (0.1, 0.95, 0.55, "#a3e635", 55)]),
    "telegram": ("#2AABEE", "#3390EC", ("#0e1621", "#17212b"), ("#e7ebf0", "#ffffff"), []),
}

def system_is_dark():
    try:
        import winreg
        k = winreg.OpenKey(winreg.HKEY_CURRENT_USER, r"Software\Microsoft\Windows\CurrentVersion\Themes\Personalize")
        return winreg.QueryValueEx(k, "AppsUseLightTheme")[0] == 0
    except Exception:
        return True

def theme_colors(style, mode):
    from PyQt6.QtGui import QColor
    style = style if style in STYLES else "aurora"
    down, up, dk, lt, blobs = STYLES[style]
    dark = system_is_dark() if mode == "auto" else mode == "dark"
    t = {"dark": dark, "bg1": (dk if dark else lt)[0], "bg2": (dk if dark else lt)[1], "blobs": blobs}
    if dark:
        t.update(text="#F2F2F8", muted="#9aa4c8", ovr="255,255,255", accent=down, accent2=up, rose="#FB7185", amber="#FBBF24", green="#4ADE80")
        if style == "telegram": t.update(text="#f5f5f5", muted="#8b9aa8")
    else:
        t.update(text="#1a2040", muted="#5a6388", ovr="30,40,90", accent=QColor(down).darker(160).name(), accent2=QColor(up).darker(150).name(), rose="#E11D48", amber="#D97706", green="#16A34A")
        if style == "telegram": t.update(accent="#3390ec", accent2="#2a7fd4", text="#0f1419", muted="#707579")
    return t

def make_qss(t):
    o, a, tx, mu = t["ovr"], t["accent"], t["text"], t["muted"]
    return f"""
QWidget {{ color:{tx}; font-size:13px; }}
QMainWindow, QDialog, QScrollArea, QScrollArea > QWidget > QWidget {{ background:transparent; }}
QDialog {{ background:{t['bg2']}; }}
QLabel {{ background:transparent; }}
QTabWidget::pane {{ border:1px solid rgba({o},46); border-radius:16px; background:rgba({o},14); top:-1px; }}
QTabBar::tab {{ background:transparent; color:{mu}; padding:9px 18px; margin:2px; border-radius:12px; }}
QTabBar::tab:selected {{ background:rgba({o},26); color:{a}; font-weight:bold; }}
QTabBar::tab:hover {{ color:{tx}; }}
QLineEdit, QPlainTextEdit, QTextEdit, QSpinBox, QComboBox, QListWidget, QTableWidget {{ background:rgba({o},20); border:1px solid rgba({o},52); border-radius:10px; padding:6px; selection-background-color:{a}; selection-color:#0a0f1f; }}
QLineEdit:focus, QPlainTextEdit:focus, QSpinBox:focus, QComboBox:focus {{ border:1px solid {a}; }}
QComboBox::drop-down {{ border:0; width:22px; }} QComboBox QAbstractItemView {{ background:{t['bg2']}; color:{tx}; border:1px solid rgba({o},60); selection-background-color:{a}; selection-color:#0a0f1f; }}
QPushButton {{ background:transparent; color:{a}; border:1px solid {a}; border-radius:12px; padding:8px 16px; }}
QPushButton:hover {{ background:rgba({o},26); }} QPushButton:pressed {{ background:rgba({o},44); }}
QPushButton:disabled {{ color:{mu}; border-color:rgba({o},50); }}
QCheckBox {{ spacing:8px; background:transparent; }}
QCheckBox::indicator {{ width:38px; height:20px; border-radius:10px; background:rgba({o},60); border:1px solid rgba({o},70); }}
QCheckBox::indicator:checked {{ background:{a}; border:1px solid {a}; }}
QListWidget::indicator {{ width:16px; height:16px; border-radius:5px; border:1px solid rgba({o},90); background:rgba({o},16); }} QListWidget::indicator:checked {{ background:{a}; border:1px solid {a}; }}
QHeaderView::section {{ background:rgba({o},26); color:{mu}; border:0; padding:6px; }}
QTableWidget {{ gridline-color:rgba({o},30); }}
QGroupBox {{ border:1px solid rgba({o},46); border-radius:14px; margin-top:14px; padding-top:10px; background:rgba({o},12); }}
QGroupBox::title {{ subcontrol-origin:margin; right:14px; padding:0 6px; color:{a}; }}
QDockWidget {{ color:{mu}; }} QDockWidget::title {{ background:rgba({o},18); padding:6px; }}
QScrollBar:vertical {{ background:transparent; width:10px; }} QScrollBar::handle:vertical {{ background:rgba({o},70); border-radius:5px; min-height:30px; }}
QScrollBar:horizontal {{ background:transparent; height:10px; }} QScrollBar::handle:horizontal {{ background:rgba({o},70); border-radius:5px; min-width:30px; }}
QScrollBar::add-line, QScrollBar::sub-line {{ width:0; height:0; }}
QMessageBox {{ background:{t['bg2']}; }}
"""

# ───────────────────────── منطق خالص (بدون Qt) ─────────────────────────
def hk_hash(k: str) -> int:
    """همان hk_hash در firmware (FNV-1a 64 → تا شده به 32 بیت)."""
    h = 1469598103934665603
    for b in k.encode("utf-8"):
        h ^= b
        h = (h * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return (h ^ (h >> 32)) & 0xFFFFFFFF

def msg_keys(m):
    """اثرانگشت‌های یک پیام (همان منطق برنامه‌ی قبلی و firmware)."""
    ks = []
    try:
        ph = getattr(m, "photo", None)
        if ph is not None and getattr(ph, "id", None):
            ks.append("p:%s" % ph.id)
        doc = getattr(m, "document", None)
        if doc is not None and getattr(doc, "id", None):
            ks.append("d:%s" % doc.id)
        f = getattr(m, "file", None)
        if f is not None:
            size = int(getattr(f, "size", 0) or 0)
            nm = (getattr(f, "name", "") or "").strip().lower()
            if size and nm:
                ks.append("s:%d:%s" % (size, nm))
            ttl = (getattr(f, "title", "") or "").strip().lower()
            if size and ttl:
                ks.append("a:%d:%s:%s" % (size, ttl, (getattr(f, "performer", "") or "").strip().lower()))
            if ttl:
                ks.append("n:%s|%s" % (re.sub(r"[\W_]+", "", (getattr(f, "performer", "") or "").lower()), re.sub(r"[\W_]+", "", ttl)))
        if not getattr(m, "media", None):
            t = " ".join((getattr(m, "text", "") or "").split()).lower()
            if t:
                ks.append("t:" + hashlib.sha1(t.encode("utf-8")).hexdigest()[:20])
    except Exception:
        pass
    return ks

def filter_keys(ks):
    """فقط کلیدهای مؤثر (مثل hk_filter در firmware)."""
    audio = any(k.startswith(("n:", "a:")) for k in ks)
    return [k for k in ks if not (k.startswith("a:") or (audio and k.startswith(("s:", "t:"))))]

def make_have(hashes, max_id) -> bytes:
    out = bytearray(b"HVX1" + struct.pack("<III", max_id & 0xFFFFFFFF, len(hashes), 0))
    for h in hashes:
        out += struct.pack("<I", h)
    return bytes(out)

def esc(v) -> str:
    return str(v).replace("\\", "\\\\").replace("\r", "").replace("\n", "\\n")

def msgs_to_lines(msgs):
    """جدول پیام‌های خودکار ← خطوط msgs در cfg  (i|30|C|id|hash|متن   یا   d|21:30|C|id|hash|متن)."""
    out = []
    for m in msgs:
        txt = (m.get("text") or "").replace("\r", "").replace("\n", "\\n")
        to = m.get("to") or ""
        if not txt or not to or m.get("mode") not in ("i", "d"):
            continue
        out.append("%s|%s|%s|%s" % (m["mode"], str(m.get("val", "")).strip(), to, txt))
    return "\n".join(out)

def build_cfg(s: dict, session: str) -> dict:
    return {
        "api_id": s["api_id"], "session": session, "proxies": s["esp_proxies"],
        "minutes": s["minutes"], "cap": s["cap"], "per": s["per"], "kinds": s["kinds"], "tpl": "" if s["tpl"].strip() == DEFAULT_TPL.strip() else s["tpl"],
        "start": s["start"], "next": s["next"], "enabled": int(bool(s.get("enabled", True))), "tz": s["tz"],
        "srcs": "\n".join(s["sources"]), "dst": s["dst"], "dst_tag": s["dst_tag"], "dst_title": s["dst_title"],
        "capmode": s["capmode"], "tags": s["tags"], "gap": s["gap"], "rules": s["rules"], "rx": int(bool(s["rx"])), "prefix": s["prefix"], "suffix": s["suffix"],
        "nolinks": int(bool(s["nolinks"])), "nomen": int(bool(s["nomen"])), "nohash": int(bool(s["nohash"])),
        "bot_token": (s.get("bot_token") or "").strip(), "api_hash": (s.get("api_hash") or "").strip(), "bot_notify": int(s.get("bot_notify", 2)),
        "pauto": 1, "ptarget": int(s.get("mtp_target", 15) or 15), "psrc": "\n".join(x.strip() for x in (s.get("mtp_sources") or "").splitlines() if x.strip().startswith("http")),
        "msgs": msgs_to_lines(s["msgs"]), "wifi_ssid": s["wifi_ssid"], "wifi_pass": s["wifi_pass"],
    }

def write_cfg(path, d):
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        for k, v in d.items():
            f.write("%s=%s\n" % (k, esc(v)))

def session_ok_ipv4(sess: str) -> bool:
    try:
        return len(base64.urlsafe_b64decode(sess[1:] + "=" * (-len(sess[1:]) % 4))) == 263
    except Exception:
        return False

def parse_proxy(txt):
    txt = (txt or "").strip().splitlines()
    if not txt:
        return None
    p = txt[0].strip().split(":")
    if len(p) < 2:
        return None
    import socks
    return (socks.SOCKS5, p[0], int(p[1]), True, p[2] if len(p) > 2 else None, p[3] if len(p) > 3 else None)

class Esp:
    """ارتباط HTTP با ESP32."""
    def __init__(self, ip, user, pw):
        self.base = ip if ip.startswith("http") else "http://" + ip
        self.base = self.base.rstrip("/")
        self.auth = "Basic " + base64.b64encode(("%s:%s" % (user, pw)).encode()).decode()

    def req(self, path, data=None, ctype=None, timeout=15, authed=True):
        class NoRedirect(urllib.request.HTTPRedirectHandler):
            def redirect_request(self, *a, **k): return None
        h = {}
        if authed: h["Authorization"] = self.auth
        if ctype: h["Content-Type"] = ctype
        r = urllib.request.Request(self.base + path, data=data, headers=h, method="POST" if data is not None else "GET")
        try:
            with urllib.request.build_opener(NoRedirect).open(r, timeout=timeout) as resp:
                return resp.status, resp.read()
        except urllib.error.HTTPError as e:
            if e.code in (301, 302, 303): return 200, b""
            return e.code, e.read()

    def ping(self, timeout=3):
        try:
            c, b = self.req("/api/ping", timeout=timeout, authed=False)
            return c == 200 and b.startswith(b"TGH1")
        except Exception:
            return False

    def status(self):
        c, b = self.req("/status")
        if c == 401: raise PermissionError("نام کاربری/رمز صفحه‌ی ESP32 اشتباه است")
        return b.decode("utf-8", "replace")

    def post_form(self, path, fields):
        return self.req(path, urllib.parse.urlencode(fields).encode(), "application/x-www-form-urlencoded")

    def upload(self, filename, data):
        b = uuid.uuid4().hex
        body = (("--%s\r\nContent-Disposition: form-data; name=\"f\"; filename=\"%s\"\r\nContent-Type: application/octet-stream\r\n\r\n" % (b, filename)).encode()
                + data + ("\r\n--%s--\r\n" % b).encode())
        c, _ = self.req("/upload", body, "multipart/form-data; boundary=" + b, timeout=300)
        if c == 401: raise PermissionError("نام کاربری/رمز صفحه‌ی ESP32 اشتباه است")
        if c >= 400: raise RuntimeError("آپلود %s ناموفق (HTTP %d)" % (filename, c))

def local_prefixes():
    out = set()
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.connect(("8.8.8.8", 80)); out.add(s.getsockname()[0].rsplit(".", 1)[0]); s.close()
    except Exception:
        pass
    try:
        for ip in socket.gethostbyname_ex(socket.gethostname())[2]:
            if not ip.startswith("127."): out.add(ip.rsplit(".", 1)[0])
    except Exception:
        pass
    out.add("192.168.1"); out.add("192.168.4")
    return sorted(out)

def scan_network(progress=None):
    """شبکه‌ی محلی را برای ESP32 (آدرس /api/ping) می‌گردد."""
    cands = ["tg-hunter.local"]
    for pre in local_prefixes():
        cands += ["%s.%d" % (pre, i) for i in range(1, 255)]
    found = []
    def chk(h):
        return h if Esp(h, "", "").ping(0.8) else None
    with concurrent.futures.ThreadPoolExecutor(64) as ex:
        for r in ex.map(chk, cands):
            if r: found.append(r)
    return found

# ───────────────────────── تلگرام (روی رشته‌ی asyncio جدا) ─────────────────────────
class TgWorker:
    def __init__(self, getset, log, ask):
        self.getset, self.log, self.ask = getset, log, ask      # ask(prompt, secret)->str (blocking, از رشته‌ی دیگر)
        self.loop = asyncio.new_event_loop()
        threading.Thread(target=self.loop.run_forever, daemon=True).start()

    def submit(self, coro, done):
        fut = asyncio.run_coroutine_threadsafe(coro, self.loop)
        fut.add_done_callback(lambda f: done(f.exception() if f.exception() else None, None if f.exception() else f.result()))

    def _client(self, session=""):
        from telethon import TelegramClient
        from telethon.sessions import StringSession
        s = self.getset()
        return TelegramClient(StringSession(session), int(s["api_id"]), s["api_hash"].strip(), proxy=parse_proxy(s["pc_proxy"]),
                              device_model="esp32", system_version="ESP32-S3", app_version="1.0", connection_retries=3)

    async def _ask(self, prompt, secret=False):
        return await asyncio.get_running_loop().run_in_executor(None, self.ask, prompt, secret)

    async def login(self):
        from telethon.errors import SessionPasswordNeededError
        s = self.getset()
        if not str(s["api_id"]).strip().isdigit() and str(s["api_hash"]).strip().isdigit():
            raise ValueError("api_id و api_hash جابه‌جا وارد شده‌اند: api_id عدد است (مثل 35419820) و api_hash رشته‌ی طولانی حروف/عدد.")
        if not (str(s["api_id"]).strip().isdigit() and s["api_hash"].strip()):
            raise ValueError("api_id و api_hash را وارد کن (از my.telegram.org)")
        c = self._client()
        await c.connect()
        try:
            phone = s["phone"].strip() or await self._ask("شماره‌ی تلفن با +98…")
            if not phone: raise RuntimeError("لغو شد")
            from telethon.errors import SendCodeUnavailableError, PhoneCodeInvalidError, PhoneCodeExpiredError, FloodWaitError
            try:
                await c.send_code_request(phone)                  # فقط یک‌بار؛ دوباره‌فرستادن گزینه‌های تلگرام را تمام می‌کند
            except SendCodeUnavailableError:
                raise RuntimeError("تلگرام دیگر اجازه‌ی ارسال کد جدید برای این شماره نمی‌دهد (چند بار درخواست شده). "
                                   "کد قبلی را داخل خود برنامه‌ی تلگرام، چتِ «Telegram» (رسمی) پیدا کن؛ اگر نبود چند ساعت صبر کن و فقط یک بار دکمه را بزن.")
            except FloodWaitError as fw:
                raise RuntimeError("تلگرام موقتاً محدود کرده؛ %d ثانیه بعد دوباره تلاش کن." % fw.seconds)
            for attempt in range(3):
                code = (await self._ask("کد را از داخل برنامه‌ی تلگرام (چت «Telegram») بگیر؛ همیشه SMS نمی‌شود")).strip().replace(" ", "")
                if not code: raise RuntimeError("لغو شد")
                try:
                    await c.sign_in(phone, code); break
                except SessionPasswordNeededError:
                    pw = await self._ask("رمز دومرحله‌ای (Two-step)", True)
                    if not pw: raise RuntimeError("لغو شد")
                    await c.sign_in(password=pw); break
                except (PhoneCodeInvalidError, PhoneCodeExpiredError):
                    if attempt == 2: raise RuntimeError("کد اشتباه/منقضی است؛ چند دقیقه بعد یک‌بار دیگر امتحان کن.")
                    self.log("کد اشتباه بود؛ دوباره وارد کن")
            sess = c.session.save()
            if not session_ok_ipv4(sess):
                raise RuntimeError("این نشست IPv6 است؛ ESP32 فقط IPv4 را پشتیبانی می‌کند. پراکسی/شبکه‌ی IPv4 استفاده کن.")
            dialogs = await self._dialogs(c)
            me = await c.get_me()
            return sess, dialogs, (me.first_name or "") + (" @" + me.username if me.username else "")
        finally:
            await c.disconnect()

    async def login_qr(self, show, cancelled):
        """ورود با QR: در تلگرام گوشی ← Settings ← Devices ← Link Desktop Device ← اسکن."""
        from telethon.errors import SessionPasswordNeededError
        s = self.getset()
        if not str(s["api_id"]).strip().isdigit() and str(s["api_hash"]).strip().isdigit():
            raise ValueError("api_id و api_hash جابه‌جا وارد شده‌اند.")
        if not (str(s["api_id"]).strip().isdigit() and s["api_hash"].strip()):
            raise ValueError("api_id و api_hash را وارد کن (از my.telegram.org)")
        c = self._client(); await c.connect()
        try:
            qr = await c.qr_login(); show(qr.url)
            while True:
                if cancelled(): raise RuntimeError("لغو شد")
                try:
                    await qr.wait(timeout=5); break
                except asyncio.TimeoutError:
                    if qr.expires and (qr.expires - __import__("datetime").datetime.now(qr.expires.tzinfo)).total_seconds() < 3:
                        await qr.recreate(); show(qr.url)
                except SessionPasswordNeededError:
                    pw = await self._ask("رمز دومرحله‌ای (Two-step)", True)
                    if not pw: raise RuntimeError("لغو شد")
                    await c.sign_in(password=pw); break
            sess = c.session.save()
            if not session_ok_ipv4(sess): raise RuntimeError("این نشست IPv6 است؛ ESP32 فقط IPv4 را پشتیبانی می‌کند.")
            me = await c.get_me()
            return sess, await self._dialogs(c), (me.first_name or "") + (" @" + me.username if me.username else "")
        finally:
            await c.disconnect()

    async def _dialogs(self, c):
        from telethon import utils
        from telethon.tl import types as T
        out = []
        async for d in c.iter_dialogs():
            e = d.entity
            if isinstance(e, T.Channel):
                line = "C|%d|%d" % (e.id, e.access_hash or 0); kind = "گروه" if e.megagroup else "کانال"
            elif isinstance(e, T.Chat):
                line = "H|%d|0" % e.id; kind = "گروه ساده"
            else:
                continue
            nm = (utils.get_display_name(e) or "?").replace("\n", " ").replace("|", "/")
            out.append({"name": nm, "line": line, "kind": kind, "tag": ("@" + e.username) if getattr(e, "username", None) else "",
                        "post": bool(getattr(e, "creator", False) or getattr(e, "admin_rights", None) or (isinstance(e, T.Channel) and not e.broadcast and not e.megagroup))})
        return out

    async def refresh_dialogs(self):
        c = self._client(open(F_SESS).read().strip()); await c.connect()
        try:
            if not await c.is_user_authorized(): raise RuntimeError("نشست دیگر معتبر نیست؛ دوباره در تب «حساب» بساز.")
            return await self._dialogs(c)
        finally:
            await c.disconnect()

    async def build_index(self, dst_line, progress):
        """همه‌ی پیام‌های کانال مقصد را می‌خواند و ایندکس فشرده‌ی have.bin را می‌سازد."""
        s = self.getset(); t, i, h = dst_line.split("|")[:3]
        from telethon.tl import types as T
        peer = T.InputPeerChannel(int(i), int(h)) if t == "C" else T.InputPeerChat(int(i)) if t == "H" else T.InputPeerSelf()
        c = self._client(open(F_SESS).read().strip()); await c.connect()
        try:
            if not await c.is_user_authorized(): raise RuntimeError("نشست معتبر نیست")
            await c.get_dialogs(limit=None)
            hs, mx, n = [], 0, 0
            async for m in c.iter_messages(peer, limit=None):
                n += 1; mx = max(mx, m.id)
                for k in filter_keys(msg_keys(m)): hs.append(hk_hash(k))
                if n % 500 == 0: progress("ایندکس: %d پیام خوانده شد…" % n)
            blob = make_have(hs, mx)
            with open(F_HAVE, "wb") as f: f.write(blob)
            return n, len(hs), len(blob)
        finally:
            await c.disconnect()

# ───────────────────────── رابط کاربری ─────────────────────────
def run_gui():
    from PyQt6 import QtCore, QtWidgets as W
    from PyQt6.QtCore import Qt, pyqtSignal, QObject, QUrl
    try:
        from PyQt6.QtWebEngineWidgets import QWebEngineView
        HAVE_WEB = True
    except Exception:
        HAVE_WEB = False

    os.makedirs(DATA, exist_ok=True)
    from PyQt6.QtGui import QPainter, QLinearGradient, QRadialGradient, QColor, QFontDatabase, QFont

    class Backdrop(W.QWidget):
        """پس‌زمینه‌ی گرادیانی + لکه‌های رنگی مثل برنامه‌ی اصلی."""
        theme = None
        def paintEvent(self, ev):
            t = self.theme
            if not t: return
            p = QPainter(self); p.setRenderHint(QPainter.RenderHint.Antialiasing)
            g = QLinearGradient(0, 0, self.width(), self.height()); g.setColorAt(0, QColor(t["bg1"])); g.setColorAt(1, QColor(t["bg2"])); p.fillRect(self.rect(), g)
            m = max(self.width(), self.height())
            for x, y, r, c, a in t["blobs"]:
                col = QColor(c); col.setAlpha(int(a * (1.0 if t["dark"] else 0.7)))
                rg = QRadialGradient(self.width() * x, self.height() * y, m * r); rg.setColorAt(0, col); col2 = QColor(col); col2.setAlpha(0); rg.setColorAt(1, col2); p.fillRect(self.rect(), rg)

    class Sig(QObject):
        log = pyqtSignal(str)
        call = pyqtSignal(object)           # اجرای یک تابع در رشته‌ی GUI
        ask = pyqtSignal(str, bool)

    class Win(W.QMainWindow):
        def __init__(self):
            super().__init__()
            self.setWindowTitle("مدیریت ESP32 تلگرام — برنامه‌ی مستقل")
            self.setLayoutDirection(Qt.LayoutDirection.RightToLeft)
            self.resize(1000, 720)
            self.s = dict(DEFAULTS)
            try: self.s.update(json.load(open(F_SET, encoding="utf-8")))
            except Exception: pass
            self.dialogs = []
            try: self.dialogs = json.load(open(F_DLG, encoding="utf-8"))
            except Exception: pass
            self.sig = Sig()
            self.sig.log.connect(self._log); self.sig.call.connect(lambda f: f()); self.sig.ask.connect(self._ask_slot)
            self._ask_ev, self._ask_val = threading.Event(), ""
            self.tg = TgWorker(lambda: self.s, lambda m: self.sig.log.emit(m), self._ask_blocking)
            self.tabs = W.QTabWidget(); self.bd = Backdrop(); _l = W.QVBoxLayout(self.bd); _l.setContentsMargins(10, 10, 10, 6); _l.addWidget(self.tabs); self.setCentralWidget(self.bd)
            self._tab_account(); self._tab_settings(); self._tab_esp(); self._tab_web(); self._tab_proxy()
            self.logbox = W.QPlainTextEdit(); self.logbox.setReadOnly(True); self.logbox.setMaximumHeight(130)
            dock = W.QDockWidget("گزارش", self); dock.setWidget(self.logbox); self.addDockWidget(Qt.DockWidgetArea.BottomDockWidgetArea, dock)
            self._fill_dialogs(); self._refresh_state(); self.apply_theme()
            self.timer = QtCore.QTimer(self); self.timer.timeout.connect(self._poll); self.timer.start(4000)

        # ---------- کمکی ----------
        def _log(self, m): self.logbox.appendPlainText(time.strftime("%H:%M:%S ") + m)
        def log(self, m): self.sig.log.emit(m)
        def save(self):
            self._collect()
            with open(F_SET, "w", encoding="utf-8") as f: json.dump(self.s, f, ensure_ascii=False, indent=1)
        def bg(self, fn, done=None):
            def run():
                try: r, e = fn(), None
                except Exception as ex: r, e = None, ex
                if done: self.sig.call.emit(lambda: done(e, r))
            threading.Thread(target=run, daemon=True).start()
        def tgcall(self, coro, done):
            self.tg.submit(coro, lambda e, r: self.sig.call.emit(lambda: done(e, r)))
        def _ask_blocking(self, prompt, secret):
            self._ask_ev.clear(); self.sig.ask.emit(prompt, secret); self._ask_ev.wait(); return self._ask_val
        def _ask_slot(self, prompt, secret):
            v, ok = W.QInputDialog.getText(self, "ورود به تلگرام", prompt, W.QLineEdit.EchoMode.Password if secret else W.QLineEdit.EchoMode.Normal)
            self._ask_val = v if ok else ""; self._ask_ev.set()
        def esp(self): return Esp(self.e_ip.text().strip(), self.e_user.text().strip(), self.e_pass.text())
        def has_session(self): return os.path.exists(F_SESS) and session_ok_ipv4(open(F_SESS).read().strip())
        def err(self, e): self._log("✘ " + str(e)); W.QMessageBox.warning(self, "خطا", str(e))

        # ---------- تب ۱: حساب ----------
        def _tab_account(self):
            w = W.QWidget(); f = W.QFormLayout(w)
            self.a_id, self.a_hash, self.a_phone, self.a_proxy = W.QLineEdit(), W.QLineEdit(), W.QLineEdit(), W.QLineEdit()
            self.a_id.setText(str(self.s["api_id"])); self.a_hash.setText(self.s["api_hash"]); self.a_phone.setText(self.s["phone"]); self.a_proxy.setText(self.s["pc_proxy"])
            self.a_phone.setPlaceholderText("+98912…"); self.a_proxy.setPlaceholderText("host:port  یا  host:port:user:pass  (برای دسترسی این کامپیوتر به تلگرام؛ خالی = مستقیم)")
            f.addRow("api_id (از my.telegram.org):", self.a_id); f.addRow("api_hash:", self.a_hash); f.addRow("شماره‌ی تلفن:", self.a_phone); f.addRow("پراکسی SOCKS5 این کامپیوتر:", self.a_proxy)
            self.c_style = W.QComboBox(); [self.c_style.addItem(k, k) for k in STYLES]; self.c_style.setCurrentIndex(max(0, list(STYLES).index(self.s.get("style", "aurora")) if self.s.get("style", "aurora") in STYLES else 0))
            self.c_mode = W.QComboBox(); [self.c_mode.addItem(t_, k) for k, t_ in (("auto", "خودکار (مثل ویندوز)"), ("dark", "تاریک"), ("light", "روشن"))]; self.c_mode.setCurrentIndex(["auto", "dark", "light"].index(self.s.get("mode", "auto")) if self.s.get("mode", "auto") in ("auto", "dark", "light") else 0)
            self.c_style.currentIndexChanged.connect(self._theme_changed); self.c_mode.currentIndexChanged.connect(self._theme_changed)
            f.addRow("سبک ظاهر (مثل برنامه‌ی اصلی):", self.c_style); f.addRow("حالت روشن/تاریک:", self.c_mode)
            self.a_state = W.QLabel(); f.addRow("وضعیت نشست:", self.a_state)
            b = self.btn_login = W.QPushButton("➊ ساخت نشست جدید «esp32» (ورود با کد) و ذخیره کنار برنامه"); b.clicked.connect(self.do_login); f.addRow(b)
            bq = self.btn_qr = W.QPushButton("➊ ورود با QR code (اگر کد نمی‌آید این را بزن)"); bq.clicked.connect(self.do_login_qr); f.addRow(bq)
            b2 = W.QPushButton("بازخوانی فهرست کانال‌ها و گروه‌ها"); b2.clicked.connect(self.do_refresh); f.addRow(b2)
            n = W.QLabel("• نشست در پوشه‌ی esp32_data کنار همین فایل ذخیره می‌شود و کاملاً جدا از برنامه‌ی قبلی/تلگرام گوشی است.\n"
                         "• در تلگرام ← Settings ← Devices این نشست با نام «esp32» دیده می‌شود؛ با Terminate آن، ESP32 قطع می‌شود.\n"
                         "• همان نشست را روی هیچ دستگاه دیگری استفاده نکن (تلگرام آن را باطل می‌کند). فقط وقتی ESP32 در حال کار نیست بازخوانی/ایندکس بزن."); n.setWordWrap(True); f.addRow(n)
            self.tabs.addTab(w, "۱) حساب")

        def do_login(self):
            self.save(); self._log("ورود به تلگرام… (کد را در برنامه‌ی تلگرام، چت Telegram ببین)"); self.btn_login.setEnabled(False)
            def done(e, r):
                self.btn_login.setEnabled(True)
                if e: return self.err(e)
                sess, dialogs, who = r
                open(F_SESS, "w").write(sess); self.dialogs = dialogs
                json.dump(dialogs, open(F_DLG, "w", encoding="utf-8"), ensure_ascii=False)
                self._log("✔ نشست esp32 ساخته و ذخیره شد (%s) — %d کانال/گروه" % (who, len(dialogs)))
                self._refresh_state(); self.tabs.setCurrentIndex(1)
            self.tgcall(self.tg.login(), done)

        def qr_show(self, url):
            if getattr(self, "qr_dlg", None) is None:
                d = self.qr_dlg = W.QDialog(self); d.setWindowTitle("ورود با QR"); v = W.QVBoxLayout(d)
                self.qr_img = W.QLabel(); self.qr_img.setAlignment(Qt.AlignmentFlag.AlignCenter); v.addWidget(self.qr_img)
                t = W.QLabel("در تلگرام گوشی: Settings ← Devices ← Link Desktop Device ← این QR را اسکن کن.\nکد هر ~۳۰ ثانیه خودکار نو می‌شود. (اگر دوعاملی دارید بعد از اسکن رمز را می‌پرسد)"); t.setWordWrap(True); v.addWidget(t)
                self.qr_link = W.QLineEdit(); self.qr_link.setReadOnly(True); v.addWidget(self.qr_link)
                b = W.QPushButton("لغو"); b.clicked.connect(d.reject); v.addWidget(b)
                d.rejected.connect(lambda: setattr(self, "qr_cancel", True)); d.show()
            self.qr_link.setText(url)
            try:
                import qrcode
                from PyQt6.QtGui import QImage, QPixmap, QColor
                q = qrcode.QRCode(border=2); q.add_data(url); q.make(); mx = q.get_matrix(); n = len(mx); sc = 6
                im = QImage(n * sc, n * sc, QImage.Format.Format_RGB32); im.fill(QColor("white"))
                for y in range(n):
                    for x in range(n):
                        if mx[y][x]:
                            for dy in range(sc):
                                for dx in range(sc): im.setPixel(x * sc + dx, y * sc + dy, 0xFF000000)
                self.qr_img.setPixmap(QPixmap.fromImage(im))
            except Exception:
                self.qr_img.setText("برای نمایش QR: pip install qrcode\nیا لینک زیر را در گوشی باز کن:")

        def do_login_qr(self):
            self.save(); self.qr_cancel = False; self.qr_dlg = None; self.btn_qr.setEnabled(False)
            def done(e, r):
                self.btn_qr.setEnabled(True)
                if getattr(self, "qr_dlg", None): self.qr_dlg.hide(); self.qr_dlg = None
                if e: return self.err(e)
                sess, dialogs, who = r
                open(F_SESS, "w").write(sess); self.dialogs = dialogs
                json.dump(dialogs, open(F_DLG, "w", encoding="utf-8"), ensure_ascii=False)
                self._log("✔ نشست esp32 با QR ساخته شد (%s) — %d کانال/گروه" % (who, len(dialogs)))
                self._refresh_state(); self.tabs.setCurrentIndex(1)
            self.tgcall(self.tg.login_qr(lambda u: self.sig.call.emit(lambda: self.qr_show(u)), lambda: self.qr_cancel), done)

        def do_refresh(self):
            if not self.has_session(): return self.err("اول نشست را بساز")
            self.save()
            def done(e, r):
                if e: return self.err(e)
                self.dialogs = r; json.dump(r, open(F_DLG, "w", encoding="utf-8"), ensure_ascii=False); self._fill_dialogs(); self._log("✔ %d کانال/گروه" % len(r))
            self.tgcall(self.tg.refresh_dialogs(), done)

        def _theme_changed(self, *_):
            self.s["style"], self.s["mode"] = self.c_style.currentData(), self.c_mode.currentData(); self.apply_theme(); self.save()

        def apply_theme(self):
            t = theme_colors(self.s.get("style", "aurora"), self.s.get("mode", "auto"))
            self.bd.theme = t; W.QApplication.instance().setStyleSheet(make_qss(t)); self.bd.update()
            self.setStyleSheet("QMainWindow{background:%s;}" % t["bg1"])

        def _refresh_state(self):
            self.a_state.setText("✔ نشست esp32 ذخیره شده (%s)" % F_SESS if self.has_session() else "✘ نشستی ساخته نشده")

        # ---------- تب ۲: تنظیمات (مثل صفحه‌ی «جابجایی» برنامه) ----------
        def _tab_settings(self):
            scroll = W.QScrollArea(); scroll.setWidgetResizable(True); w = W.QWidget(); scroll.setWidget(w)
            lay = W.QHBoxLayout(w); left = W.QVBoxLayout(); right = W.QVBoxLayout(); lay.addLayout(left, 4); lay.addLayout(right, 5)
            left.addWidget(W.QLabel("گروه/کانال مادر (منبع فایل‌ها) — تیک بزن:"))
            self.src_search = W.QLineEdit(); self.src_search.setPlaceholderText("جستجو…"); self.src_search.textChanged.connect(self._filter_src); left.addWidget(self.src_search)
            self.src_list = W.QListWidget(); self.src_list.setMinimumHeight(260); left.addWidget(self.src_list)
            hb = W.QHBoxLayout(); b1 = W.QPushButton("لغو همه"); b1.clicked.connect(lambda: [self.src_list.item(i).setCheckState(Qt.CheckState.Unchecked) for i in range(self.src_list.count())]); hb.addWidget(b1); hb.addStretch(); left.addLayout(hb)
            left.addWidget(W.QLabel("کانال موسیقی من (مقصد):")); self.dst_combo = W.QComboBox(); left.addWidget(self.dst_combo)
            left.addWidget(W.QLabel("پراکسی‌های ESP32 — SOCKS5 (IP:پورت[:user:pass]) و MTProto (IP:پورت:secret)؛ خالی = مستقیم. (تب ۵ می‌تواند خودش پر کند):"))
            self.e_prox = W.QPlainTextEdit(self.s["esp_proxies"]); self.e_prox.setMaximumHeight(130); left.addWidget(self.e_prox)
            left.addWidget(W.QLabel("پیام‌های خودکار:"))
            self.tbl = W.QTableWidget(0, 4); self.tbl.setHorizontalHeaderLabels(["نوع", "زمان (30 یا 21:30)", "گیرنده", "متن"]); self.tbl.horizontalHeader().setStretchLastSection(True); self.tbl.setMinimumHeight(180); left.addWidget(self.tbl)
            hb = W.QHBoxLayout(); ba = W.QPushButton("＋ پیام"); ba.clicked.connect(lambda: self._add_msg_row()); bd = W.QPushButton("－ حذف"); bd.clicked.connect(lambda: self.tbl.removeRow(self.tbl.currentRow()) if self.tbl.currentRow() >= 0 else None); hb.addWidget(ba); hb.addWidget(bd); hb.addStretch(); left.addLayout(hb)
            g = W.QFormLayout(); g.setRowWrapPolicy(W.QFormLayout.RowWrapPolicy.WrapAllRows); right.addLayout(g)
            sp = self._spin
            self.c_en = W.QCheckBox("فعال (اجرای خودکار)"); self.c_en.setChecked(bool(self.s.get("enabled", True))); g.addRow(self.c_en)
            self.sp_min, self.sp_cap, self.sp_per = sp(1, 100000, self.s["minutes"]), sp(1, 500, self.s["cap"]), sp(1, 5000, self.s["per"])
            g.addRow("هر چند دقیقه یک دور:", self.sp_min); g.addRow("در هر دور حداکثر چند مورد اضافه شود:", self.sp_cap); g.addRow("از هر منبع چند پست آخر بررسی شود:", self.sp_per)
            self.c_kinds = W.QComboBox(); self.c_kinds.setMaximumWidth(220); self.c_kinds.addItems(["فقط موزیک", "همه‌ی انواع"]); self.c_kinds.setCurrentIndex(1 if self.s["kinds"] == "all" else 0); g.addRow("چه چیزی اضافه شود:", self.c_kinds)
            self.c_cap = W.QComboBox(); self.c_cap.setMaximumWidth(220); self._capm = [("clear", "بدون کپشن"), ("edit", "ویرایش کپشن اصلی"), ("keep", "همان کپشن اصلی"), ("template", "قالب شماره‌دار")]
            for k, t in self._capm: self.c_cap.addItem(t, k)
            self.c_cap.setCurrentIndex([k for k, _ in self._capm].index(self.s["capmode"]) if self.s["capmode"] in [k for k, _ in self._capm] else 3); g.addRow("کپشن آهنگ/پیام‌ها:", self.c_cap)
            self.e_tpl = W.QPlainTextEdit(self.s["tpl"] or DEFAULT_TPL); self.e_tpl.setMinimumHeight(150); self.e_tpl.setLayoutDirection(Qt.LayoutDirection.LeftToRight)
            g.addRow("قالب شماره‌دار ({n} {performer} {title} {duration} {size} {tag} {channel} {name}):", self.e_tpl)
            self.sp_start = sp(1, 10**9, self.s["start"]); self.sp_next = sp(0, 10**9, self.s["next"]); self.sp_tz = sp(-720, 840, self.s["tz"])
            g.addRow("شماره‌ی شروع (اگر مقصد پست شماره‌دار ندارد):", self.sp_start); g.addRow("شماره‌ی بعدی (۰ = خودکار از روی مقصد):", self.sp_next)
            self.e_gap = W.QLineEdit(str(self.s["gap"])); self.e_gap.setMaximumWidth(170); g.addRow("فاصله‌ی بین ارسال‌ها (ثانیه):", self.e_gap)
            self.e_rules = W.QPlainTextEdit(self.s["rules"]); self.e_rules.setMaximumHeight(80); self.e_rules.setPlaceholderText("@OldChannel => @NewChannel"); g.addRow("جایگزینی در کپشن (قدیم => جدید؛ فقط حالت «ویرایش»):", self.e_rules)
            self.e_pre, self.e_suf = W.QLineEdit(self.s["prefix"]), W.QLineEdit(self.s["suffix"]); g.addRow("متن اول کپشن (حالت ویرایش):", self.e_pre); g.addRow("متن آخر کپشن / امضا (حالت ویرایش):", self.e_suf)
            self.c_nl, self.c_nm, self.c_nh = W.QCheckBox("حذف لینک‌ها از کپشن"), W.QCheckBox("حذف @آیدی‌ها از کپشن"), W.QCheckBox("حذف هشتگ‌ها از کپشن")
            for c, k in ((self.c_nl, "nolinks"), (self.c_nm, "nomen"), (self.c_nh, "nohash")): c.setChecked(bool(self.s[k])); g.addRow(c)
            g.addRow("اختلاف ساعت با UTC (دقیقه؛ ایران 210):", self.sp_tz)
            note = W.QLabel("توجه: در ESP32 جایگزینی متن ساده است (regex ندارد) و تگ داخل فایل خوانده نمی‌شود."); note.setWordWrap(True); right.addWidget(note)
            self.btn_idx = W.QPushButton("ساخت ایندکس مقصد (برای جلوگیری از تکراری)"); self.btn_idx.clicked.connect(self.do_index); right.addWidget(self.btn_idx)
            self.idx_lbl = W.QLabel(); right.addWidget(self.idx_lbl); self._idx_state()
            bs = W.QPushButton("ذخیره‌ی تنظیمات"); bs.clicked.connect(lambda: (self.save(), self._log("ذخیره شد"))); right.addWidget(bs); right.addStretch()
            for m in self.s["msgs"]: self._add_msg_row(m)
            self._fill_dialogs()
            self.tabs.addTab(scroll, "۲) تنظیمات")

        def _spin(self, lo, hi, v):
            s = W.QSpinBox(); s.setRange(lo, hi); s.setValue(int(v)); s.setMaximumWidth(170); return s

        def _fill_dialogs(self):
            if not hasattr(self, "src_list"): return
            self.src_list.clear(); self.dst_combo.clear(); chosen = set(self.s["sources"])
            for d in self.dialogs:
                it = W.QListWidgetItem("%s  [%s]" % (d["name"], d["kind"])); it.setData(Qt.ItemDataRole.UserRole, d)
                it.setFlags(it.flags() | Qt.ItemFlag.ItemIsUserCheckable); it.setCheckState(Qt.CheckState.Checked if (d["line"] + "|" + d["name"]) in chosen else Qt.CheckState.Unchecked)
                self.src_list.addItem(it); self.dst_combo.addItem("%s  [%s]" % (d["name"], d["kind"]), d)
            for i in range(self.dst_combo.count()):
                dd = self.dst_combo.itemData(i)
                if dd["line"] + "|" + dd["name"] == self.s["dst"]: self.dst_combo.setCurrentIndex(i)
            for r in range(self.tbl.rowCount()): self._fill_to_combo(self.tbl.cellWidget(r, 2))

        def _filter_src(self, t):
            t = t.lower()
            for i in range(self.src_list.count()): self.src_list.item(i).setHidden(t not in self.src_list.item(i).text().lower())

        def _fill_to_combo(self, cb, cur=None):
            cur = cur if cur is not None else cb.currentData()
            cb.clear(); cb.addItem("پیام‌های ذخیره‌شده‌ی من", "S|0|0")
            for d in self.dialogs: cb.addItem("%s [%s]" % (d["name"], d["kind"]), d["line"])
            for i in range(cb.count()):
                if cb.itemData(i) == cur: cb.setCurrentIndex(i)

        def _add_msg_row(self, m=None):
            m = m or {"mode": "d", "val": "21:30", "to": "S|0|0", "text": ""}
            r = self.tbl.rowCount(); self.tbl.insertRow(r)
            c = W.QComboBox(); c.addItem("هر N دقیقه", "i"); c.addItem("روزانه", "d"); c.setCurrentIndex(0 if m["mode"] == "i" else 1); self.tbl.setCellWidget(r, 0, c)
            self.tbl.setItem(r, 1, W.QTableWidgetItem(str(m["val"])))
            to = W.QComboBox(); self._fill_to_combo(to, m["to"]); self.tbl.setCellWidget(r, 2, to)
            self.tbl.setItem(r, 3, W.QTableWidgetItem(m["text"]))

        def _collect(self):
            s = self.s
            s["api_id"], s["api_hash"], s["phone"], s["pc_proxy"] = self.a_id.text().strip(), self.a_hash.text().strip(), self.a_phone.text().strip(), self.a_proxy.text().strip()
            s["esp_ip"], s["web_user"], s["web_pass"] = self.e_ip.text().strip(), self.e_user.text().strip(), self.e_pass.text()
            s["wifi_ssid"], s["wifi_pass"] = self.e_ssid.text(), self.e_wpass.text()
            s["enabled"] = self.c_en.isChecked()
            s["style"], s["mode"] = self.c_style.currentData(), self.c_mode.currentData()
            s["minutes"], s["cap"], s["per"], s["start"], s["next"], s["tz"] = (x.value() for x in (self.sp_min, self.sp_cap, self.sp_per, self.sp_start, self.sp_next, self.sp_tz))
            s["kinds"] = "all" if self.c_kinds.currentIndex() == 1 else "audio"; s["capmode"] = self.c_cap.currentData(); s["tpl"] = self.e_tpl.toPlainText(); s["esp_proxies"] = self.e_prox.toPlainText()
            try: s["mtp_sources"], s["mtp_own"], s["mtp_target"], s["bot_token"] = self.m_src.toPlainText(), self.m_own.toPlainText(), self.m_n.value(), self.m_bot.text().strip()
            except AttributeError: pass
            s["gap"] = self.e_gap.text().strip() or "1.5"; s["rules"] = self.e_rules.toPlainText(); s["prefix"], s["suffix"] = self.e_pre.text(), self.e_suf.text()
            s["nolinks"], s["nomen"], s["nohash"] = self.c_nl.isChecked(), self.c_nm.isChecked(), self.c_nh.isChecked()
            if self.src_list.count():
                s["sources"] = [d["line"] + "|" + d["name"] for d in (self.src_list.item(i).data(Qt.ItemDataRole.UserRole) for i in range(self.src_list.count()) if self.src_list.item(i).checkState() == Qt.CheckState.Checked)]
                d = self.dst_combo.currentData()
                if d: s["dst"], s["dst_tag"], s["dst_title"] = d["line"] + "|" + d["name"], d.get("tag", ""), d["name"]
            msgs = []
            for r in range(self.tbl.rowCount()):
                msgs.append({"mode": self.tbl.cellWidget(r, 0).currentData(), "val": (self.tbl.item(r, 1).text() if self.tbl.item(r, 1) else "").strip(),
                             "to": self.tbl.cellWidget(r, 2).currentData(), "text": self.tbl.item(r, 3).text() if self.tbl.item(r, 3) else ""})
            s["msgs"] = msgs

        def _idx_state(self):
            self.idx_lbl.setText("ایندکس: %d کلید، %.1f MB" % ((os.path.getsize(F_HAVE) - 16) // 4, os.path.getsize(F_HAVE) / 1048576) if os.path.exists(F_HAVE) else "ایندکس هنوز ساخته نشده")

        def do_index(self):
            self.save()
            if not self.has_session(): return self.err("اول نشست را بساز")
            if not self.s["dst"]: return self.err("کانال مقصد را انتخاب کن")
            self.btn_idx.setEnabled(False); self._log("ساخت ایندکس برای مقصد: " + self.s["dst"].split("|", 3)[-1])
            def done(e, r):
                self.btn_idx.setEnabled(True)
                if e: return self.err(e)
                self._log("✔ ایندکس ساخته شد: %d پیام → %d کلید (%.1f MB)" % (r[0], r[1], r[2] / 1048576)); self._idx_state()
            self.tgcall(self.tg.build_index(self.s["dst"], self.log), done)

        # ---------- تب ۳: ESP32 ----------
        def _tab_esp(self):
            w = W.QWidget(); v = W.QVBoxLayout(w); f = W.QFormLayout(); v.addLayout(f)
            self.e_ip = W.QLineEdit(self.s["esp_ip"]); self.e_user = W.QLineEdit(self.s["web_user"]); self.e_pass = W.QLineEdit(self.s["web_pass"])
            f.addRow("آدرس ESP32 (IP):", self.e_ip); f.addRow("نام کاربری صفحه‌ی ESP32:", self.e_user); f.addRow("رمز صفحه‌ی ESP32:", self.e_pass)
            hb = W.QHBoxLayout(); b = W.QPushButton("🔎 پیدا کردن ESP32 در شبکه"); b.clicked.connect(self.do_scan); b2 = W.QPushButton("تست اتصال"); b2.clicked.connect(self.do_test); hb.addWidget(b); hb.addWidget(b2); v.addLayout(hb)
            gb = W.QGroupBox("وصل‌کردن ESP32 به مودم (فقط بار اول، یا وقتی وای‌فای عوض شد)"); gf = W.QFormLayout(gb)
            self.e_ssid, self.e_wpass = W.QLineEdit(self.s["wifi_ssid"]), W.QLineEdit(self.s["wifi_pass"])
            gf.addRow("نام وای‌فای مودم:", self.e_ssid); gf.addRow("رمز وای‌فای:", self.e_wpass)
            bw = W.QPushButton("ارسال وای‌فای به ESP32 و ریست"); bw.clicked.connect(self.do_wifi); gf.addRow(bw)
            hint = W.QLabel("اگر ESP32 هنوز به مودم وصل نیست، خودش وای‌فای «TG-Hunter-Setup» (رمز 12345678) می‌سازد: کامپیوتر را به آن وصل کن، آدرس را 192.168.4.1 بگذار، "
                            "نام/رمز مودم را بفرست؛ بعد کامپیوتر را به مودم برگردان و «پیدا کردن ESP32» بزن. بهتر است در مودم برای ESP32 یک IP ثابت (مثلاً 192.168.1.50) رزرو کنی."); hint.setWordWrap(True); gf.addRow(hint)
            v.addWidget(gb)
            self.btn_push = W.QPushButton("➌ ساخت خروجی ESP32 و نوشتن در ESP32 (همه‌ی تنظیمات + نشست + ایندکس)"); self.btn_push.clicked.connect(lambda: self.do_export(True)); v.addWidget(self.btn_push)
            bf = W.QPushButton("فقط ساخت فایل خروجی کنار برنامه (بدون ارسال؛ بعداً دستی در صفحه‌ی ESP32 آپلود کن)"); bf.clicked.connect(lambda: self.do_export(False)); v.addWidget(bf)
            self.out_lbl = W.QLabel(""); self.out_lbl.setWordWrap(True); v.addWidget(self.out_lbl)
            hb2 = W.QHBoxLayout()
            for t, p in (("یک دور همین حالا", "/run"), ("توقف", "/stop")):
                bb = W.QPushButton(t); bb.clicked.connect(lambda _, p=p: self.bg(lambda: self.esp().req(p, b""), lambda e, r: self.err(e) if e else self._log("ارسال شد"))); hb2.addWidget(bb)
            v.addLayout(hb2)
            self.st_box = W.QPlainTextEdit(); self.st_box.setReadOnly(True); v.addWidget(self.st_box)
            self.tabs.addTab(w, "۳) ESP32 (اتصال و ارسال)")

        def do_scan(self):
            self._log("در حال جستجو در شبکه…")
            def done(e, r):
                if e: return self.err(e)
                if not r: return self._log("ESP32 پیدا نشد (روشن و به مودم وصل است؟ یا به وای‌فای TG-Hunter-Setup وصل شو و 192.168.4.1 را بزن)")
                self.e_ip.setText(r[0]); self._log("✔ ESP32 پیدا شد: " + ", ".join(r)); self.save()
            self.bg(scan_network, done)

        def do_test(self):
            self.save()
            def fn():
                e = self.esp()
                if not e.ping(): raise RuntimeError("ESP32 جواب نمی‌دهد (%s)" % e.base)
                return e.status()
            self.bg(fn, lambda e, r: self.err(e) if e else (self.st_box.setPlainText(r), self._log("✔ ESP32 وصل است")))

        def do_wifi(self):
            self.save()
            if not self.e_ssid.text(): return self.err("نام وای‌فای را وارد کن")
            def fn():
                c, b = self.esp().post_form("/wifi", {"ssid": self.e_ssid.text(), "pass": self.e_wpass.text()})
                if c != 200: raise RuntimeError("ESP32 پاسخ خطا داد: %d" % c)
            self.bg(fn, lambda e, r: self.err(e) if e else self._log("✔ وای‌فای فرستاده شد؛ ESP32 ریست می‌شود. کامپیوتر را به مودم وصل کن و «پیدا کردن ESP32» بزن."))

        def do_export(self, push):
            self.save()
            if not self.has_session(): return self.err("اول نشست esp32 را بساز")
            s = self.s
            if not s["sources"] or not s["dst"]: return self.err("در تب «تنظیمات» منابع و کانال مقصد را انتخاب کن")
            if not s["wifi_ssid"]: return self.err("نام و رمز وای‌فای مودم را در تب ESP32 پر کن (داخل خروجی ذخیره می‌شود تا ESP32 به مودم وصل شود)")
            write_cfg(F_CFG, build_cfg(s, open(F_SESS).read().strip()))
            have = os.path.exists(F_HAVE)
            self.out_lbl.setText("فایل خروجی: %s%s" % (F_CFG, ("\nو ایندکس: " + F_HAVE) if have else "\n(ایندکس هنوز ساخته نشده؛ در تب «تنظیمات» بساز، یا ESP32 خودش می‌سازد ولی کند)"))
            self._log("✔ خروجی ساخته شد: " + F_CFG)
            if not push: return
            self.btn_push.setEnabled(False)
            def fn():
                e = self.esp()
                if not e.ping(): raise RuntimeError("ESP32 جواب نمی‌دهد (%s)" % e.base)
                e.upload("cfg.txt", open(F_CFG, "rb").read()); self.log("✔ تنظیمات و نشست در ESP32 نوشته شد")
                if have: e.upload("have.bin", open(F_HAVE, "rb").read()); self.log("✔ ایندکس در ESP32 نوشته شد")
            def done(e, r):
                self.btn_push.setEnabled(True)
                if e: return self.err(e)
                self._log("✔ تمام. ESP32 تا ۲۰ ثانیه‌ی دیگر شروع می‌کند.")
            self.bg(fn, done)

        def _poll(self):
            if self.tabs.currentIndex() != 2 or not self.e_ip.text().strip(): return
            self.bg(lambda: self.esp().status(), lambda e, r: self.st_box.setPlainText(r) if not e else None)

        # ---------- تب ۴: صفحه‌ی ESP32 ----------
        def _tab_web(self):
            w = W.QWidget(); v = W.QVBoxLayout(w); hb = W.QHBoxLayout(); v.addLayout(hb)
            b = W.QPushButton("بارگذاری / تازه‌سازی"); b.clicked.connect(self.load_web); hb.addWidget(b)
            b2 = W.QPushButton("باز کردن در مرورگر"); b2.clicked.connect(lambda: __import__("webbrowser").open(self.esp().base)); hb.addWidget(b2); hb.addStretch()
            if HAVE_WEB:
                self.web = QWebEngineView(); v.addWidget(self.web)
                self.web.page().authenticationRequired.connect(lambda url, auth: (auth.setUser(self.e_user.text()), auth.setPassword(self.e_pass.text())))
            else:
                self.web = None
                v.addWidget(W.QLabel("برای دیدن صفحه‌ی ESP32 داخل همین برنامه: pip install PyQt6-WebEngine\nتا آن موقع دکمه‌ی «باز کردن در مرورگر» را بزن."))
            self.tabs.addTab(w, "۴) نمایش صفحه‌ی ESP32")


        # ---------- تب ۵: پراکسی‌ها ----------
        def _tab_proxy(self):
            import mtproxy as MP
            self.MP = MP
            w = W.QWidget(); v = W.QVBoxLayout(w)
            v.addWidget(W.QLabel("🤖 ربات کنترل از راه دور — توکن را از @BotFather بگیر (با /newbot). بعد «ساخت و ارسال» را بزن و در تلگرام به ربات بفرست: /start کد (کد در صفحه‌ی ESP32 است):"))
            self.m_bot = W.QLineEdit(self.s.get("bot_token", "")); self.m_bot.setPlaceholderText("123456:ABC-DEF…"); v.addWidget(self.m_bot)
            v.addWidget(W.QLabel("منبع‌های MTProto (هر خط یک لینک متنی GitHub). به ترتیب خوانده می‌شود؛ اگر از اولی به تعداد کافی پراکسی سالم درنیامد، سراغ بعدی می‌رود:"))
            self.m_src = W.QPlainTextEdit(self.s.get("mtp_sources") or "\n".join(MP.DEFAULT_SOURCES)); self.m_src.setMaximumHeight(90); v.addWidget(self.m_src)
            hb = W.QHBoxLayout(); hb.addWidget(W.QLabel("چند پراکسی سالم نگه دارد (۱۰ تا ۲۰):"))
            self.m_n = W.QSpinBox(); self.m_n.setRange(10, 20); self.m_n.setValue(int(self.s.get("mtp_target", 15) or 15)); hb.addWidget(self.m_n)
            b1 = W.QPushButton("⬇ استخراج و تست MTProto از منبع‌ها"); b1.clicked.connect(self.do_collect); hb.addWidget(b1); hb.addStretch(); v.addLayout(hb)
            v.addWidget(W.QLabel("پراکسی‌های خودت (SOCKS5 و MTProto، هر خط یکی؛ لینک tg://proxy و t.me/proxy هم قبول است):"))
            self.m_own = W.QPlainTextEdit(self.s.get("mtp_own", "")); self.m_own.setMaximumHeight(110); v.addWidget(self.m_own)
            hb = W.QHBoxLayout(); b2 = W.QPushButton("⚡ تست پینگ لیست خودم و مرتب‌سازی"); b2.clicked.connect(self.do_test_own); hb.addWidget(b2)
            b3 = W.QPushButton("➜ گذاشتن نتیجه (به ترتیب پینگ) در پراکسی‌های ESP32"); b3.clicked.connect(self.do_use_proxies); hb.addWidget(b3); hb.addStretch(); v.addLayout(hb)
            self.m_tbl = W.QTableWidget(0, 4); self.m_tbl.setHorizontalHeaderLabels(["نوع", "آدرس", "پینگ (ms)", "وضعیت"]); self.m_tbl.horizontalHeader().setStretchLastSection(True); v.addWidget(self.m_tbl, 1)
            self.m_res = []; self.m_stop = False
            v.addWidget(W.QLabel("نکته: پینگ اینجا از اینترنت کامپیوتر توست؛ خود ESP32 هم بعد از دریافت لیست در صفحه‌اش «تست پینگ» دارد و به ترتیب پینگ خودش استفاده می‌کند."))
            self.tabs.addTab(w, "۵) پراکسی‌ها (SOCKS5 / MTProto)")

        def _show_proxies(self, items):
            self.m_res = items; self.m_tbl.setRowCount(len(items))
            for i, p in enumerate(items):
                kind = "SOCKS5" if p["kind"] == "socks5" else "MTProto/" + p["kind"]
                for j, t in enumerate((kind, "%s:%d" % (p["host"], p["port"]), str(p.get("ms") or "") if p.get("ok", True) else "", "✔ سالم" if p.get("ok", True) else "✘ خراب")):
                    self.m_tbl.setItem(i, j, W.QTableWidgetItem(t))

        def do_collect(self):
            self.s["mtp_sources"] = self.m_src.toPlainText(); srcs = [x.strip() for x in self.m_src.toPlainText().splitlines() if x.strip().startswith("http")]
            if not srcs: return self._log("منبعی وارد نشده")
            n = self.m_n.value(); self._log("استخراج و تست MTProto شروع شد (ممکن است چند دقیقه طول بکشد)…")
            def fn():
                good, stats = self.MP.collect(srcs, n, self.log)
                if good: self.log("تست دوباره‌ی %d پراکسی منتخب برای پینگ دقیق…" % len(good)); good = self.MP.rank(good)
                return good
            def done(e, r):
                if e: return self.err(e)
                if not r: return self._log("هیچ پراکسی سالمی پیدا نشد (اینترنت/فیلتر؟ می‌توانی منبع دیگری بدهی)")
                self._show_proxies(r); self._log("✔ %d پراکسی MTProto سالم؛ حالا «گذاشتن نتیجه…» را بزن" % len(r))
            self.bg(fn, done)

        def do_test_own(self):
            self.s["mtp_own"] = self.m_own.toPlainText(); items = self.MP.parse_any(self.m_own.toPlainText())
            if not items: return self._log("پراکسی معتبری در لیست پیدا نشد")
            self._log("تست %d پراکسی…" % len(items))
            def done(e, r):
                if e: return self.err(e)
                self._show_proxies(r); self._log("✔ %d سالم از %d" % (sum(1 for p in r if p["ok"]), len(r)))
            self.bg(lambda: self.MP.rank(items, workers=8), done)

        def do_use_proxies(self):
            good = [p for p in self.m_res if p.get("ok", True)]
            if not good: return self._log("اول تست کن؛ پراکسی سالمی در جدول نیست")
            self.e_prox.setPlainText("\n".join(self.MP.to_line(p) for p in good)); self.tabs.setCurrentIndex(1)
            self._log("✔ %d پراکسی به ترتیب پینگ در تنظیمات ESP32 گذاشته شد؛ در تب ۳ «ساخت و ارسال» را بزن" % len(good))

        def load_web(self):
            if self.web: self.web.setUrl(QUrl(self.esp().base + "/"))

        def closeEvent(self, ev):
            try: self.save()
            except Exception: pass
            super().closeEvent(ev)

    app = W.QApplication(sys.argv)
    class WheelGuard(QObject):
        """چرخ ماوس هنگام اسکرول صفحه، عددها/لیست‌های بازشو را تغییر ندهد (فقط وقتی روی‌شان کلیک شده)."""
        def eventFilter(self, o, ev):
            if ev.type() == QtCore.QEvent.Type.Wheel and isinstance(o, (W.QSpinBox, W.QComboBox)) and not o.hasFocus():
                ev.ignore(); return True
            return False
    _wg = WheelGuard(); app.installEventFilter(_wg)
    try:
        sys.path.insert(0, BASE)
        import base64 as _b64, zlib as _z
        from PyQt6.QtCore import QByteArray
        from esp32_fonts import FONT_BOLD_B64, FONT_REGULAR_B64
        for _b in (FONT_REGULAR_B64, FONT_BOLD_B64):
            QFontDatabase.addApplicationFontFromData(QByteArray(_z.decompress(_b64.b64decode(_b))))
        app.setFont(QFont("Vazirmatn", 10))
    except Exception:
        pass
    w = Win(); w.show()
    if "--smoke" in sys.argv:
        QtCore.QTimer.singleShot(500, app.quit)
    sys.exit(app.exec())

if __name__ == "__main__":
    run_gui()
