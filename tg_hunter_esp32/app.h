/*
  tg_hunter_esp32 — «حالت خودکار (صید و افزودن خودکار)» برنامه‌ی «مدیریت تلگرام» روی ESP32
  هر N دقیقه آخرین پست‌های کانال/گروه‌های منبع را می‌خواند، آهنگ‌های جدید (که در مقصد نیست) را با کپشن شماره‌دار به کانال شما می‌فرستد.
  بدون دانلود/آپلود: فقط ارجاع سمت سرور تلگرام (مثل نسخه‌ی پایتون). ارتباط با تلگرام از راه SOCKS5.

  Arduino IDE: برد ESP32 (core 2.x یا 3.x) — Partition Scheme را یکی با فضای FS بیشتر از ۱.۵MB انتخاب کن (مثلاً 8MB یا 16MB با LittleFS بزرگ).
  وابستگی اضافه ندارد (فقط کتابخانه‌های خود core).
*/
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <LittleFS.h>
#include <time.h>
#include <map>
#include "socks5.h"
#include "mtp.h"
#include "bot.h"
#include "botfmt.h"
#include "hunter.h"

// ───────────── تنظیمات ثابت (فقط همین‌ها را ویرایش کن) ─────────────
static const char *WIFI_SSID = "";   // optional: your Wi-Fi name (or leave empty and set it from the setup page / PC app)
static const char *WIFI_PASS = "";   // optional: your Wi-Fi password
static const char *WEB_USER  = "admin";               // ورود به صفحه‌ی تنظیمات
static const char *WEB_PASS  = "1234";                // CHANGE THIS! The Telegram session is stored on the device.
// ───────────────────────────────────────────────────────────────

WebServer server(80);
static SemaphoreHandle_t g_mx;
static std::vector<Str> g_log;
static Str g_status = "idle", g_lastRound = "-";
static volatile bool g_stop = false, g_running = false, g_runNow = false, g_reindex = false, g_dlgNow = false, g_idxNow = false, g_idxFull = false;
static volatile bool g_cfgDirty = false; static uint32_t g_nextRunMs = 0; static int g_lastAdded = 0; static int64_t g_lastNum = 0;

static void lockM() { xSemaphoreTake(g_mx, portMAX_DELAY); }
static void unlockM() { xSemaphoreGive(g_mx); }
static void logLine(const char *m) {
  char ts[16] = "--:--:--"; time_t t = time(nullptr); if (t > 1700000000) { struct tm tmv; localtime_r(&t, &tmv); strftime(ts, sizeof ts, "%H:%M:%S", &tmv); }
  lockM(); g_log.push_back(Str(ts) + " " + m); if (g_log.size() > 120) g_log.erase(g_log.begin()); unlockM();
  Serial.printf("%s %s\n", ts, m);
}
static void histAdd(const Str &src, const Str &title); static void roundAdd(int added, int found, int errors); static void notify(int lvl, const Str &t);
static int g_tzMin = 210;
static void applyTz(int m) { g_tzMin = m; configTime((long)m * 60, 0, "pool.ntp.org", "time.google.com", "time.cloudflare.com"); }
static uint32_t g_statusMs = 0;
static void setStatus(const Str &s) { lockM(); if (s != g_status) g_statusMs = millis(); g_status = s; unlockM(); }

// ───────────── پیکربندی (فایل متنی key=value) ─────────────
struct Config {
  Str session, proxies, tpl, dstTag, dstTitle, kinds = "audio", dst, srcs, wifiSsid, wifiPass, msgs, capMode = "template", rules, prefix, suffix, tags = "missing", gap = "1.5", pSrc, botToken, apiHash, botPair;
  int pAuto = 1, pTarget = 15, botNotify = 2, botOn = 1;
  int apiId = 0, tzMin = 210, minutes = 30, cap = 10, per = 15, start = 1, nextNum = 0, enabled = 1, rx = 0, noLinks = 0, noMen = 0, noHash = 0;
};
static Str esc(const Str &s) { Str o; for (char c : s) { if (c == '\n') o += "\\n"; else if (c == '\\') o += "\\\\"; else if (c != '\r') o += c; } return o; }
static Str unesc(const Str &s) { Str o; for (size_t i = 0; i < s.size(); i++) { if (s[i] == '\\' && i + 1 < s.size()) { i++; o += s[i] == 'n' ? '\n' : s[i]; } else o += s[i]; } return o; }
static bool loadCfgFile(Config &c, const char *path) {
  File f = LittleFS.open(path, "r"); if (!f) return false;
  while (f.available()) {
    String l = f.readStringUntil('\n'); int e = l.indexOf('='); if (e <= 0) continue;
    Str k = l.substring(0, e).c_str(), v = unesc(Str(l.substring(e + 1).c_str()));
    if (!v.empty() && v.back() == '\r') v.pop_back();
    if (k == "session") c.session = v; else if (k == "proxies") c.proxies = v; else if (k == "tpl") c.tpl = v; else if (k == "dst_tag") c.dstTag = v;
    else if (k == "dst_title") c.dstTitle = v; else if (k == "kinds") c.kinds = v; else if (k == "dst") c.dst = v; else if (k == "srcs") c.srcs = v;
    else if (k == "capmode") c.capMode = v; else if (k == "rules") c.rules = v; else if (k == "prefix") c.prefix = v; else if (k == "suffix") c.suffix = v; else if (k == "tags") c.tags = v; else if (k == "gap") c.gap = v;
    else if (k == "rx") c.rx = atoi(v.c_str()); else if (k == "nolinks") c.noLinks = atoi(v.c_str()); else if (k == "nomen") c.noMen = atoi(v.c_str()); else if (k == "nohash") c.noHash = atoi(v.c_str());
    else if (k == "msgs") c.msgs = v; else if (k == "tz") c.tzMin = atoi(v.c_str()); else if (k == "wifi_ssid") c.wifiSsid = v; else if (k == "wifi_pass") c.wifiPass = v;
    else if (k == "api_id") c.apiId = atoi(v.c_str()); else if (k == "minutes") c.minutes = atoi(v.c_str()); else if (k == "cap") c.cap = atoi(v.c_str());
    else if (k == "per") c.per = atoi(v.c_str()); else if (k == "start") c.start = atoi(v.c_str()); else if (k == "next") c.nextNum = atoi(v.c_str());
    else if (k == "enabled") c.enabled = atoi(v.c_str());
    else if (k == "pauto") c.pAuto = atoi(v.c_str()); else if (k == "ptarget") c.pTarget = atoi(v.c_str()); else if (k == "psrc") c.pSrc = v;
    else if (k == "bot_token") c.botToken = v; else if (k == "api_hash") c.apiHash = v; else if (k == "bot_pair") c.botPair = v; else if (k == "bot_notify") c.botNotify = atoi(v.c_str()); else if (k == "bot_on") c.botOn = atoi(v.c_str());
  }
  f.close(); return true;
}
static bool loadCfg(Config &c) { return loadCfgFile(c, "/cfg.txt"); }
static bool saveCfg(const Config &c) {
  File f = LittleFS.open("/cfg.tmp", "w"); if (!f) return false;
  auto w = [&](const char *k, const Str &v) { f.print(k); f.print('='); f.print(esc(v).c_str()); f.print('\n'); };
  auto wi = [&](const char *k, int v) { f.printf("%s=%d\n", k, v); };
  w("session", c.session); w("proxies", c.proxies); w("tpl", c.tpl); w("dst_tag", c.dstTag); w("dst_title", c.dstTitle); w("kinds", c.kinds); w("dst", c.dst); w("srcs", c.srcs);
  w("msgs", c.msgs); w("capmode", c.capMode); w("rules", c.rules); w("prefix", c.prefix); w("suffix", c.suffix); w("tags", c.tags); w("gap", c.gap); wi("rx", c.rx); wi("nolinks", c.noLinks); wi("nomen", c.noMen); wi("nohash", c.noHash); wi("tz", c.tzMin); w("wifi_ssid", c.wifiSsid); w("wifi_pass", c.wifiPass);
  wi("api_id", c.apiId); wi("minutes", c.minutes); wi("cap", c.cap); wi("per", c.per); wi("start", c.start); wi("next", c.nextNum); wi("enabled", c.enabled); wi("pauto", c.pAuto); wi("bot_on", c.botOn); wi("ptarget", c.pTarget); w("psrc", c.pSrc); w("bot_token", c.botToken); w("api_hash", c.apiHash); w("bot_pair", c.botPair); wi("bot_notify", c.botNotify);
  f.close(); LittleFS.remove("/cfg.txt"); return LittleFS.rename("/cfg.tmp", "/cfg.txt");
}
static bool parsePeer(const Str &line, Peer &p) {   // نوع|شناسه|هش|نام   مثال: C|1234567890|-5551234567|MyMusic
  size_t a = line.find('|'); if (a == Str::npos || a == 0) return false;
  size_t b = line.find('|', a + 1); if (b == Str::npos) { if (line[0] == 'S') { p.type = 'S'; return true; } return false; }
  size_t c = line.find('|', b + 1);
  p.type = line[0]; p.id = atoll(line.substr(a + 1, b - a - 1).c_str());
  p.hash = atoll(line.substr(b + 1, (c == Str::npos ? Str::npos : c - b - 1)).c_str());
  if (c != Str::npos) p.name = line.substr(c + 1);
  while (!p.name.empty() && (p.name.back() == '\r' || p.name.back() == ' ')) p.name.pop_back();
  return true;
}
static std::vector<Str> splitLines(const Str &s) { std::vector<Str> o; size_t i = 0; while (i <= s.size()) { size_t e = s.find('\n', i); if (e == Str::npos) e = s.size(); Str l = s.substr(i, e - i); while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back(); if (!l.empty()) o.push_back(l); i = e + 1; } return o; }

// StringSession تلگرام (Telethon): '1' + base64url( dc(1) ip(4) port(2) key(256) )
static int b64v(char c) { if (c >= 'A' && c <= 'Z') return c - 'A'; if (c >= 'a' && c <= 'z') return c - 'a' + 26; if (c >= '0' && c <= '9') return c - '0' + 52; if (c == '-' || c == '+') return 62; if (c == '_' || c == '/') return 63; return -1; }
struct SessionInfo { uint8_t dc = 0, ip[4] = {0}; uint16_t port = 443; uint8_t key[256]; bool ok = false; };
static SessionInfo parseSession(const Str &s0) {
  SessionInfo r; Str s; for (char c : s0) if (c != ' ' && c != '\r' && c != '\n') s += c;
  if (s.size() < 10 || s[0] != '1') return r;
  uint8_t buf[300]; size_t n = 0; uint32_t acc = 0; int bits = 0;
  for (size_t i = 1; i < s.size(); i++) { if (s[i] == '=') break; int v = b64v(s[i]); if (v < 0) return r; acc = (acc << 6) | v; bits += 6; if (bits >= 8) { bits -= 8; if (n < sizeof buf) buf[n++] = (acc >> bits) & 255; } }
  if (n != 263) return r;                                                   // فقط IPv4
  r.dc = buf[0]; memcpy(r.ip, buf + 1, 4); r.port = (buf[5] << 8) | buf[6]; memcpy(r.key, buf + 7, 256); r.ok = true; return r;
}

// ───────────── ذخیره‌گاه ایندکس (LittleFS) ─────────────
struct FsStore : HStore {
  std::map<Str, int64_t> kv; bool loaded = false;
  void load() {
    if (loaded) return; loaded = true; File f = LittleFS.open("/state.txt", "r"); if (!f) return;
    while (f.available()) { String l = f.readStringUntil('\n'); int e = l.indexOf('='); if (e > 0) kv[Str(l.substring(0, e).c_str())] = atoll(l.substring(e + 1).c_str()); }
    f.close();
  }
  void flush() { File f = LittleFS.open("/state.txt", "w"); if (!f) return; for (auto &p : kv) f.printf("%s=%lld\n", p.first.c_str(), (long long)p.second); f.close(); }
  int64_t getI(const char *k, int64_t d) override { load(); auto it = kv.find(k); return it == kv.end() ? d : it->second; }
  void setI(const char *k, int64_t v) override { load(); kv[k] = v; flush(); }
  size_t haveCount() override { File f = LittleFS.open("/have.bin", "r"); if (!f) return 0; size_t n = f.size(); f.close(); return n > 16 ? (n - 16) / 4 : 0; }
  void haveScan(const uint32_t *s, size_t n, uint8_t *found) override {
    File f = LittleFS.open("/have.bin", "r"); if (!f) return; f.seek(16);
    static uint32_t buf[512];
    while (true) {
      int got = f.read((uint8_t *)buf, sizeof buf) / 4; if (got <= 0) break;
      for (int i = 0; i < got; i++) { const uint32_t *it = std::lower_bound(s, s + n, buf[i]); if (it != s + n && *it == buf[i]) found[it - s] = 1; }
      if (got < 512) break;
    }
    f.close();
  }
  bool haveAppend(const uint32_t *h, size_t n) override {
    if (!n) return true;
    if (LittleFS.totalBytes() - LittleFS.usedBytes() < 40 * 1024) { logLine("WARNING: flash is full — index not updated (choose a bigger FS partition)"); return false; }
    bool fresh = !LittleFS.exists("/have.bin");
    File f = LittleFS.open("/have.bin", "a"); if (!f) return false;
    if (fresh) { uint8_t hd[16] = {'H', 'V', 'X', '1'}; f.write(hd, 16); }
    f.write((const uint8_t *)h, n * 4); f.close(); return true;
  }
  void haveReset() override { LittleFS.remove("/have.bin"); kv.erase("max"); kv.erase("indexed"); kv.erase("scan_off"); flush(); }
};
static FsStore g_store;

// ───────────── اتصال TCP (WiFiClient) ─────────────
// شمارنده‌ی مصرف اینترنت (بایت‌های واقعی داده؛ بدون سربار TCP)
static volatile uint64_t g_rxB = 0, g_txB = 0;
struct WiFiConn : Conn {
  WiFiClient cl;
  bool readFull(uint8_t *p, size_t n, uint32_t tmo) override {
    uint32_t t0 = millis(); size_t got = 0;
    while (got < n) {
      int a = cl.available();
      if (a > 0) { int r = cl.read(p + got, (n - got) < (size_t)a ? (n - got) : (size_t)a); if (r > 0) { got += r; g_rxB += r; } continue; }
      if (!cl.connected()) return false;
      if (millis() - t0 > tmo) return false;
      delay(2);
    }
    return true;
  }
  bool writeAll(const uint8_t *p, size_t n) override { size_t w = 0; while (w < n) { size_t k = cl.write(p + w, n - w); if (!k) return false; w += k; g_txB += k; } return true; }
  void close() override { cl.stop(); }
  bool alive() override { return cl.connected() || cl.available() > 0; }
  bool waitReadable(uint32_t ms) override { uint32_t t0 = millis(); while (cl.available() <= 0 && cl.connected() && millis() - t0 < ms) delay(5); return cl.available() > 0 || !cl.connected(); }
};

struct ProxyEnt { Str host, user, pass, secret; int port = 0; bool mtp = false; };
static Str urlParam(const Str &q, const char *k) {
  Str key = Str(k) + "="; size_t p = 0;
  while (true) { size_t f = q.find(key, p); if (f == Str::npos) return ""; if (f == 0 || q[f - 1] == '?' || q[f - 1] == '&') { size_t e = q.find('&', f); Str v = q.substr(f + key.size(), e == Str::npos ? Str::npos : e - f - key.size()); return v; } p = f + 1; }
}
static std::vector<ProxyEnt> parseProxies(const Str &txt) {
  // SOCKS5: host:port | host:port:user:pass | tg://socks?server=..&port=..&user=..&pass=..
  // MTProto: host:port:secret | tg://proxy?server=..&port=..&secret=.. | https://t.me/proxy?...
  std::vector<ProxyEnt> o;
  for (Str &l0 : splitLines(txt)) {
    Str l; for (char ch : l0) if (ch != ' ' && ch != '\t' && ch != '\r') l += ch;
    if (l.empty() || l[0] == '#') continue;
    ProxyEnt e; size_t q = l.find('?');
    if (q != Str::npos && (l.find("proxy?") != Str::npos || l.find("socks?") != Str::npos)) {
      Str qs = l.substr(q + 1); e.host = urlParam(qs, "server"); e.port = atoi(urlParam(qs, "port").c_str());
      e.secret = urlParam(qs, "secret"); e.user = urlParam(qs, "user"); e.pass = urlParam(qs, "pass"); e.mtp = !e.secret.empty() && l.find("socks?") == Str::npos;
    } else {
      if (l.compare(0, 9, "socks5://") == 0) l = l.substr(9);
      std::vector<Str> parts; size_t i = 0;
      while (true) { size_t c = l.find(':', i); if (c == Str::npos) { parts.push_back(l.substr(i)); break; } parts.push_back(l.substr(i, c - i)); i = c + 1; }
      if (parts.size() < 2) continue;
      e.host = parts[0]; e.port = atoi(parts[1].c_str());
      if (parts.size() == 3 && mtp_is_hex(parts[2]) && parts[2].size() >= 32) { e.mtp = true; e.secret = parts[2]; }
      else if (parts.size() >= 4) { e.user = parts[2]; e.pass = parts[3]; }
    }
    if (e.mtp) { for (char &ch : e.secret) ch = tolower((unsigned char)ch); if (!mtp_parse_secret(e.secret).ok) continue; }
    if (e.port > 0 && !e.host.empty()) o.push_back(e);
  }
  return o;
}
// نتیجه‌ی پینگ هر پراکسی: >0 میلی‌ثانیه، -1 = خراب؛ نبودن = هنوز تست نشده
static std::map<Str, int> g_pg;
static Str proxyKey(const ProxyEnt &p) { return Str(p.mtp ? "M " : "S ") + p.host + ":" + std::to_string(p.port) + (p.mtp ? ":" + p.secret.substr(0, 40) : Str("")); }
static void pingsLoad() { g_pg.clear(); File f = LittleFS.open("/pings.txt", "r"); if (!f) return; while (f.available()) { Str l = f.readStringUntil('\n').c_str(); size_t t = l.rfind('\t'); if (t != Str::npos) g_pg[l.substr(0, t)] = atoi(l.c_str() + t + 1); } f.close(); }
static void pingsSave() { File f = LittleFS.open("/pings.txt", "w"); if (!f) return; for (auto &kv : g_pg) f.printf("%s\t%d\n", kv.first.c_str(), kv.second); f.close(); }
static Str g_pin, g_curKey, g_curDesc = "-"; static volatile int g_conn = -1;   // g_conn: -1 هنوز، 0 ناموفق، 1 متصل، 2 آخرین اتصال موفق (بین دو دور)
static void pinLoad() { File f = LittleFS.open("/pin.txt", "r"); if (!f) return; g_pin = f.readString().c_str(); f.close(); }
static void pinSave() { File f = LittleFS.open("/pin.txt", "w"); if (!f) return; f.print(g_pin.c_str()); f.close(); }
static int pingOf(const ProxyEnt &p) { auto it = g_pg.find(proxyKey(p)); return it == g_pg.end() ? 0 : it->second; }   // 0 = ناشناخته
static void orderProxies(std::vector<ProxyEnt> &v);
static void orderProxies0(std::vector<ProxyEnt> &v) {     // سالم‌ها به ترتیب پینگ، سپس تست‌نشده‌ها، آخر خراب‌ها
  auto rank = [](int m) { return m > 0 ? 0 : m == 0 ? 1 : 2; };
  std::stable_sort(v.begin(), v.end(), [&](const ProxyEnt &a, const ProxyEnt &b) { int x = pingOf(a), y = pingOf(b); if (rank(x) != rank(y)) return rank(x) < rank(y); return x > 0 && y > 0 ? x < y : false; });
}
static int g_proxyIdx = 0;
static volatile bool g_poolNow = false; static volatile int g_linkFails = 0; static Str g_lastOpenKey;
// پراکسی‌ای که وصل می‌شود ولی جواب نمی‌دهد → خراب؛ اگر کمتر از ۳ سالم ماند، لیست از GitHub دوباره ساخته می‌شود
static void markBad(const Str &key) {
  if (key.empty() || key == g_pin) return;
  g_pg[key] = -1; pingsSave(); g_linkFails++;
  int good = 0; for (auto &kv : g_pg) if (kv.second > 0) good++;
  if (good < 3) g_poolNow = true;
}
struct Config; static std::vector<ProxyEnt> allProxies(const Config &c);

// ───────────── ساخت کلاینت زنده ─────────────
// اتصال به DC (مستقیم / SOCKS5 / MTProto) با ترتیب پراکسی‌ها؛ transport آماده (هنوز بایت پروتکل نفرستاده) یا nullptr
static Conn *openVia(WiFiConn &conn, MtpConn &mtc, std::vector<ProxyEnt> &prox, int dc, const uint8_t dip[4], uint16_t dport, bool track) {
  auto setCur = [&](const Str &key, const Str &desc, int st) { if (track) { g_curKey = key; g_curDesc = desc; g_conn = st; } };
  if (prox.empty()) {
    conn.close(); IPAddress ip(dip[0], dip[1], dip[2], dip[3]);
    if (!conn.cl.connect(ip, dport, 8000)) { logLine("direct connect failed"); setCur("", "direct (no proxy)", 0); return nullptr; }
    conn.cl.setNoDelay(true); setCur("", "direct (no proxy)", 1); return &conn;
  }
  for (size_t ix = 0; ix < prox.size(); ix++) {
    ProxyEnt &p = prox[ix]; bool pinned = !g_pin.empty() && proxyKey(p) == g_pin; if (!pinned && pingOf(p) < 0 && ix + 1 < prox.size()) continue;
    conn.close(); char err[80] = ""; bool ok = false; Conn *t = &conn;
    if (track) { setStatus("connecting via " + p.host); logLine(("connecting via " + p.host + ":" + std::to_string(p.port)).c_str()); }
    if (!conn.cl.connect(p.host.c_str(), p.port, 8000)) { logLine(("proxy unreachable: " + p.host).c_str()); }
    else {
      conn.cl.setNoDelay(true);
      if (p.mtp) { MtpSecret sc = mtp_parse_secret(p.secret); ok = mtc.handshake(&conn, sc, dc, hal_unix(), err, sizeof err); t = &mtc; if (!ok) logLine((p.host + " (mtproto): " + err).c_str()); }
      else { ok = socks5_handshake(conn, dip, dport, p.user.c_str(), p.pass.c_str(), err, sizeof err); if (!ok) logLine((p.host + ": " + err).c_str()); }
    }
    if (ok) { if (track) { logLine(("connected via " + p.host + ":" + std::to_string(p.port)).c_str()); } g_lastOpenKey = proxyKey(p); setCur(proxyKey(p), Str(p.mtp ? "MTProto " : "SOCKS5 ") + p.host + ":" + std::to_string(p.port) + (pingOf(p) > 0 ? " · " + std::to_string(pingOf(p)) + " ms" : Str("")) + (pinned ? " · 📌" : ""), 1); return t; }
    g_pg[proxyKey(p)] = -1; pingsSave();
  }
  setCur("", "none reachable", 0); return nullptr;
}
static int g_learnedPage = 0;                       // کوچک‌ترین اندازه‌ی صفحه‌ای که قبلاً جواب داده؛ دور بعد از همان شروع می‌شود
struct Live {
  MtClient *mt = nullptr; WiFiConn *conn = nullptr; Hunter *h = nullptr; std::vector<ProxyEnt> prox; SessionInfo ss; MtpConn mtc;
  ~Live() { if (h && h->pageSize > 0) g_learnedPage = h->pageSize; delete h; delete conn; delete mt; }
};
static bool buildLive(Live &L, const Config &c, const HCfg &hc) {
  L.ss = parseSession(c.session);
  if (!L.ss.ok) { logLine("bad/missing session string"); return false; }
  L.prox = allProxies(c); orderProxies(L.prox);
  L.mt = new MtClient(); L.conn = new WiFiConn(); L.h = new Hunter();
  L.mt->setKey(L.ss.key); L.mt->apiId = c.apiId; L.mt->logf = [](const char *m) { logLine(m); };
  size_t maxF = 64 * 1024, maxI = 128 * 1024; int page = 10;
  #if defined(BOARD_HAS_PSRAM) || defined(CONFIG_SPIRAM)
  if (psramFound()) { maxF = 512 * 1024; maxI = 1024 * 1024; page = 50; }
  #endif
  if (g_learnedPage > 0 && g_learnedPage < page) page = g_learnedPage;
  L.mt->maxFrame = maxF; L.mt->maxInflate = maxI;
  Live *pl = &L;
  L.h->mt = L.mt; L.h->st = &g_store; L.h->cfg = hc; L.h->stop = &g_stop; L.h->log = [](const char *m) { logLine(m); }; L.h->pageSize = page; L.h->sendGapMs = hc.gapMs;
  L.h->onAdded = [](const Str &src, const Str &title, int num) { (void)num; histAdd(src, title); };
  L.h->status = [](const char *m) { setStatus(m); };
  L.h->onLinkFail = []() { markBad(g_curKey); };
  L.h->connect = [pl]() -> bool { Conn *t = openVia(*pl->conn, pl->mtc, pl->prox, pl->ss.dc ? pl->ss.dc : 2, pl->ss.ip, pl->ss.port, true); return t && pl->mt->begin(t); };
  return true;
}


// ───────────── پراکسی خودکار: خواندن منبع‌های GitHub، تست، نگه‌داشتن ۱۰–۲۰ تای سالم ─────────────
static const char DEF_PSRC[] =
  "https://raw.githubusercontent.com/SoliSpirit/mtproto/master/all_proxies.txt\n"
  "https://raw.githubusercontent.com/ALIILAPRO/MTProtoProxy/main/mtproto.txt\n"
  "https://raw.githubusercontent.com/Grim1313/mtproto-for-telegram/master/all_proxies.txt\n"
  "https://raw.githubusercontent.com/Surfboardv2ray/TGProto/main/proxies.txt";
static Str poolRead() { File f = LittleFS.open("/pool.txt", "r"); if (!f) return ""; Str o = f.readString().c_str(); f.close(); return o; }
static std::vector<ProxyEnt> allProxies(const Config &c) {          // دستی + استخر خودکار (بدون تکراری)
  std::vector<ProxyEnt> v = parseProxies(c.proxies);
  if (c.pAuto) { std::map<Str, int> seen; for (auto &p : v) seen[proxyKey(p)] = 1; for (auto &p : parseProxies(poolRead())) if (!seen.count(proxyKey(p))) v.push_back(p); }
  return v;
}
static Str proxyLine(const ProxyEnt &p) { return p.host + ":" + std::to_string(p.port) + (p.mtp ? ":" + p.secret : (p.user.empty() ? Str("") : ":" + p.user + ":" + p.pass)); }
static void poolSave(std::vector<ProxyEnt> v) { orderProxies(v); File f = LittleFS.open("/pool.txt", "w"); if (!f) return; for (auto &p : v) if (pingOf(p) > 0) { f.print(proxyLine(p).c_str()); f.print('\n'); } f.close(); }
static void orderProxies(std::vector<ProxyEnt> &v) {      // پین‌شده (اگر هست) اول، بقیه به ترتیب پینگ
  orderProxies0(v); if (g_pin.empty()) return;
  for (size_t i = 0; i < v.size(); i++) if (proxyKey(v[i]) == g_pin) { ProxyEnt t = v[i]; v.erase(v.begin() + i); v.insert(v.begin(), t); break; }
}
static int g_poolCnt = 0; static uint32_t g_lastRefreshMs = 0, g_lastRerankMs = 0;

// یک تست کامل MTProto/SOCKS5 → ms (یا -1)
static int testProxy(WiFiConn &wc, MtpConn &mc, const ProxyEnt &p, const SessionInfo &ss) {
  uint8_t ip[4] = {149, 154, 167, 51}; uint16_t port = 443; int dc = 2;
  if (ss.ok) { memcpy(ip, ss.ip, 4); port = ss.port; dc = ss.dc ? ss.dc : 2; }
  int ms = -1; char err[80] = ""; wc.close();
  if (wc.cl.connect(p.host.c_str(), p.port, 4000)) {
    wc.cl.setNoDelay(true);
    if (p.mtp) { MtpSecret sc = mtp_parse_secret(p.secret); if (mc.handshake(&wc, sc, dc, hal_unix(), err, sizeof err)) ms = hk_pq_ping(mc, 5000); }
    else if (socks5_handshake(wc, ip, port, p.user.c_str(), p.pass.c_str(), err, sizeof err)) ms = hk_pq_ping(wc, 5000);
  }
  wc.close(); return ms;
}
// دانلود یک منبع https (HTTP/1.0 تا chunked نشود) و نمونه‌گیری تصادفی از پراکسی‌های MTProto آن
static bool fetchCandidates(const Str &url, size_t maxKeep, std::vector<ProxyEnt> &out, size_t &total) {
  size_t a = url.find("://"); if (a == Str::npos) return false; Str rest = url.substr(a + 3); size_t sl = rest.find('/'); if (sl == Str::npos) return false;
  Str host = rest.substr(0, sl), path = rest.substr(sl);
  WiFiClientSecure cl; cl.setInsecure();
  if (!cl.connect(host.c_str(), 443, 10000)) return false;
  g_txB += 150;
  cl.print(("GET " + path + " HTTP/1.0\r\nHost: " + host + "\r\nUser-Agent: tg-hunter\r\nConnection: close\r\n\r\n").c_str());
  Str line; bool body = false; uint32_t t0 = millis(), lastRx = millis(); total = 0; size_t seen = 0;
  while ((cl.connected() || cl.available()) && !g_stop && millis() - t0 < 60000 && millis() - lastRx < 15000) {
    if (!cl.available()) { delay(5); continue; }
    lastRx = millis(); int ch = cl.read(); if (ch < 0) continue; g_rxB++;
    if (ch != '\n') { if (line.size() < 600) line += (char)ch; continue; }
    if (!body) { if (line.empty() || line == "\r") body = true; line.clear(); continue; }
    std::vector<ProxyEnt> one = parseProxies(line); line.clear();
    for (auto &e : one) if (e.mtp) {
      seen++; total++;
      if (out.size() < maxKeep) out.push_back(e);
      else { size_t r = (size_t)(esp_random() % seen); if (r < maxKeep) out[r] = e; }   // reservoir sampling
    }
    if ((seen & 255) == 0) vTaskDelay(1);
  }
  cl.stop(); return total > 0;
}
// استخر را تازه می‌کند: اول سالم‌های قبلی را دوباره می‌سنجد، بعد از منبع‌ها به ترتیب پر می‌کند تا target
static void refreshPool(const Config &c, bool full) {
  uint32_t t0 = millis(); g_lastRefreshMs = t0 ? t0 : 1; int target = c.pTarget < 10 ? 10 : c.pTarget > 20 ? 20 : c.pTarget;
  SessionInfo ss = parseSession(c.session); WiFiConn wc; MtpConn mc; std::vector<ProxyEnt> keep; char b[160];
  std::vector<ProxyEnt> old = parseProxies(poolRead());
  for (size_t i = 0; i < old.size() && !g_stop; i++) {
    snprintf(b, sizeof b, "re-testing pool %u/%u", (unsigned)i + 1, (unsigned)old.size()); setStatus(b);
    int ms = testProxy(wc, mc, old[i], ss); g_pg[proxyKey(old[i])] = ms; if (ms > 0) keep.push_back(old[i]); vTaskDelay(1);
  }
  snprintf(b, sizeof b, "pool: %u of %u old proxies still work", (unsigned)keep.size(), (unsigned)old.size()); logLine(b);
  std::map<Str, int> have; for (auto &p : keep) have[proxyKey(p)] = 1; for (auto &p : parseProxies(c.proxies)) have[proxyKey(p)] = 1;
  Str srcTxt = c.pSrc.empty() ? Str(DEF_PSRC) : c.pSrc; std::vector<Str> srcs = splitLines(srcTxt);
  for (size_t si = 0; si < srcs.size() && !g_stop && (int)keep.size() < target; si++) {
    snprintf(b, sizeof b, "downloading source %u/%u", (unsigned)si + 1, (unsigned)srcs.size()); setStatus(b);
    std::vector<ProxyEnt> cand; size_t total = 0;
    if (!fetchCandidates(srcs[si], 160, cand, total)) { snprintf(b, sizeof b, "source %u unreachable / empty", (unsigned)si + 1); logLine(b); continue; }
    snprintf(b, sizeof b, "source %u: %u MTProto proxies, testing a sample of %u", (unsigned)si + 1, (unsigned)total, (unsigned)cand.size()); logLine(b);
    int tested = 0, good = 0;
    for (auto &p : cand) {
      if ((int)keep.size() >= target || g_stop) break; if (have.count(proxyKey(p))) continue; have[proxyKey(p)] = 1;
      snprintf(b, sizeof b, "testing %d (found %d/%d)", ++tested, (int)keep.size(), target); setStatus(b);
      int ms = testProxy(wc, mc, p, ss); g_pg[proxyKey(p)] = ms; if (ms > 0) { keep.push_back(p); good++; snprintf(b, sizeof b, "✓ %s:%d  %d ms", p.host.c_str(), p.port, ms); logLine(b); }
      vTaskDelay(1);
    }
    snprintf(b, sizeof b, "source %u: %d working (pool %u/%d)", (unsigned)si + 1, good, (unsigned)keep.size(), target); logLine(b);
  }
  poolSave(keep); pingsSave(); g_poolCnt = (int)keep.size(); g_lastRerankMs = millis();
  snprintf(b, sizeof b, "pool ready: %u working proxies (%lu s)", (unsigned)keep.size(), (unsigned long)((millis() - t0) / 1000)); logLine(b); setStatus("idle");
  notify(keep.empty() ? 1 : 2, keep.empty() ? Str("🚨 هیچ پراکسی سالمی پیدا نشد (منبع‌ها در دسترس نیستند؟)") : "🧦 استخر پراکسی آماده شد: " + std::to_string(keep.size()) + " پراکسی سالم");
}

// ───────────── تست پینگ پراکسی‌ها ─────────────
static volatile bool g_pingNow = false, g_pingAll = true;
static void runPing(bool all) {
  Config c; loadCfg(c); std::vector<ProxyEnt> v = allProxies(c);
  if (v.empty()) { logLine("no proxies to test"); return; }
  SessionInfo ss = parseSession(c.session); uint8_t ip[4] = {149, 154, 167, 51}; uint16_t port = 443; int dc = 2;
  if (ss.ok) { memcpy(ip, ss.ip, 4); port = ss.port; dc = ss.dc ? ss.dc : 2; }
  WiFiConn wc; MtpConn mc; int n = 0, good = 0; size_t tot = std::min<size_t>(v.size(), 60);
  for (size_t i = 0; i < tot && !g_stop; i++) {
    ProxyEnt &p = v[i]; Str k = proxyKey(p); if (!all && g_pg.count(k)) continue;
    char b[120]; snprintf(b, sizeof b, "testing %u/%u %s", (unsigned)i + 1, (unsigned)tot, p.host.c_str()); setStatus(b);
    int ms = -1; wc.close(); char err[80] = "";
    if (wc.cl.connect(p.host.c_str(), p.port, 5000)) {
      wc.cl.setNoDelay(true);
      if (p.mtp) { MtpSecret sc = mtp_parse_secret(p.secret); if (mc.handshake(&wc, sc, dc, hal_unix(), err, sizeof err)) ms = hk_pq_ping(mc, 6000); }
      else if (socks5_handshake(wc, ip, port, p.user.c_str(), p.pass.c_str(), err, sizeof err)) ms = hk_pq_ping(wc, 6000);
    }
    wc.close(); g_pg[k] = ms; n++; if (ms > 0) good++;
    snprintf(b, sizeof b, "ping %s %s:%d → %s", p.mtp ? "MTProto" : "SOCKS5", p.host.c_str(), p.port, ms > 0 ? (std::to_string(ms) + " ms").c_str() : "FAILED"); logLine(b);
    vTaskDelay(1);
  }
  pingsSave(); char b[100]; snprintf(b, sizeof b, "proxy test done: %d tested, %d working", n, good); logLine(b); setStatus("idle");
}

// ───────────── یک دور صید ─────────────
static bool makeHCfg(const Config &c, HCfg &hc) {
  hc.tpl = c.tpl; hc.dstTag = c.dstTag; hc.dstTitle = c.dstTitle; hc.start = c.start < 1 ? 1 : c.start; hc.per = c.per < 1 ? 15 : c.per > 5000 ? 5000 : c.per; hc.cap = c.cap < 1 ? 10 : c.cap;
  hc.nextNum = c.nextNum; hc.kindsAll = c.kinds == "all";
  hc.co.mode = (c.capMode == "clear" || c.capMode == "edit" || c.capMode == "keep") ? c.capMode : Str("template"); hc.co.rules = c.rules; hc.co.prefix = c.prefix; hc.co.suffix = c.suffix;
  hc.co.nolinks = c.noLinks; hc.co.nomen = c.noMen; hc.co.nohash = c.noHash;
  double g = atof(c.gap.c_str()); hc.gapMs = (int)((g < 0 ? 0 : g > 3600 ? 3600 : g) * 1000);
  if (!parsePeer(c.dst, hc.dst)) { logLine("destination not set"); return false; }
  for (Str &l : splitLines(c.srcs)) { Peer p; if (parsePeer(l, p)) hc.src.push_back(p); }
  return true;
}
static void runOnce(bool reindex) {
  Config c; if (!loadCfg(c)) { logLine("no config — send the session from the PC app first"); return; }
  HCfg hc; if (!makeHCfg(c, hc)) return;
  if (hc.src.empty()) { logLine("no sources set"); return; }
  if (reindex) { g_store.setI("wgen", g_store.getI("wgen", 0) + 1); g_store.haveReset(); logLine("index reset — full rescan of destination starts"); }
  if (c.pAuto) {                                       // استخر خودکار: خالی/کم‌شده → از منبع‌ها دوباره بساز؛ هر ۶ ساعت یک‌بار هم دوباره بسنج
    int okc = 0; for (ProxyEnt &p : allProxies(c)) if (pingOf(p) >= 0 && g_pg.count(proxyKey(p))) okc++;
    bool never = g_lastRefreshMs == 0, low = okc < 3, stale = g_lastRerankMs && millis() - g_lastRerankMs > 6UL * 3600UL * 1000UL;
    if ((never && okc < (int)c.pTarget) || low || stale) { if (!g_lastRefreshMs || millis() - g_lastRefreshMs > 120000UL || stale) refreshPool(c, false); }
  }
  { bool unk = false; for (ProxyEnt &p : allProxies(c)) if (!g_pg.count(proxyKey(p))) unk = true; if (unk) runPing(false); }
  Live L; if (!buildLive(L, c, hc)) return;
  Hunter *h = L.h;
  setStatus("running"); g_running = true;
  HResult r = h->run(); int guard = 0;
  while (r.indexIncomplete && !g_stop && ++guard < 20) r = h->run();
  g_running = false; g_conn = r.ok ? 2 : 0;
  char b[160]; snprintf(b, sizeof b, "round done: +%d (found %d, errors %d), last number %lld%s", r.added, r.found, r.errors, (long long)r.last, r.note.empty() ? "" : (" — " + r.note).c_str());
  logLine(b);
  lockM(); g_lastRound = b; g_lastAdded = r.added; g_lastNum = r.last; unlockM();
  roundAdd(r.added, r.found, r.errors);
  if (r.added > 0) notify(2, "🎵 دور تمام شد: " + std::to_string(r.added) + " مورد اضافه شد (آخرین شماره " + std::to_string((long long)r.last) + ")" + (r.errors ? "\n⚠️ خطا: " + std::to_string(r.errors) : Str("")) + "\n🧦 " + g_curDesc);
  else if (r.errors > 0 || !r.ok) notify(1, "⚠️ دور بدون موفقیت تمام شد: " + (r.note.empty() ? Str("خطا") : r.note) + "\n🧦 " + g_curDesc);
  if (r.fatal) notify(1, "🚨 نشست تلگرام رد شد (کلید لغو یا تکراری). اجرای خودکار متوقف شد؛ با برنامه‌ی PC نشست تازه بساز.");
  if (r.fatal) { logLine("FATAL: the session was rejected (key revoked/duplicated). Auto-run is paused; create a fresh session with the PC app."); c.enabled = 0; saveCfg(c); }
  else if (r.ok && c.nextNum > 0) { c.nextNum = 0; saveCfg(c); }               // شماره‌ی دستی یک‌بار مصرف
  if (c.pAuto && !r.ok && r.note.find("connect") != Str::npos) { g_lastRerankMs = 1; g_lastRefreshMs = 0; }       // اتصال نشد → دور بعد استخر تازه می‌شود
  setStatus(r.fatal ? "paused (session rejected)" : "idle");
}
static void runIndex(bool full) {                                                // فقط ایندکس مقصد (بدون ارسال)
  Config c; if (!loadCfg(c)) { logLine("no config — send the session from the PC app first"); return; }
  HCfg hc; if (!makeHCfg(c, hc)) return;
  if (full) { g_store.haveReset(); logLine("index reset — full rescan of destination starts"); }
  Live L; if (!buildLive(L, c, hc)) return;
  setStatus("indexing destination"); HResult r; int guard = 0; bool ok;
  do { r = HResult(); ok = L.h->indexUpdate(r); } while (!ok && r.indexIncomplete && !g_stop && ++guard < 60);
  L.h->disconnect();
  char b[100]; snprintf(b, sizeof b, ok ? "index ready: %u keys, last id %lld" : "index not finished (%u keys so far; press again)", (unsigned)g_store.haveCount(), (long long)g_store.getI("max", 0)); logLine(b);
  setStatus("idle");
}

// ───────────── گرفتن فهرست چت‌ها از تلگرام ─────────────
static void runDialogs() {
  Config c; if (!loadCfg(c) || c.session.empty()) { logLine("no session yet — create the session in the PC app and send it first"); return; }
  HCfg hc; Live L; if (!buildLive(L, c, hc)) return;
  setStatus("fetching chat list"); std::vector<DlgEnt> d; Str err; bool fatal = false;
  if (!L.h->getDialogs(d, err, fatal)) { logLine(("chat list failed: " + err).c_str()); setStatus("idle"); return; }
  L.h->disconnect();
  File f = LittleFS.open("/dialogs.tmp", "w"); if (!f) { logLine("cannot write dialog list"); return; }
  int n = 0;
  for (DlgEnt &e : d) {
    if (e.kind == "other") continue; Str nm = e.name; for (char &ch : nm) if (ch == '|' || ch == '\n' || ch == '\r') ch = ' ';
    f.printf("%c|%lld|%lld|", e.type, (long long)e.id, (long long)e.hash); f.print(nm.c_str()); f.print('|');
    f.print(e.type == 'H' ? "گروه ساده" : e.kind == "channel" ? "کانال" : "گروه"); f.print('|'); if (!e.user.empty()) { f.print('@'); f.print(e.user.c_str()); } f.print('\n'); n++;
  }
  f.close(); LittleFS.remove("/dialogs.txt"); LittleFS.rename("/dialogs.tmp", "/dialogs.txt");
  char b[60]; snprintf(b, sizeof b, "chat list updated: %d channels/groups", n); logLine(b); setStatus("idle");
}

// ───────────── پیام‌های خودکار ─────────────
static std::vector<uint32_t> g_msgNext; static Str g_msgSig;
static void runMsgs(const Config &c, const std::vector<int> &due, const std::vector<MsgEnt> &ents) {
  HCfg hc; Live L; if (!buildLive(L, c, hc)) return;
  setStatus("sending scheduled messages");
  for (int ix : due) {
    if (g_stop) break;
    const MsgEnt &m = ents[ix]; Peer p; p.type = m.ptype; p.id = m.id; p.hash = m.hash; Str err; bool fatal = false;
    bool ok = L.h->sendText(p, m.text, err, fatal);
    char b[140]; snprintf(b, sizeof b, "scheduled message #%d %s%s%s", ix + 1, ok ? "sent" : "FAILED: ", ok ? "" : err.c_str(), "");
    logLine(b);
    if (ok && m.mode == 'd') g_store.setI(("md" + std::to_string(ix)).c_str(), (time(nullptr) + (int64_t)c.tzMin * 60) / 86400);
    if (fatal) break;
    hal_sleep_ms(1500);
  }
  L.h->disconnect(); setStatus("idle");
}
static void checkMsgs(const Config &c) {
  std::vector<MsgEnt> ents;
  for (Str &l : splitLines(c.msgs)) { MsgEnt m; if (hk_parse_msg(l, m)) ents.push_back(m); }
  if (ents.empty()) return;
  if (g_msgSig != c.msgs || g_msgNext.size() != ents.size()) { g_msgSig = c.msgs; g_msgNext.assign(ents.size(), 0); for (size_t i = 0; i < ents.size(); i++) g_msgNext[i] = millis() + (ents[i].mode == 'i' ? (uint32_t)ents[i].val * 60000UL : 0); }
  time_t now = time(nullptr); if (now < 1700000000) return;                       // ساعت هنوز از NTP نیامده
  int64_t local = (int64_t)now + (int64_t)c.tzMin * 60; std::vector<int> due;
  for (size_t i = 0; i < ents.size(); i++) {
    if (ents[i].mode == 'i') { if ((int32_t)(millis() - g_msgNext[i]) >= 0) { due.push_back((int)i); g_msgNext[i] = millis() + (uint32_t)ents[i].val * 60000UL; } }
    else if (hk_daily_due(local, ents[i].hh, ents[i].mm, g_store.getI(("md" + std::to_string(i)).c_str(), -1))) due.push_back((int)i);
  }
  if (!due.empty()) runMsgs(c, due, ents);
}


// ───────────── تاریخچه، رویدادها و اعلان‌ها ─────────────
static Str g_botMsg = "no token", g_bootReason; static volatile int g_botSt = 0;      // 0 غیرفعال، 1 در حال اتصال، 2 آنلاین
static int64_t g_ownerUid = 0, g_ownerHash = 0; static int g_notifyLevel = 2; static std::vector<Str> g_notes;
static uint32_t g_lastOkMs = 0, g_bootMs = 0; static volatile uint32_t g_restartAt = 0;
static Str fsRead(const char *p) { File f = LittleFS.open(p, "r"); if (!f) return ""; Str o = f.readString().c_str(); f.close(); return o; }
static void fsWrite(const char *p, const Str &t) { File f = LittleFS.open(p, "w"); if (!f) return; f.print(t.c_str()); f.close(); }
static void ownerLoad() { Str t = fsRead("/owner.txt"); size_t a = t.find('|'); if (a == Str::npos) { g_ownerUid = g_ownerHash = 0; return; } g_ownerUid = atoll(t.c_str()); g_ownerHash = atoll(t.c_str() + a + 1); }
static void ownerSave() { fsWrite("/owner.txt", g_ownerUid ? std::to_string((long long)g_ownerUid) + "|" + std::to_string((long long)g_ownerHash) : Str("")); }
static void notify(int lvl, const Str &t) { if (g_notifyLevel < lvl || lvl <= 0) return; lockM(); g_notes.push_back(t); if (g_notes.size() > 12) g_notes.erase(g_notes.begin()); unlockM(); }
static Str cleanField(Str s) { for (char &ch : s) if (ch == '|' || ch == '\n' || ch == '\r') ch = ' '; return s; }
static void capFile(const char *path, size_t maxB, size_t keepB) {
  File f = LittleFS.open(path, "r"); if (!f) return; size_t n = f.size(); if (n <= maxB) { f.close(); return; }
  Str all = f.readString().c_str(); f.close(); size_t cut = all.size() - keepB; size_t nl = all.find('\n', cut); all = nl == Str::npos ? Str("") : all.substr(nl + 1); fsWrite(path, all);
}
static void histAdd(const Str &src, const Str &title) {
  File f = LittleFS.open("/hist.txt", "a"); if (!f) return;
  f.printf("%lld|", (long long)hal_unix()); f.print(cleanField(src).c_str()); f.print('|'); f.print(cleanField(title).c_str()); f.print('\n'); f.close(); capFile("/hist.txt", 60000, 40000);
}
static void roundAdd(int added, int found, int errors) {
  File f = LittleFS.open("/rounds.txt", "a"); if (!f) return;
  f.printf("%lld|%d|%d|%d|", (long long)hal_unix(), added, found, errors); f.print(cleanField(g_curDesc).c_str()); f.print('\n'); f.close(); capFile("/rounds.txt", 14000, 9000);
}
static std::vector<HistEnt> histLoad() { return hist_parse(fsRead("/hist.txt")); }
static void doRestart(const Str &why) { fsWrite("/boot.txt", why); logLine(("restarting: " + why).c_str()); delay(700); ESP.restart(); }

// ───────────── کنترل از راه دور: دستورهای ربات ─────────────
static void dcIp(int dc, uint8_t ip[4]) {
  static const uint8_t T[6][4] = {{149, 154, 167, 51}, {149, 154, 175, 53}, {149, 154, 167, 51}, {149, 154, 175, 100}, {149, 154, 167, 91}, {91, 108, 56, 130}};
  memcpy(ip, T[dc >= 1 && dc <= 5 ? dc : 2], 4);
}
struct BotOut { Str text; bool kb = false; bool restart = false; };
static const std::vector<std::vector<BStr>> BOT_KB = {{"وضعیت", "اجرا", "روشن/خاموش"}, {"پراکسی", "لاگ", "راهنما"}};

static Str lastLines(int n) { lockM(); Str o; int from = (int)g_log.size() - n; if (from < 0) from = 0; for (size_t i = from; i < g_log.size(); i++) { o += g_log[i]; o += "\n"; } unlockM(); return o; }
static Str botStatus() {
  Config c; loadCfg(c); Str o = "🤖 TG Hunter · " + jal_str((long long)hal_unix(), c.tzMin) + "\n━━━━━━━━━━━━━━\n"; char b[200];
  lockM(); Str st = g_status, lr = g_lastRound; unlockM();
  o += "⚙️ حالت: " + st + (g_running ? " (در حال کار)" : "") + "\n";
  o += Str("📡 اتصال: ") + (g_conn == 1 ? "✅ متصل" : g_conn == 2 ? "✅ آخرین اتصال موفق" : g_conn == 0 ? "❌ ناموفق" : "—") + "\n";
  o += "🧦 پراکسی: " + g_curDesc + "\n";
  int okp = 0, tot = 0; for (ProxyEnt &p : allProxies(c)) { tot++; if (pingOf(p) > 0) okp++; }
  snprintf(b, sizeof b, "🗂 پراکسی سالم: %d از %d (استخر خودکار: %s)\n", okp, tot, c.pAuto ? "روشن" : "خاموش"); o += b;
  o += "📝 آخرین دور: " + lr + "\n";
  long nx = (long)(((int32_t)(g_nextRunMs - millis())) / 1000); snprintf(b, sizeof b, "⏱ دور بعدی: %s\n", c.enabled ? (nx > 0 ? ("تا " + fmt_dur(nx)).c_str() : "به‌زودی") : "خاموش (غیرفعال)"); o += b;
  snprintf(b, sizeof b, "🎯 منابع: %d · مقصد: %s\n", (int)splitLines(c.srcs).size(), c.dst.empty() ? "تنظیم نشده" : c.dstTitle.c_str()); o += b;
  snprintf(b, sizeof b, "🔧 هر %d دقیقه · سقف %d · %d پست از هر منبع\n", c.minutes, c.cap, c.per); o += b;
  snprintf(b, sizeof b, "🗃 ایندکس: %u کلید\n", (unsigned)g_store.haveCount()); o += b;
  snprintf(b, sizeof b, "💾 %u KB آزاد · روشن %s\n", (unsigned)(ESP.getFreeHeap() / 1024), fmt_dur((millis() - g_bootMs) / 1000).c_str()); o += b;
  return o;
}
static Str botSettings() {
  Config c; loadCfg(c); char b[220]; Str o = "⚙️ تنظیمات فعلی (برای تغییر، دستور کنار هر مورد را بفرست)\n━━━━━━━━━━━━━━\n";
  snprintf(b, sizeof b, "فعال: %s  → /enable  /disable\n", c.enabled ? "روشن" : "خاموش"); o += b;
  snprintf(b, sizeof b, "هر چند دقیقه: %d  → /set minutes 20\n", c.minutes); o += b;
  snprintf(b, sizeof b, "سقف افزودن در هر دور: %d  → /set cap 30\n", c.cap); o += b;
  snprintf(b, sizeof b, "از هر منبع چند پست: %d  → /set per 200\n", c.per); o += b;
  snprintf(b, sizeof b, "نوع محتوا: %s  → /set kinds audio|all\n", c.kinds.c_str()); o += b;
  snprintf(b, sizeof b, "کپشن: %s  → /set capmode template|edit|keep|clear\n", c.capMode.c_str()); o += b;
  snprintf(b, sizeof b, "فاصله‌ی ارسال: %s ثانیه  → /set gap 2\n", c.gap.c_str()); o += b;
  snprintf(b, sizeof b, "شماره‌ی بعدی: %d  → /set next 500 (۰ = خودکار)\n", c.nextNum); o += b;
  snprintf(b, sizeof b, "پراکسی خودکار: %s  → /set auto on|off\n", c.pAuto ? "روشن" : "خاموش"); o += b;
  snprintf(b, sizeof b, "تعداد پراکسی سالم: %d  → /set ptarget 12 (۱۰ تا ۲۰)\n", c.pTarget); o += b;
  snprintf(b, sizeof b, "اعلان‌ها: %s  → /notify all|important|off\n", c.botNotify == 2 ? "همه" : c.botNotify == 1 ? "فقط مهم" : "خاموش"); o += b;
  return o;
}
static Str botHelp() {
  return "❓ راهنمای دستورها\n━━━━━━━━━━━━━━\n📊 /status — وضعیت کامل\n📈 /stats [ساعت] — آمار (مثلاً /stats 24)\n🎵 /last [n] — آخرین موارد افزوده‌شده\n▶️ /run — همین حالا یک دور\n⏹ /stop — توقف\n/enable /disable — روشن/خاموش کردن اجرای خودکار\n"
         "🧦 /proxies — فهرست و پینگ · /use N — انتخاب · /auto — انتخاب خودکار\n🔄 /pool — دانلود دوباره‌ی پراکسی‌ها · /ping — تست پینگ\n⚙️ /settings — تنظیمات · /set کلید مقدار\n📡 /sources — منابع · /chats [صفحه] — فهرست چت‌ها · /addsrc N · /delsrc N · /setdst N · /refreshchats\n"
         "📜 /log [n] — آخرین خطوط لاگ\n🔔 /notify all|important|off\n🔁 /restart — ری‌استارت · /unpair — جدا کردن مالک";
}
static std::vector<ProxyEnt> orderedProxies() { Config c; loadCfg(c); std::vector<ProxyEnt> v = allProxies(c); orderProxies(v); return v; }
static Str botProxies() {
  std::vector<ProxyEnt> v = orderedProxies(); if (v.empty()) return "هیچ پراکسی‌ای نیست؛ /pool را بفرست تا از منبع‌ها بگیرد.";
  Str o = "🧦 پراکسی‌ها (به ترتیب پینگ)\n━━━━━━━━━━━━━━\n"; char b[160]; int i = 0;
  for (ProxyEnt &p : v) { if (++i > 18) { o += "…\n"; break; } int m = pingOf(p); Str k = proxyKey(p);
    snprintf(b, sizeof b, "%d) %s%s %s %s:%d — %s\n", i, k == g_curKey ? "●" : "", k == g_pin ? "📌" : "", p.mtp ? "MTProto" : "SOCKS5", p.host.c_str(), p.port, m > 0 ? (std::to_string(m) + "ms").c_str() : m < 0 ? "❌ خراب" : "تست‌نشده"); o += b; }
  return o + "\n/use N · /auto · /ping";
}
static std::vector<Str> dialogLines() { return splitLines(fsRead("/dialogs.txt")); }
static Str field(const Str &l, int n) { size_t p = 0; for (int i = 0; i < n; i++) { p = l.find('|', p); if (p == Str::npos) return ""; p++; } size_t e = l.find('|', p); return l.substr(p, e == Str::npos ? Str::npos : e - p); }
static Str botSet(const Str &k, const Str &v) {
  Config c; loadCfg(c); int n = atoi(v.c_str());
  if (k == "minutes") { if (n < 1 || n > 100000) return "عدد نامعتبر (۱ تا ۱۰۰۰۰۰)"; c.minutes = n; }
  else if (k == "cap") { if (n < 1 || n > 1000) return "عدد نامعتبر (۱ تا ۱۰۰۰)"; c.cap = n; }
  else if (k == "per") { if (n < 1 || n > 5000) return "عدد نامعتبر (۱ تا ۵۰۰۰)"; c.per = n; }
  else if (k == "next") { if (n < 0) return "عدد نامعتبر"; c.nextNum = n; }
  else if (k == "kinds") { if (v != "audio" && v != "all") return "فقط audio یا all"; c.kinds = v; }
  else if (k == "capmode") { if (v != "template" && v != "edit" && v != "keep" && v != "clear") return "یکی از template|edit|keep|clear"; c.capMode = v; }
  else if (k == "gap") { double g = atof(v.c_str()); if (g < 0 || g > 3600) return "عدد نامعتبر"; c.gap = v; }
  else if (k == "auto") { c.pAuto = (v == "on" || v == "1"); }
  else if (k == "ptarget") { if (n < 10 || n > 20) return "۱۰ تا ۲۰"; c.pTarget = n; }
  else return "کلید ناشناخته. /settings را ببین.";
  if (!saveCfg(c)) return "ذخیره نشد ❌"; g_cfgDirty = true; return "✅ ذخیره شد: " + k + " = " + v + (k == "minutes" ? "\n(از دور بعدی اعمال می‌شود)" : "");
}
static void botCmdName(Str &t) {                      // دکمه‌های کیبورد → دستور
  struct { const char *pre; const char *cmd; } M[] = {{"وضعیت", "/status"}, {"اجرا", "/run"}, {"روشن/خاموش", "/toggle"}, {"پراکسی", "/proxies"}, {"لاگ", "/log"}, {"راهنما", "/help"}, {"📊", "/status"}, {"📈", "/stats 12"}, {"▶️", "/run"}, {"⏹", "/stop"}, {"🧦", "/proxies"}, {"🔄", "/pool"}, {"🎵", "/last"}, {"📜", "/log"}, {"⚙️", "/settings"}, {"📡", "/sources"}, {"🔁", "/restart"}, {"❓", "/help"}};
  for (auto &m : M) if (t.compare(0, strlen(m.pre), m.pre) == 0) { t = m.cmd; return; }
}
// مدیریت یک پیام کاربر. true = پاسخ آماده است
static bool botHandle(int64_t uid, int64_t hash, Str text, BotOut &out) {
  Config c; loadCfg(c);
  while (!text.empty() && (text.back() == ' ' || text.back() == '\n')) text.pop_back();
  botCmdName(text);
  size_t sp = text.find(' '); Str cmd = text.substr(0, sp), arg = sp == Str::npos ? Str("") : text.substr(sp + 1);
  size_t at = cmd.find('@'); if (at != Str::npos) cmd = cmd.substr(0, at);
  while (!arg.empty() && arg[0] == ' ') arg.erase(0, 1);
  if (g_ownerUid == 0) {                              // هنوز مالکی نیست: فقط /start کد
    if (cmd == "/start" && !arg.empty() && arg == c.botPair && !c.botPair.empty()) {
      g_ownerUid = uid; g_ownerHash = hash; ownerSave(); char b[12]; snprintf(b, sizeof b, "%06u", (unsigned)(esp_random() % 1000000)); c.botPair = b; saveCfg(c);
      out.text = "✅ وصل شدی! از این به بعد فقط تو می‌توانی این ربات را کنترل کنی.\n\n" + botHelp(); logLine("bot: owner paired"); out.kb = true; return true;
    }
    out.text = "👋 سلام! برای اتصال این ربات به ESP32 خودت، کد نمایش‌داده‌شده در صفحه‌ی ESP32 (یا برنامه‌ی PC) را اینطور بفرست:\n/start کد-شش-رقمی"; out.kb = false; return true;
  }
  if (uid != g_ownerUid) { out.text = "⛔ این ربات خصوصی است."; out.kb = false; return true; }
  if (hash && hash != g_ownerHash) { g_ownerHash = hash; ownerSave(); }
  if (cmd == "/start" || cmd == "/help" || cmd == "/menu") { out.text = cmd == "/menu" ? Str("منو ↓") : botHelp(); out.kb = true; }
  else if (cmd == "/status") out.text = botStatus();
  else if (cmd == "/stats") { int h = atoi(arg.c_str()); if (h < 1) h = 12; if (h > 720) h = 720; out.text = "📅 " + jal_str((long long)hal_unix(), c.tzMin) + "\n" + hist_stats(histLoad(), hal_unix(), h); }
  else if (cmd == "/last") { int n = atoi(arg.c_str()); if (n < 1) n = 10; if (n > 30) n = 30; std::vector<HistEnt> h = histLoad(); if (h.empty()) out.text = "هنوز موردی ثبت نشده."; else { out.text = "🎵 آخرین موارد افزوده‌شده\n━━━━━━━━━━━━━━\n"; long long now = hal_unix(); for (int i = (int)h.size() - 1, k = 0; i >= 0 && k < n; i--, k++) out.text += "• " + clip(h[i].title, 40) + " — " + clip(h[i].src, 24) + " (" + fmt_ago(now - h[i].t) + ")\n"; } }
  else if (cmd == "/run") { if (g_running) out.text = "⏳ در حال اجراست."; else { g_runNow = true; out.text = "▶️ شروع شد."; } }
  else if (cmd == "/stop") { g_stop = true; out.text = "⏹ توقف."; }
  else if (cmd == "/enable" || cmd == "/disable" || cmd == "/toggle") { c.enabled = cmd == "/toggle" ? !c.enabled : cmd == "/enable"; if (!c.enabled) g_stop = true; else g_nextRunMs = millis() + 3000; saveCfg(c); g_cfgDirty = true; out.text = c.enabled ? "● روشن" : "○ خاموش"; }
  else if (cmd == "/proxies") out.text = botProxies();
  else if (cmd == "/use") { std::vector<ProxyEnt> v = orderedProxies(); int n = atoi(arg.c_str()); if (n < 1 || n > (int)v.size()) out.text = "شماره نامعتبر؛ /proxies را ببین."; else { g_pin = proxyKey(v[n - 1]); pinSave(); out.text = "📌 پراکسی " + v[n - 1].host + ":" + std::to_string(v[n - 1].port) + " انتخاب شد؛ از اتصال بعدی استفاده می‌شود (اگر خراب باشد خودکار می‌رود سراغ بعدی)."; } }
  else if (cmd == "/auto") { g_pin = ""; pinSave(); out.text = "↺ انتخاب خودکار (بهترین پینگ) فعال شد."; }
  else if (cmd == "/pool") { g_poolNow = true; out.text = "🔄 شروع شد."; }
  else if (cmd == "/ping") { g_pingNow = true; out.text = "⚡ تست پینگ شروع شد؛ چند ثانیه بعد /proxies را بزن."; }
  else if (cmd == "/settings") out.text = botSettings();
  else if (cmd == "/set") { size_t s2 = arg.find(' '); out.text = s2 == Str::npos ? Str("شکل درست: /set کلید مقدار — /settings را ببین.") : botSet(arg.substr(0, s2), arg.substr(s2 + 1)); }
  else if (cmd == "/notify") { int v = arg == "all" ? 2 : arg == "important" ? 1 : arg == "off" ? 0 : -1; if (v < 0) out.text = "all یا important یا off"; else { c.botNotify = v; saveCfg(c); g_notifyLevel = v; out.text = "🔔 اعلان‌ها: " + arg; } }
  else if (cmd == "/sources") { std::vector<Str> s = splitLines(c.srcs); out.text = "📡 منابع (" + std::to_string(s.size()) + ")\n━━━━━━━━━━━━━━\n"; int i = 0; for (Str &l : s) out.text += std::to_string(++i) + ") " + clip(field(l, 3), 40) + "\n"; out.text += "\n🎯 مقصد: " + (c.dst.empty() ? Str("تنظیم نشده") : c.dstTitle) + "\n\n/delsrc N حذف · /chats برای افزودن"; }
  else if (cmd == "/chats") { std::vector<Str> d = dialogLines(); if (d.empty()) out.text = "فهرست چت‌ها خالی است؛ /refreshchats را بزن و چند ثانیه بعد دوباره امتحان کن."; else { int pg = atoi(arg.c_str()); if (pg < 1) pg = 1; int per = 15, pages = ((int)d.size() + per - 1) / per; if (pg > pages) pg = pages; out.text = "💬 چت‌ها — صفحه " + std::to_string(pg) + " از " + std::to_string(pages) + "\n━━━━━━━━━━━━━━\n"; for (int i = (pg - 1) * per; i < (int)d.size() && i < pg * per; i++) out.text += std::to_string(i + 1) + ") " + clip(field(d[i], 3), 34) + " · " + field(d[i], 4) + "\n"; out.text += "\n/addsrc N منبع اضافه · /setdst N مقصد · /chats " + std::to_string(pg + 1) + " صفحه‌ی بعد"; } }
  else if (cmd == "/refreshchats") { g_dlgNow = true; out.text = "⟳ دریافت فهرست چت‌ها شروع شد؛ چند ثانیه بعد /chats را بزن."; }
  else if (cmd == "/addsrc" || cmd == "/setdst") {
    std::vector<Str> d = dialogLines(); int n = atoi(arg.c_str());
    if (n < 1 || n > (int)d.size()) out.text = "شماره نامعتبر؛ /chats را ببین.";
    else { Str l = d[n - 1]; Str peer = field(l, 0) + "|" + field(l, 1) + "|" + field(l, 2) + "|" + field(l, 3);
      if (cmd == "/addsrc") { if (c.srcs.find(field(l, 1) + "|") != Str::npos) out.text = "این منبع از قبل هست."; else { if (!c.srcs.empty() && c.srcs.back() != '\n') c.srcs += "\n"; c.srcs += peer; saveCfg(c); g_cfgDirty = true; out.text = "✅ منبع اضافه شد: " + field(l, 3); } }
      else { c.dst = peer; c.dstTitle = field(l, 3); c.dstTag = field(l, 5); saveCfg(c); g_cfgDirty = true; out.text = "🎯 مقصد شد: " + field(l, 3) + "\nاگر کانال جدید است، «ساخت ایندکس» را از صفحه‌ی ESP32 بزن."; } }
  }
  else if (cmd == "/delsrc") { std::vector<Str> s = splitLines(c.srcs); int n = atoi(arg.c_str()); if (n < 1 || n > (int)s.size()) out.text = "شماره نامعتبر؛ /sources را ببین."; else { Str nm = field(s[n - 1], 3); s.erase(s.begin() + n - 1); Str j; for (Str &l : s) j += l + "\n"; c.srcs = j; saveCfg(c); g_cfgDirty = true; out.text = "🗑 حذف شد: " + nm; } }
  else if (cmd == "/log") { int n = atoi(arg.c_str()); if (n < 1) n = 15; if (n > 40) n = 40; out.text = "📜 لاگ\n━━━━━━━━━━━━━━\n" + lastLines(n); }
  else if (cmd == "/restart") { out.text = "🔁 ESP32 همین الان ری‌استارت می‌شود؛ حدود ۳۰ ثانیه بعد پیام «روشن شد» می‌آید."; out.restart = true; }
  else if (cmd == "/unpair") { g_ownerUid = g_ownerHash = 0; ownerSave(); out.text = "🔓 مالک جدا شد. برای اتصال دوباره، کد جدید را از صفحه‌ی ESP32 بگیر."; out.kb = false; Config c2; loadCfg(c2); char b[12]; snprintf(b, sizeof b, "%06u", (unsigned)(esp_random() % 1000000)); c2.botPair = b; saveCfg(c2); }
  else out.text = "دستور ناشناخته. /help را بزن.";
  if (out.text.size() > 3800) out.text = out.text.substr(0, 3800) + "…";
  return true;
}

// ───────────── کلید ربات روی فلش ─────────────
static bool botKeyLoad(BotClient &b, int &dc) {
  File f = LittleFS.open("/botkey.bin", "r"); if (!f) return false; uint8_t buf[1 + 256 + 8 + 8]; if (f.read(buf, sizeof buf) != (int)sizeof buf) { f.close(); return false; } f.close();
  dc = buf[0]; memcpy(b.key, buf + 1, 256); memcpy(&b.salt, buf + 257, 8); memcpy(&b.toff, buf + 265, 8); b.haveKey = true; return true;
}
static void botKeySave(const BotClient &b, int dc) { File f = LittleFS.open("/botkey.bin", "w"); if (!f) return; uint8_t d = (uint8_t)dc; f.write(&d, 1); f.write(b.key, 256); f.write((const uint8_t *)&b.salt, 8); f.write((const uint8_t *)&b.toff, 8); f.close(); }

static void botTask(void *) {
  BotClient *bc = new BotClient(); WiFiConn *wc = new WiFiConn(); MtpConn *mtc = new MtpConn(); bc->logf = [](const char *m) { logLine(m); };
  uint32_t backoff = 5000; static int lastDaily = -1; bool bootNoted = false; int botDc = 2; { int d = 0; BotClient tmp; if (botKeyLoad(tmp, d)) botDc = d; }
  for (;;) {
    if (WiFi.status() != WL_CONNECTED) { vTaskDelay(pdMS_TO_TICKS(2000)); continue; }
    Config c; loadCfg(c); g_notifyLevel = c.botNotify;
    if (!c.botOn) { g_botSt = 0; g_botMsg = "off"; vTaskDelay(pdMS_TO_TICKS(3000)); continue; }
    if (c.botToken.empty() || c.apiHash.empty() || c.apiId <= 0) { g_botSt = 0; g_botMsg = "token / api_hash not set"; vTaskDelay(pdMS_TO_TICKS(6000)); continue; }
    if (c.botPair.empty()) { char b[12]; snprintf(b, sizeof b, "%06u", (unsigned)(esp_random() % 1000000)); c.botPair = b; saveCfg(c); }
    std::vector<ProxyEnt> prox = allProxies(c); orderProxies(prox);
    if (prox.empty() && c.pAuto) { g_botSt = 1; g_botMsg = "waiting for proxy pool"; vTaskDelay(pdMS_TO_TICKS(8000)); continue; }
    g_botSt = 1; g_botMsg = "connecting"; int d0 = botDc; BotClient tmpk; bool haveSaved = botKeyLoad(tmpk, d0); bc->haveKey = false;
    if (haveSaved && d0 == botDc) { memcpy(bc->key, tmpk.key, 256); bc->salt = tmpk.salt; bc->toff = tmpk.toff; bc->haveKey = true; }
    uint8_t ip[4]; dcIp(botDc, ip); Conn *t = openVia(*wc, *mtc, prox, botDc, ip, 443, false);
    if (!t) { g_botMsg = "no route to Telegram"; vTaskDelay(pdMS_TO_TICKS(backoff)); backoff = backoff * 2 > 60000 ? 60000 : backoff * 2; continue; }
    Str botKey = g_lastOpenKey; bc->fresh = false; setStatus(g_running ? g_status : Str("idle"));
    if (!bc->open(t, c.apiId)) { g_botMsg = Str("handshake: ") + bc->err; logLine(("bot " + g_botMsg).c_str()); wc->close(); vTaskDelay(pdMS_TO_TICKS(backoff)); backoff = backoff * 2 > 60000 ? 60000 : backoff * 2; continue; }
    if (bc->fresh) { botKeySave(*bc, botDc); logLine("bot: new auth key created"); }
    BStr e; if (!bc->login(c.botToken, c.apiHash, c.apiId, e)) {
      size_t m = e.find("MIGRATE_"); g_botMsg = "login: " + e; logLine(("bot " + g_botMsg).c_str());
      if (m != Str::npos) { botDc = atoi(e.c_str() + m + 8); LittleFS.remove("/botkey.bin"); }
      else if (e.find("AUTH_KEY") != Str::npos) LittleFS.remove("/botkey.bin");
      uint32_t waitMs = e.find("TOKEN") != Str::npos ? 120000 : backoff;
      size_t fw = e.find("FLOOD_WAIT_");
      if (fw != Str::npos) { long s = atol(e.c_str() + fw + 11); if (s < 1) s = 1; if (s > 3600) s = 3600; waitMs = (uint32_t)(s + 3) * 1000UL; g_botMsg = "flood wait " + std::to_string(s) + "s — pausing login"; }   // تلگرام محدودیت زمانی داده؛ تا تمام‌شدنش دوباره تلاش نکن
      bc->close(); wc->close(); vTaskDelay(pdMS_TO_TICKS(waitMs)); continue;
    }
    g_botSt = 2; g_botMsg = "online"; backoff = 5000; logLine("bot: online");
    if (!bootNoted) { bootNoted = true; Str r = g_bootReason.empty() ? Str("روشن‌شدن عادی") : g_bootReason; notify(1, "🟢 ESP32 روشن شد\nعلت: " + r + "\nIP: " + WiFi.localIP().toString().c_str() + "\nبرای راهنما: /help"); }
    uint32_t lastPing = millis(); bool restartNow = false; Str tokenNow = c.botToken;
    while (!restartNow) {
      int r = bc->mt.pump(500); if (r < 0) { logLine("bot: connection lost"); markBad(botKey); break; }
      std::vector<BotMsg> in; in.swap(bc->inbox);
      for (auto &m : in) {
        int64_t h = bc->hashes.count(m.uid) ? bc->hashes[m.uid] : (m.uid == g_ownerUid ? g_ownerHash : 0);
        BotOut out; botHandle(m.uid, h, m.text, out);
        bc->err[0] = 0; if (!bc->sendText(m.uid, h, out.text, out.kb ? &BOT_KB : nullptr)) { logLine((Str("bot send failed: ") + bc->err).c_str()); if (!bc->err[0]) { markBad(botKey); restartNow = false; goto botReconnect; } }
        if (out.restart) { restartNow = true; g_bootReason = "دستور /restart"; }
      }
      if (restartNow) { vTaskDelay(pdMS_TO_TICKS(800)); doRestart("دستور /restart از ربات"); }
      if (g_ownerUid) {
        std::vector<Str> notes; lockM(); notes.swap(g_notes); unlockM();
        for (Str &n : notes) { bc->err[0] = 0; if (!bc->sendText(g_ownerUid, g_ownerHash, n, nullptr)) { logLine("bot: notification failed"); if (!bc->err[0]) { markBad(botKey); goto botReconnect; } break; } }
      }
      if (millis() - lastPing > 40000) { lastPing = millis(); if (!bc->mt.sendPing()) { markBad(botKey); break; } }
      time_t now = time(nullptr);
      if (now > 1700000000 && g_ownerUid) { long loc = (long)now + (long)c.tzMin * 60; int day = (int)(loc / 86400), hr = (int)((loc % 86400) / 3600), mn = (int)((loc % 3600) / 60); if (hr == 23 && mn >= 55 && day != lastDaily) { lastDaily = day; notify(1, "🗓 گزارش " + jal_str((long long)now, c.tzMin, false) + "\n" + hist_stats(histLoad(), (long long)now, 24)); } }
      static uint32_t cfgChk = 0; if (millis() - cfgChk > 15000) { cfgChk = millis(); Config c2; loadCfg(c2); g_notifyLevel = c2.botNotify; if (c2.botToken != tokenNow || !c2.botOn) break; }
    }
    botReconnect:
    bc->close(); wc->close(); g_botSt = 1; vTaskDelay(pdMS_TO_TICKS(3000));
  }
}

// ───────────── نگهبان: اگر قفل کرد خودش ری‌استارت کند ─────────────
static void watchdog(const Config &c) {
  static uint32_t wifiDown = 0, lowHeap = 0; uint32_t now = millis();
  if (g_conn == 1 || g_conn == 2) g_lastOkMs = now;
  if (WiFi.status() == WL_CONNECTED) wifiDown = 0; else if (!wifiDown) wifiDown = now | 1;
  if (ESP.getFreeHeap() < 30000) { if (!lowHeap) lowHeap = now | 1; } else lowHeap = 0;
  if (g_running) return;
  if (c.enabled && g_conn == 0 && now - g_lastOkMs > 2UL * 3600UL * 1000UL && now > 2UL * 3600UL * 1000UL) doRestart("ری‌استارت خودکار: ۲ ساعت اتصال موفق به تلگرام نبود");
  if (wifiDown && now - wifiDown > 20UL * 60UL * 1000UL) doRestart("ری‌استارت خودکار: ۲۰ دقیقه وای‌فای قطع بود");
  if (lowHeap && now - lowHeap > 3UL * 60UL * 1000UL) doRestart("ری‌استارت خودکار: حافظه‌ی آزاد خیلی کم شد");
}

static void hunterTask(void *) {
  Config c; uint32_t lastLoad = 0; bool have = false;
  for (;;) {
    if (!have || millis() - lastLoad > 4000 || g_cfgDirty) { c = Config(); loadCfg(c); lastLoad = millis(); have = true; g_cfgDirty = false; }
    bool due = c.enabled && (int32_t)(millis() - g_nextRunMs) >= 0;
    if (WiFi.status() == WL_CONNECTED) {
      if (g_runNow || due || g_reindex) {
        bool ri = g_reindex, man = g_runNow; g_runNow = g_reindex = false; g_stop = false;
        g_linkFails = 0; logLine(man ? "round started (manual)" : "round started"); runOnce(ri);
        int m = c.minutes < 1 ? 30 : c.minutes; g_nextRunMs = millis() + (uint32_t)m * 60000UL;
        if (g_linkFails >= 2 && g_lastAdded == 0) { g_nextRunMs = millis() + 90000UL; logLine("network trouble → retry in 90 s"); }
      }
      if (g_idxNow) { bool fl = g_idxFull; g_idxNow = g_idxFull = false; g_stop = false; runIndex(fl); }
      if (g_poolNow) { g_poolNow = false; g_stop = false; Config cc; loadCfg(cc); refreshPool(cc, true); }
      if (g_pingNow) { g_pingNow = false; g_stop = false; runPing(true); }
      if (g_dlgNow) { g_dlgNow = false; g_stop = false; runDialogs(); }
    }
    watchdog(c);
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
}

// ───────────── صفحه‌ی وب ─────────────
static const char PAGE[] PROGMEM = R"HTML(<!doctype html><html lang="fa" dir="rtl"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>TG Hunter</title><style>
:root{--bg:#0b0e1a;--cd:#131830;--cd2:#1a2040;--tx:#e9ecff;--mu:#7d86ad;--bd:#242b52;--a:#35c8ff;--ok:#2ee27a;--er:#ff5a6a;--in:#0e1226}
[data-theme=light]{--bg:#eef0f8;--cd:#fff;--cd2:#f3f5fc;--tx:#161b3a;--mu:#6a7396;--bd:#dde1f1;--a:#1b8fe8;--ok:#13a850;--er:#e23a4b;--in:#f6f7fc}
*{box-sizing:border-box;-webkit-tap-highlight-color:transparent}
body{margin:0;background:var(--bg);color:var(--tx);font:14px/1.7 Vazirmatn,system-ui,-apple-system,"Segoe UI",Tahoma,sans-serif}
main{max-width:1100px;margin:auto;padding:14px 14px 96px}
header{display:flex;align-items:center;gap:10px;margin-bottom:12px}header b{font-size:17px;letter-spacing:.3px}
.g{display:grid;grid-template-columns:repeat(auto-fit,minmax(310px,1fr));gap:12px;align-items:start}
.t{background:var(--cd);border:1px solid var(--bd);border-radius:16px;padding:14px}
.hd{display:flex;align-items:center;justify-content:space-between;margin-bottom:6px}.hd b{font-size:15px}.t h3{margin:0 0 10px;font-size:13px;font-weight:600;color:var(--mu)}
.top{display:flex;align-items:center;gap:12px;flex-wrap:wrap}
.dot{width:12px;height:12px;border-radius:50%;background:var(--ok);box-shadow:0 0 0 4px rgba(46,226,122,.18);display:none}.dot.on{display:block;animation:pu 1.6s infinite}
@keyframes pu{50%{box-shadow:0 0 0 8px rgba(46,226,122,0)}}
.sw{display:flex;align-items:center;gap:10px;cursor:pointer;font-weight:600}.sw input{display:none}
.sw i{width:50px;height:28px;border-radius:14px;background:var(--cd2);border:1px solid var(--bd);position:relative;transition:.2s;flex:none}
.sw i:after{content:"";position:absolute;top:3px;right:3px;width:20px;height:20px;border-radius:50%;background:var(--mu);transition:.2s}
.sw input:checked+i{background:var(--a);border-color:var(--a)}.sw input:checked+i:after{right:25px;background:#fff}
.sp{margin-inline-start:auto;display:flex;align-items:center;gap:10px}
.clk{color:var(--mu);font-size:12.5px;direction:ltr}
.sts{display:grid;grid-template-columns:repeat(auto-fit,minmax(130px,1fr));gap:8px;margin-top:12px}
.sy{grid-template-columns:repeat(auto-fill,minmax(230px,1fr))!important;margin-top:0!important}.sy .s span{white-space:normal}.s i.b{display:block;height:5px;border-radius:3px;background:var(--bd);margin-top:6px;overflow:hidden}.s i.b u{display:block;height:100%;background:var(--a)}#sts>.s:first-child{grid-column:1/-1}.s:first-child span{white-space:normal}.s{background:var(--cd2);border-radius:12px;padding:8px 11px;min-width:0}.s small{display:block;color:var(--mu);font-size:11.5px}.s span{display:block;font-size:13.5px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap;direction:ltr;text-align:right}
button{background:var(--a);color:#fff;border:0;border-radius:11px;padding:9px 15px;font:inherit;font-weight:600;cursor:pointer}button:active{opacity:.8}
button.o{background:var(--cd2);color:var(--tx);border:1px solid var(--bd)}button.x{background:none;color:var(--mu);padding:9px 8px}
.row{display:flex;gap:8px;flex-wrap:wrap;margin-top:8px}
label.l{display:block;margin:10px 0 4px;color:var(--mu);font-size:12px}
input[type=text],input[type=number],input[type=password],textarea{width:100%;background:var(--in);color:var(--tx);border:1px solid var(--bd);border-radius:11px;padding:9px 11px;font:13px ui-monospace,Menlo,Consolas,monospace;outline:none}
input:focus,textarea:focus{border-color:var(--a)}textarea{min-height:76px}
.n3{display:grid;grid-template-columns:repeat(3,1fr);gap:8px}.n3 label.l{margin-top:0}
.seg{display:flex;border:1px solid var(--bd);border-radius:11px;overflow:hidden;background:var(--in)}.seg span{flex:1;text-align:center;padding:8px 6px;font-size:12.5px;cursor:pointer;color:var(--mu)}.seg span.on{background:var(--a);color:#fff;font-weight:600}
.ch{display:flex;align-items:center;gap:8px;margin:6px 0;font-size:13px;color:var(--tx);min-height:20px}.ch em{font-style:normal;color:var(--mu)}
.tg{display:flex;align-items:center;gap:9px;margin:9px 0;cursor:pointer}.tg input{width:18px;height:18px;accent-color:var(--a)}
details{margin-top:10px}summary{cursor:pointer;color:var(--mu);font-size:12.5px;padding:4px 0}
.lgw{grid-column:1/-1}
#lg{background:var(--in);border:1px solid var(--bd);border-radius:12px;padding:10px;height:230px;overflow:auto;font:12px/1.65 ui-monospace,Menlo,Consolas,monospace;direction:ltr;text-align:left;user-select:text;-webkit-user-select:text}
#lg div{white-space:pre-wrap;word-break:break-word}#lg .d{color:var(--mu)}#lg .e{color:var(--er)}#lg .k{color:var(--ok)}
table{border-collapse:collapse;width:100%;font-size:12.5px;direction:ltr}td{padding:4px 5px;border-bottom:1px solid var(--bd)}
.sav{position:fixed;left:0;right:0;bottom:0;padding:12px 14px;background:linear-gradient(transparent,var(--bg) 50%);z-index:5}.sav button{display:block;margin:auto;width:100%;max-width:1072px;padding:12px;font-size:15px}
#md{display:none;position:fixed;inset:0;background:#0009;z-index:9}#md>div{background:var(--cd);border:1px solid var(--bd);max-width:480px;margin:6vh auto;border-radius:18px;padding:14px;max-height:86vh;display:flex;flex-direction:column}
#ml{overflow:auto;flex:1;margin:10px 0}.it{display:flex;align-items:center;gap:10px;padding:9px 6px;border-radius:10px;cursor:pointer}.it:hover{background:var(--cd2)}.it input{display:none}
.it i{width:20px;height:20px;border-radius:50%;border:2px solid var(--bd);flex:none;position:relative}.it input:checked+i{background:var(--a);border-color:var(--a)}.it input:checked+i:after{content:"";position:absolute;left:5px;top:1px;width:5px;height:10px;border:solid #fff;border-width:0 2px 2px 0;transform:rotate(45deg)}
.it span{flex:1;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}.it small{color:var(--mu);font-size:11px}
.g{grid-template-columns:repeat(3,1fr)!important}@media(max-width:620px){.g{grid-template-columns:repeat(2,1fr)!important}}.lgw{grid-column:1/-1}
.t{min-height:64px}.th{width:100%;display:flex;flex-direction:column;align-items:flex-start;gap:3px;background:none;color:var(--tx);padding:0;text-align:right;font-weight:600;font-size:14px}.th small{color:var(--mu);font-weight:400;font-size:12px;max-width:100%;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.c{display:none}.t.open .c{display:block;position:fixed;z-index:20;left:50%;top:5vh;transform:translateX(-50%);width:min(520px,94vw);max-height:88vh;overflow:auto;background:var(--cd);border:1px solid var(--bd);border-radius:18px;padding:14px}
#bk{display:none;position:fixed;inset:0;background:#0008;z-index:19}.sts{grid-template-columns:repeat(4,1fr)!important}@media(max-width:620px){.sts{grid-template-columns:repeat(2,1fr)!important}}
#md{z-index:30!important}
</style></head><body><main><div id="bk" onclick="cl()"></div>
<header><b>TG Hunter</b><button type="button" class="o" style="margin-inline-start:auto" onclick="theme()">◐</button></header>
<div class="t" style="margin-bottom:12px"><div class="top"><label class="sw"><input type="checkbox" id="pw"><i></i><span id="pwt">…</span></label><button id="bt" type="button" style="display:none">شروع همین الان</button><div class="sp"><span class="clk" id="ck"></span><span class="dot" id="dt" title="در حال اجرا"></span></div></div><div class="sts" id="sts"></div></div>
<form method="post" action="/save" onsubmit="return pre()"><div class="g">
<div class="t" id="t1"><button type="button" class="th" onclick="op('t1')"><b>منبع و مقصد</b><small id="st1"></small></button><div class="c"><div class="hd"><b>منبع و مقصد</b><button type="button" class="x" onclick="cl()">✕</button></div>
<label class="l">منبع‌ها</label><div class="ch" id="sc"></div><div class="row"><button type="button" class="o" onclick="pick('src')">انتخاب</button><button type="button" class="x" onclick="S.src=[];show()">پاک</button></div>
<label class="l">مقصد</label><div class="ch" id="dc"></div><div class="row"><button type="button" class="o" onclick="pick('dst')">انتخاب</button><button type="button" class="x" onclick="S.dst=null;show()">پاک</button><button type="button" class="x" onclick="refd()">⟳ فهرست چت‌ها</button><span class="clk" id="rf"></span></div></div></div>
<div class="t" id="t2"><button type="button" class="th" onclick="op('t2')"><b>زمان‌بندی</b><small id="st2"></small></button><div class="c"><div class="hd"><b>زمان‌بندی</b><button type="button" class="x" onclick="cl()">✕</button></div><div class="n3"><div><label class="l">دقیقه</label><input type="number" name="minutes" min="1"></div><div><label class="l">افزودن/دور</label><input type="number" name="cap" min="1"></div><div><label class="l">بررسی/منبع</label><input type="number" name="per" min="1"></div></div>
<label class="l">نوع</label><div class="seg" data-n="kinds"><span data-v="audio">موزیک</span><span data-v="all">همه</span></div>
<details><summary>بیشتر</summary><div class="n3"><div><label class="l">شروع</label><input type="number" name="start" min="1"></div><div><label class="l">بعدی (۰=خودکار)</label><input type="number" name="next" min="0"></div><div><label class="l">فاصله (ثانیه)</label><input type="number" step="0.1" min="0" name="gap"></div></div></details></div></div>
<div class="t" id="t3"><button type="button" class="th" onclick="op('t3')"><b>کپشن</b><small id="st3"></small></button><div class="c"><div class="hd"><b>کپشن</b><button type="button" class="x" onclick="cl()">✕</button></div><div class="seg" data-n="capmode"><span data-v="clear">ندارد</span><span data-v="edit">ویرایش</span><span data-v="keep">اصلی</span><span data-v="template">قالب</span></div>
<details><summary>قالب و ویرایش</summary><label class="l">قالب ({n} {performer} {title} {duration} {size} {tag})</label><textarea name="tpl" dir="ltr" style="min-height:150px;text-align:left"></textarea>
<label class="l">جایگزینی (قدیم => جدید)</label><textarea name="rules" dir="ltr" style="text-align:left"></textarea>
<div class="n3" style="grid-template-columns:1fr 1fr"><div><label class="l">اول</label><input type="text" name="prefix"></div><div><label class="l">آخر</label><input type="text" name="suffix"></div></div>
<label class="tg"><input type="checkbox" name="nolinks"><span>حذف لینک</span></label><label class="tg"><input type="checkbox" name="nomen"><span>حذف @آیدی</span></label><label class="tg"><input type="checkbox" name="nohash"><span>حذف هشتگ</span></label></details></div></div>
<div class="t" id="t4"><button type="button" class="th" onclick="op('t4')"><b>پراکسی</b><small id="st4"></small></button><div class="c"><div class="hd"><b>پراکسی</b><button type="button" class="x" onclick="cl()">✕</button></div><label class="tg"><input type="checkbox" name="pauto" id="pauto"><span>خودکار (از GitHub)</span></label>
<div class="row"><button type="button" class="o" onclick="act('pool');setTimeout(pt,3000)">به‌روزرسانی</button><button type="button" class="o" onclick="act('ping');setTimeout(pt,2000)">پینگ</button><button type="button" id="pa" class="x" style="display:none" onclick="usepx('')">برگشت به خودکار</button></div>
<table id="pt"></table>
<details><summary>دستی و منبع‌ها</summary><label class="l">تعداد سالم (۱۰–۲۰)</label><input type="number" name="ptarget" min="10" max="20"><label class="l">منبع‌ها (لینک خام GitHub)</label><textarea name="psrc" dir="ltr" style="text-align:left"></textarea><label class="l">پراکسی دستی (هر خط یکی)</label><textarea name="proxies" dir="ltr" style="text-align:left"></textarea></details></div></div>
<div class="t" id="t5"><button type="button" class="th" onclick="op('t5')"><b>ربات</b><small id="st5"></small></button><div class="c"><div class="hd"><b>ربات</b><button type="button" class="x" onclick="cl()">✕</button></div><label class="tg"><input type="checkbox" name="boton"><span>ربات فعال</span></label><label class="l">توکن</label><input type="password" name="bot_token" dir="ltr"><label class="l">api_hash</label><input type="password" name="api_hash" dir="ltr">
<div class="ch" style="margin-top:10px"><em>اتصال:</em> <code id="pc"></code></div>
<label class="l">اعلان</label><div class="seg" data-n="botnotify"><span data-v="2">همه</span><span data-v="1">مهم</span><span data-v="0">خاموش</span></div>
<div class="row"><button type="button" class="o" onclick="act('bottest')">پیام آزمایشی</button><button type="button" class="x" onclick="if(confirm('جدا شود؟'))act('botunpair')">جدا کردن</button></div></div></div>
<div class="t" id="t6"><button type="button" class="th" onclick="op('t6')"><b>شبکه و حساب</b><small id="st6"></small></button><div class="c"><div class="hd"><b>شبکه و حساب</b><button type="button" class="x" onclick="cl()">✕</button></div><div class="n3" style="grid-template-columns:1fr 1fr"><div><label class="l">وای‌فای</label><input type="text" name="wifi_ssid"></div><div><label class="l">رمز</label><input type="text" name="wifi_pass"></div></div>
<div class="n3" style="grid-template-columns:1fr 1fr"><div><label class="l">api_id</label><input type="number" name="api_id"></div><div><label class="l">UTC (دقیقه)</label><input type="number" name="tz"></div></div>
<details><summary>نشست و ایندکس</summary><label class="l">نشست</label><textarea name="session"></textarea>
<div class="row"><button type="button" class="o" onclick="act('index')">ایندکس مقصد</button><button type="button" class="x" onclick="if(confirm('از صفر؟'))act('reindex')">بازسازی</button></div></details></div></div>
<div class="t lgw"><h3>سیستم</h3><div class="sts sy" id="sys"></div></div>
<div class="t lgw"><h3 style="display:flex;align-items:center">لاگ<span style="margin-inline-start:auto"><button type="button" class="o" onclick="cp()" id="cb">کپی</button></span></h3><div id="lg"></div></div>
</div>
<input type="hidden" name="srcs"><input type="hidden" name="dst"><input type="hidden" name="dst_tag"><input type="hidden" name="dst_title">
<div class="sav"><button>ذخیره</button></div></form>
<div id="md"><div><b id="mt"></b><input type="text" id="mq" placeholder="جستجو" oninput="ml()" style="margin-top:8px"><div id="ml"></div><div class="row"><button type="button" onclick="mok()">تأیید</button><button type="button" class="o" onclick="md.style.display='none'">بستن</button></div></div></div>
<script>var C=%CFG%;var D=[],S={src:[],dst:null},F=document.forms[0],mode='src',sel={};
function $(i){return document.getElementById(i)}
function seg(){document.querySelectorAll('.seg').forEach(function(g){var n=g.dataset.n,v=C[n];if(!F[n]){var h=document.createElement('input');h.type='hidden';h.name=n;F.appendChild(h)}F[n].value=v;g.querySelectorAll('span').forEach(function(s){s.className=s.dataset.v==v?'on':'';s.onclick=function(){F[n].value=s.dataset.v;C[n]=s.dataset.v;seg()}})})}
function init(){C.botnotify=String(C.bot_notify);$('pc').textContent='/start '+C.bot_pair;['minutes','cap','per','start','next','gap','rules','prefix','suffix','tpl','tz','proxies','wifi_ssid','wifi_pass','session','api_id','ptarget','psrc','bot_token','api_hash'].forEach(function(k){if(F[k])F[k].value=C[k]});
['pauto','nolinks','nomen','nohash'].forEach(function(k){F[k].checked=!!C[k]});F.boton.checked=!!C.bot_on;
S.src=C.srcs.split('\n').filter(Boolean).map(function(l){var p=l.split('|');return{l:p.slice(0,3).join('|'),n:p.slice(3).join('|')}});
if(C.dst){var p=C.dst.split('|');S.dst={l:p.slice(0,3).join('|'),n:p.slice(3).join('|'),t:C.dst_tag}}
seg();show();ld();sm();F.addEventListener('input',sm)}
function esc(s){return String(s).replace(/&/g,'&amp;').replace(/</g,'&lt;')}
function op(i){cl();$(i).classList.add('open');$('bk').style.display='block'}function cl(){document.querySelectorAll('.t.open').forEach(function(e){e.classList.remove('open')});$('bk').style.display='none';sm()}
function sm(){var v=function(n){return F[n]?F[n].value:''},L={clear:'بدون کپشن',edit:'ویرایش',keep:'اصلی',template:'قالب'};$('st1').textContent=S.src.length+' منبع → '+(S.dst?S.dst.n:'—');$('st2').textContent='هر '+v('minutes')+' دقیقه · '+v('cap')+' · '+v('per');$('st3').textContent=L[C.capmode]||'';$('st4').textContent=(F.pauto.checked?'خودکار':'دستی')+(PX?' · '+PX+' سالم':'');$('st5').textContent=F.boton.checked?(BS||'فعال'):'خاموش';$('st6').textContent=v('wifi_ssid')}
var PX=0,BS='';
function show(){$('sc').innerHTML=S.src.length?esc(S.src.slice(0,3).map(function(x){return x.n}).join('، '))+(S.src.length>3?' <em>+'+(S.src.length-3)+'</em>':''):'<em>—</em>';$('dc').innerHTML=S.dst?esc(S.dst.n):'<em>—</em>'}
function ld(cb){fetch('/dialogs').then(function(x){return x.text()}).then(function(t){var n0=D.length;D=t.split('\n').filter(Boolean).map(function(l){var p=l.split('|');return{l:p.slice(0,3).join('|'),n:p[3],k:p[4],t:p[5]||''}});if($('md').style.display=='block')ml();if(cb)cb(D.length,n0)})}
function refd(){fetch('/refdlg',{method:'POST'});$('rf').textContent='در حال دریافت…';var n=0,iv=setInterval(function(){ld();if(++n>30){clearInterval(iv);$('rf').textContent=''}},4000);window._iv=iv;window._t=Date.now()}
function pick(m){mode=m;sel={};(m=='src'?S.src:(S.dst?[S.dst]:[])).forEach(function(x){sel[x.l]=x.n});$('mt').textContent=m=='src'?'منبع‌ها':'مقصد';$('mq').value='';ml();$('md').style.display='block';if(!D.length)ld()}
function ml(){var q=$('mq').value.toLowerCase(),h='';D.forEach(function(d,i){if(d.n.toLowerCase().indexOf(q)<0)return;h+='<label class="it"><input type="'+(mode=='src'?'checkbox':'radio')+'" name="pk" '+(sel[d.l]!==undefined?'checked':'')+' onclick="tp('+i+',this)"><i></i><span>'+esc(d.n)+'</span><small>'+esc(d.k)+'</small></label>'});$('ml').innerHTML=h||'<div class="ch"><em>خالی — «⟳ فهرست چت‌ها»</em></div>'}
function tp(i,el){var d=D[i];if(mode=='dst')sel={};if(el.checked||mode=='dst')sel[d.l]=d.n;else delete sel[d.l]}
function mok(){var out=[];Object.keys(sel).forEach(function(l){out.push({l:l,n:sel[l],t:(D.filter(function(d){return d.l==l})[0]||{}).t||''})});if(mode=='src')S.src=out;else S.dst=out[0]||null;$('md').style.display='none';show()}
function pre(){F.srcs.value=S.src.map(function(x){return x.l+'|'+x.n.replace(/\|/g,'/')}).join('\n');F.dst.value=S.dst?S.dst.l+'|'+S.dst.n.replace(/\|/g,'/'):'';F.dst_title.value=S.dst?S.dst.n:'';F.dst_tag.value=S.dst?(S.dst.t||''):'';return true}
function act(a){fetch('/'+a,{method:'POST'}).then(function(){setTimeout(r,400)})}
function cp(){var t=$('lg').innerText,ta=document.createElement('textarea');ta.value=t;document.body.appendChild(ta);ta.select();try{document.execCommand('copy');$('cb').textContent='✓'}catch(e){}document.body.removeChild(ta);setTimeout(function(){$('cb').textContent='کپی'},1500)}
function fmt(l){var m=l.match(/^(\S+)\s(.*)$/);var c=/fail|lost|error(?!s 0)|unreach|bad|no reply|invalid|forbidden|trouble|✘/i.test(l)?'e':/added|ready|online|saved|ON\b|✓|done|working/i.test(l)?'k':'';return '<div>'+(m?'<span class="d">'+esc(m[1])+'</span> ':'')+'<span class="'+c+'">'+esc(m?m[2]:l)+'</span></div>'}
function r(){fetch('/status').then(function(x){return x.text()}).then(function(t){var p=t.split('\n---\n'),m=p[0].split('\n'),run=m.shift()=='R1',pw=m.shift()=='P1',cn=m.shift()=='C1';$('ck').textContent=m.shift();$('pw').checked=pw;$('pwt').textContent=pw?'روشن':'خاموش';$('dt').className='dot'+(run?' on':'');var bt=$('bt');bt.style.display=pw&&(cn||run)?'inline-block':'none';bt.textContent=run?'توقف این دور':'شروع همین الان';bt.className=run?'o':'';bt.onclick=function(){act(run?'stop':'run')};BS=m[m.length-1].split('|')[1];if(/chat list|chats/i.test(p[1]||'')&&window._t&&Date.now()-window._t>6000){}
$('sts').innerHTML=m.map(function(l){var k=l.indexOf('|');return '<div class="s"><small>'+esc(l.slice(0,k))+'</small><span>'+esc(l.slice(k+1))+'</span></div>'}).join('');
var l=$('lg'),b=l.scrollTop+l.clientHeight>=l.scrollHeight-8,sl=window.getSelection&&String(window.getSelection()).length>0;if(!sl){l.innerHTML=(p[1]||'').split('\n').filter(Boolean).map(fmt).join('');if(b)l.scrollTop=l.scrollHeight}})}
$('pw').onchange=function(){fetch('/power',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:'on='+(this.checked?1:0)}).then(function(){setTimeout(r,300)})};
function theme(){var d=document.documentElement,n=d.getAttribute('data-theme')=='light'?'dark':'light';d.setAttribute('data-theme',n);try{localStorage.th=n}catch(e){}}
(function(){try{var t=localStorage.th||(matchMedia('(prefers-color-scheme: light)').matches?'light':'dark');document.documentElement.setAttribute('data-theme',t)}catch(e){}})();
function pt(){fetch('/pings').then(function(x){return x.text()}).then(function(t){var h='',pin=0;t.split('\n').forEach(function(l){if(!l)return;var p=l.split('\t');if(p[4]=='1')pin=1;var c=p[2]=='x'?'var(--er)':p[2]=='?'?'var(--mu)':'var(--ok)';h+='<tr><td>'+esc(p[1])+(p[5]=='1'?' ●':'')+'</td><td style="color:'+c+'">'+(p[2]=='x'?'✘':p[2]=='?'?'—':p[2])+'</td><td><button type="button" class="o" style="padding:2px 9px;font-size:12px" onclick="usepx(this.dataset.k)" data-k="'+p[3].replace(/"/g,'&quot;')+'">'+(p[4]=='1'?'📌':'استفاده')+'</button></td></tr>'});PX=(h.match(/var\(--ok\)/g)||[]).length;$('pt').innerHTML=h;sm();$('pa').style.display=pin?'inline-block':'none'})}
function usepx(k){fetch('/usepx',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:'k='+encodeURIComponent(k)}).then(function(){pt();r()})}
function pr(){fetch('/pair').then(function(x){return x.text()}).then(function(t){$('pc').textContent='/start '+t})}
function sy(){pr();fetch('/sys').then(function(x){return x.text()}).then(function(t){$('sys').innerHTML=t.split('\n').filter(Boolean).map(function(l){var p=l.split('|'),pc=+p[2];return '<div class="s"><small>'+esc(p[0])+'</small><span>'+esc(p[1])+'</span>'+(pc>=0?'<i class="b"><u style="width:'+pc+'%;'+(pc>90?'background:var(--er)':'')+'"></u></i>':'')+'</div>'}).join('')})}
init();r();pt();sy();setInterval(sy,5000);setInterval(r,3000);setInterval(pt,20000)</script></main></body></html>)HTML";

static bool auth() { if (!server.authenticate(WEB_USER, WEB_PASS)) { server.requestAuthentication(); return false; } return true; }
static Str htmlEsc(const Str &s) { Str o; for (char c : s) { if (c == '&') o += "&amp;"; else if (c == '<') o += "&lt;"; else if (c == '>') o += "&gt;"; else if (c == '"') o += "&quot;"; else o += c; } return o; }
static void rep(Str &s, const char *k, const Str &v) { size_t p = s.find(k); if (p != Str::npos) s.replace(p, strlen(k), v); }

static Str jq(const Str &v) {
  Str o = "\""; for (unsigned char ch : v) { if (ch == '"') o += "\\\""; else if (ch == '\\') o += "\\\\"; else if (ch == '\n') o += "\\n"; else if (ch == '\r') {} else if (ch == '\t') o += "\\t"; else if (ch == '<') o += "\\u003c"; else if (ch < 32) {} else o += (char)ch; }
  return o + "\"";
}
static void hRoot() {
  if (!auth()) return;
  Config c; loadCfg(c); Str p(PAGE);
  auto num = [](int v) { return Str(String(v).c_str()); };
  Str j = "{";
  auto S = [&](const char *k, const Str &v) { j += "\""; j += k; j += "\":" + jq(v) + ","; };
  auto N = [&](const char *k, int v) { j += "\""; j += k; j += "\":" + num(v) + ","; };
  S("kinds", c.kinds); S("capmode", c.capMode); S("tags", c.tags.empty() ? Str("missing") : c.tags); S("tpl", c.tpl.empty() ? Str(HK_DEFAULT_TPL) : c.tpl); S("gap", c.gap); S("rules", c.rules); S("prefix", c.prefix); S("suffix", c.suffix);
  S("srcs", c.srcs); S("dst", c.dst); S("dst_tag", c.dstTag); S("msgs", c.msgs); S("proxies", c.proxies); S("wifi_ssid", c.wifiSsid); S("wifi_pass", c.wifiPass); S("session", c.session); S("psrc", c.pSrc.empty() ? Str(DEF_PSRC) : c.pSrc); N("bot_on", c.botOn); N("pauto", c.pAuto); N("ptarget", c.pTarget); S("bot_token", c.botToken); S("api_hash", c.apiHash); S("bot_pair", c.botPair); N("bot_notify", c.botNotify); N("owner", g_ownerUid != 0);
  N("minutes", c.minutes); N("cap", c.cap); N("per", c.per); N("start", c.start); N("next", c.nextNum); N("tz", c.tzMin); N("api_id", c.apiId);
  N("enabled", c.enabled); N("rx", c.rx); N("nolinks", c.noLinks); N("nomen", c.noMen); N("nohash", c.noHash);
  j += "\"v\":2}"; rep(p, "%CFG%", j);
  server.send(200, "text/html; charset=utf-8", p.c_str());
}
static void hSave() {
  if (!auth()) return;
  Config c; loadCfg(c);
  auto A = [&](const char *k) { Str v(server.arg(k).c_str()); v.erase(std::remove(v.begin(), v.end(), '\r'), v.end()); return v; };
  auto I = [&](const char *k, int mn) { return std::max<int>(mn, atoi(A(k).c_str())); };
  c.minutes = I("minutes", 1); c.cap = I("cap", 1); c.per = I("per", 1); c.start = I("start", 1); c.nextNum = I("next", 0); if (server.hasArg("tz")) c.tzMin = atoi(A("tz").c_str());
  c.kinds = A("kinds") == "all" ? "all" : "audio"; c.capMode = A("capmode");  c.gap = A("gap"); c.rules = A("rules"); c.prefix = A("prefix"); c.suffix = A("suffix");
  c.noLinks = server.hasArg("nolinks"); c.noMen = server.hasArg("nomen"); c.noHash = server.hasArg("nohash");
  c.proxies = A("proxies"); c.tpl = A("tpl"); if (c.tpl == Str(HK_DEFAULT_TPL)) c.tpl = "";
  c.dstTag = A("dst_tag"); c.dstTitle = A("dst_title"); c.dst = A("dst"); c.srcs = A("srcs"); c.session = A("session"); c.apiId = atoi(A("api_id").c_str());
  c.pAuto = server.hasArg("pauto"); c.botOn = server.hasArg("boton"); c.pTarget = std::min(20, I("ptarget", 10)); c.pSrc = A("psrc"); c.botToken = A("bot_token"); c.apiHash = A("api_hash"); if (server.hasArg("botnotify")) c.botNotify = atoi(A("botnotify").c_str()); if (c.pSrc == Str(DEF_PSRC)) c.pSrc = "";
  c.wifiSsid = A("wifi_ssid"); c.wifiPass = A("wifi_pass"); 
  bool ok = saveCfg(c);
  if (ok) { applyTz(c.tzMin); g_cfgDirty = true; logLine("saved"); }
  server.sendHeader("Location", "/"); server.send(303, "text/plain", ok ? "saved" : "save failed");
}
static void hStatus() {
  if (!auth()) return;
  Config cs; loadCfg(cs); time_t now = time(nullptr); Str ck = now > 1700000000 ? jal_str((long long)now, cs.tzMin) : Str("--");
  Str o; lockM(); char b[900];
  long nx = (long)(((int32_t)(g_nextRunMs - millis())) / 1000);
  snprintf(b, sizeof b, "%s\n%s\n%s\n%s\nوضعیت|%s\nدور قبل|%s\nدور بعد|%s\nایندکس|%u\nحافظه|%u KB\nپراکسی|%s\nتلگرام|%s\nربات|%s", g_running ? "R1" : "R0", cs.enabled ? "P1" : "P0", (g_conn == 1 || g_conn == 2) ? "C1" : "C0", ck.c_str(), (g_status + (g_running ? " · " + std::to_string((millis() - g_statusMs) / 1000) + "s" : Str(""))).c_str(), g_lastRound.c_str(),
           g_running ? "—" : (nx > 0 ? (std::to_string(nx / 60) + " دقیقه").c_str() : "الان"), (unsigned)g_store.haveCount(), (unsigned)(ESP.getFreeHeap() / 1024), g_curDesc.c_str(), (g_conn == 1 || g_conn == 2) ? "وصل" : g_conn == 0 ? "قطع" : "—", g_botSt == 2 ? "آنلاین" : g_botSt == 1 ? "…" : "خاموش");
  o = b; o += "\n---\n"; for (Str &l : g_log) { o += l; o += "\n"; } unlockM();
  server.send(200, "text/plain; charset=utf-8", o.c_str());
}

// ---------- مصرف اینترنت: امروز / کل / از روشن‌شدن؛ هر ۱۰ دقیقه در فلش ذخیره می‌شود ----------
static uint64_t g_netBaseRx = 0, g_netBaseTx = 0, g_dayBaseRx = 0, g_dayBaseTx = 0, g_dayMarkRx = 0, g_dayMarkTx = 0; static int64_t g_curDay = 0; static bool g_netInit = false; static uint32_t g_netSaveMs = 0;
static void netTick() {
  time_t now = time(nullptr); if (now < 1700000000) return;
  int64_t day = ((int64_t)now + (int64_t)g_tzMin * 60) / 86400;
  if (!g_netInit) { g_netInit = true; g_netBaseRx = (uint64_t)g_store.getI("net_rx", 0); g_netBaseTx = (uint64_t)g_store.getI("net_tx", 0);
    if (g_store.getI("net_day", 0) == day) { g_dayBaseRx = (uint64_t)g_store.getI("net_drx", 0); g_dayBaseTx = (uint64_t)g_store.getI("net_dtx", 0); } g_curDay = day; g_dayMarkRx = g_rxB; g_dayMarkTx = g_txB; g_netSaveMs = millis(); return; }
  if (day != g_curDay) { g_curDay = day; g_dayBaseRx = g_dayBaseTx = 0; g_dayMarkRx = g_rxB; g_dayMarkTx = g_txB; }
  if (millis() - g_netSaveMs > 600000UL) { g_netSaveMs = millis();
    g_store.setI("net_rx", (int64_t)(g_netBaseRx + g_rxB)); g_store.setI("net_tx", (int64_t)(g_netBaseTx + g_txB)); g_store.setI("net_day", day);
    g_store.setI("net_drx", (int64_t)(g_dayBaseRx + (g_rxB - g_dayMarkRx))); g_store.setI("net_dtx", (int64_t)(g_dayBaseTx + (g_txB - g_dayMarkTx))); }
}
static Str fmtB(uint64_t b) { char s[24]; if (b >= (1ULL << 30)) snprintf(s, sizeof s, "%.2f GB", b / 1073741824.0); else if (b >= (1ULL << 20)) snprintf(s, sizeof s, "%.1f MB", b / 1048576.0); else snprintf(s, sizeof s, "%u KB", (unsigned)(b / 1024)); return s; }
static void hSys() {
  if (!auth()) return;
  Str o; char b[200];
  auto row = [&](const char *k, const Str &v, int pct) { snprintf(b, sizeof b, "%s|%s|%d\n", k, v.c_str(), pct); o += b; };
  size_t tot = LittleFS.totalBytes(), used = LittleFS.usedBytes(); size_t keys = g_store.haveCount();
  row("حافظه‌ی فایل", Str(std::to_string(used / 1024)) + " / " + std::to_string(tot / 1024) + " KB used · free " + std::to_string((tot - used) / 1024), tot ? (int)(used * 100 / tot) : 0);
  row("ایندکس", Str(std::to_string(keys)) + " keys · " + std::to_string(keys * 4 / 1024) + " KB (" + std::to_string(tot ? keys * 4 * 100 / tot : 0) + "% of flash)", -1);
  size_t hs = ESP.getHeapSize(), hf = ESP.getFreeHeap();
  row("رم داخلی", Str(std::to_string(hf / 1024)) + " / " + std::to_string(hs / 1024) + " KB free · min " + std::to_string(ESP.getMinFreeHeap() / 1024), hs ? (int)((hs - hf) * 100 / hs) : 0);
  size_t ps = ESP.getPsramSize(); row("PSRAM", ps ? Str(std::to_string(ESP.getFreePsram() / 1024)) + " / " + std::to_string(ps / 1024) + " KB free" : Str("off"), ps ? (int)((ps - ESP.getFreePsram()) * 100 / ps) : -1);
  size_t sk = ESP.getSketchSize(), sf = ESP.getFreeSketchSpace(); row("برنامه", Str(std::to_string(sk / 1024)) + " / " + std::to_string((sk + sf) / 1024) + " KB", (sk + sf) ? (int)(sk * 100 / (sk + sf)) : 0);
  snprintf(b, sizeof b, "%.1f °C", temperatureRead()); row("دمای تراشه", b, -1);
  uint32_t up = millis() / 1000; snprintf(b, sizeof b, "%ud %uh %um", (unsigned)(up / 86400), (unsigned)(up % 86400 / 3600), (unsigned)(up % 3600 / 60)); row("روشن‌بودن", b, -1);
  snprintf(b, sizeof b, "%d dBm · %s", (int)WiFi.RSSI(), WiFi.SSID().c_str()); row("وای‌فای", b, -1);
  row("اینترنت امروز", Str("↓ ") + fmtB(g_dayBaseRx + (g_rxB - g_dayMarkRx)) + "  ↑ " + fmtB(g_dayBaseTx + (g_txB - g_dayMarkTx)), -1);
  row("اینترنت کل", Str("↓ ") + fmtB(g_netBaseRx + g_rxB) + "  ↑ " + fmtB(g_netBaseTx + g_txB), -1);
  row("از روشن‌شدن", Str("↓ ") + fmtB(g_rxB) + "  ↑ " + fmtB(g_txB), -1);
  snprintf(b, sizeof b, "%u MB · %u MHz", (unsigned)(ESP.getFlashChipSize() >> 20), (unsigned)ESP.getCpuFreqMHz()); row("فلش و پردازنده", b, -1);
  server.send(200, "text/plain; charset=utf-8", o.c_str());
}
static File g_up; static bool g_upCfg = false, g_upMerge = false, g_upDlg = false;
static void hUploadData() {
  if (!auth()) return;
  HTTPUpload &u = server.upload();
  if (u.status == UPLOAD_FILE_START) {
    Str fn = u.filename.c_str(); g_upMerge = fn.size() >= 9 && fn.compare(fn.size() - 9, 9, "merge.txt") == 0; g_upDlg = fn.size() >= 11 && fn.compare(fn.size() - 11, 11, "dialogs.txt") == 0; g_upCfg = !g_upMerge && fn.size() >= 7 && fn.compare(fn.size() - 7, 7, "cfg.txt") == 0;
    LittleFS.remove("/up.tmp"); g_up = LittleFS.open("/up.tmp", "w");
  }
  else if (u.status == UPLOAD_FILE_WRITE) { if (g_up) g_up.write(u.buf, u.currentSize); }
  else if (u.status == UPLOAD_FILE_END) {
    if (g_up) g_up.close();
    if (g_upDlg) { LittleFS.remove("/dialogs.txt"); LittleFS.rename("/up.tmp", "/dialogs.txt"); logLine("dialog list imported"); return; }
    if (g_upMerge) {                                   // فقط کلیدهای موجود در فایل روی تنظیمات فعلی می‌نشینند
      Config c; loadCfg(c); loadCfgFile(c, "/up.tmp"); LittleFS.remove("/up.tmp"); saveCfg(c); g_nextRunMs = millis(); g_cfgDirty = true; logLine("session/settings merged from PC app"); return;
    }
    if (g_upCfg) {
      LittleFS.remove("/cfg.txt"); LittleFS.rename("/up.tmp", "/cfg.txt"); g_nextRunMs = millis(); g_cfgDirty = true; logLine("settings file imported (cfg.txt)"); return;
    }
    File f = LittleFS.open("/up.tmp", "r"); uint8_t hd[16] = {0};
    if (f && f.size() >= 16 && f.read(hd, 16) == 16 && memcmp(hd, "HVX1", 4) == 0) {
      uint32_t mx; memcpy(&mx, hd + 4, 4); f.close();
      LittleFS.remove("/have.bin"); LittleFS.rename("/up.tmp", "/have.bin");
      g_store.setI("max", mx); g_store.setI("indexed", 1); g_store.setI("scan_off", 0);
      char b[80]; snprintf(b, sizeof b, "index imported: %u keys, max id %u", (unsigned)g_store.haveCount(), (unsigned)mx); logLine(b);
    } else { if (f) f.close(); LittleFS.remove("/up.tmp"); logLine("upload rejected: neither cfg.txt nor a HVX1 index file"); }
  }
}
static void hUploadDone() { server.sendHeader("Location", "/"); server.send(303, "text/plain", "ok"); }

void setup() {
  setCpuFrequencyMhz(160);        // کمتر داغ می‌شود؛ برای این کار کافی است
  Serial.begin(115200); delay(200);
  g_mx = xSemaphoreCreateMutex();
  if (!LittleFS.begin(false) && !LittleFS.begin(true, "/littlefs", 10, "ffat") && !LittleFS.begin(true)) Serial.println("LittleFS mount failed");   // پارتیشن spiffs یا ffat (بزرگ ۱۶MB)
  { char sb[80]; snprintf(sb, sizeof sb, "storage: %u / %u KB used · PSRAM %u KB", (unsigned)(LittleFS.usedBytes() / 1024), (unsigned)(LittleFS.totalBytes() / 1024), (unsigned)(ESP.getPsramSize() / 1024)); logLine(sb); }
  pingsLoad(); pinLoad(); ownerLoad(); g_bootMs = g_lastOkMs = millis(); g_bootReason = fsRead("/boot.txt"); LittleFS.remove("/boot.txt");
  Config c; loadCfg(c);
  Str ssid = c.wifiSsid.empty() ? Str(WIFI_SSID) : c.wifiSsid, pass = c.wifiSsid.empty() ? Str(WIFI_PASS) : c.wifiPass;
  WiFi.mode(WIFI_STA); WiFi.setSleep(false); WiFi.setAutoReconnect(true); WiFi.begin(ssid.c_str(), pass.c_str());
  uint32_t t0 = millis(); while (!ssid.empty() && WiFi.status() != WL_CONNECTED && millis() - t0 < 25000) { delay(300); Serial.print('.'); }
  if (WiFi.status() == WL_CONNECTED) { Serial.printf("\nIP %s\n", WiFi.localIP().toString().c_str()); logLine(("WiFi connected, IP " + Str(WiFi.localIP().toString().c_str())).c_str()); }
  else { WiFi.mode(WIFI_AP_STA); WiFi.softAP("TG-Hunter-Setup", "12345678"); logLine("WiFi failed — setup AP 'TG-Hunter-Setup' (pass 12345678), page at 192.168.4.1"); }
  applyTz(c.tzMin);
  if (MDNS.begin("tg-hunter")) MDNS.addService("http", "tcp", 80);
  server.on("/", HTTP_GET, hRoot); server.on("/save", HTTP_POST, hSave); server.on("/status", HTTP_GET, hStatus);
  server.on("/run", HTTP_POST, []() { if (!auth()) return; g_runNow = true; server.send(200, "text/plain", "ok"); });
  server.on("/index", HTTP_POST, []() { if (!auth()) return; g_idxFull = false; g_idxNow = true; server.send(200, "text/plain", "ok"); });
  server.on("/refdlg", HTTP_POST, []() { if (!auth()) return; g_dlgNow = true; if (g_running) g_stop = true; server.send(200, "text/plain", "ok"); });
  server.on("/usepx", HTTP_POST, []() { if (!auth()) return; g_pin = server.arg("k").c_str(); pinSave(); logLine(g_pin.empty() ? "proxy choice: automatic (best ping)" : ("proxy pinned: " + g_pin).c_str()); server.send(200, "text/plain", "ok"); });
  server.on("/bottest", HTTP_POST, []() { if (!auth()) return; Str m = "✅ پیام آزمایشی از ESP32 — ربات درست کار می‌کند."; int old = g_notifyLevel; g_notifyLevel = 2; notify(1, m); g_notifyLevel = old; server.send(200, "text/plain", "ok"); });
  server.on("/botunpair", HTTP_POST, []() { if (!auth()) return; g_ownerUid = g_ownerHash = 0; ownerSave(); Config c; loadCfg(c); char b[12]; snprintf(b, sizeof b, "%06u", (unsigned)(esp_random() % 1000000)); c.botPair = b; saveCfg(c); server.send(200, "text/plain", "ok"); });
  server.on("/pool", HTTP_POST, []() { if (!auth()) return; g_poolNow = true; server.send(200, "text/plain", "ok"); });
  server.on("/ping", HTTP_POST, []() { if (!auth()) return; g_pingNow = true; server.send(200, "text/plain", "ok"); });
  server.on("/pings", HTTP_GET, []() { if (!auth()) return; Config c; loadCfg(c); std::vector<ProxyEnt> v = allProxies(c); orderProxies(v); Str o;
    for (ProxyEnt &p : v) { int m = pingOf(p); o += p.mtp ? "MTProto" : "SOCKS5"; o += "\t" + p.host + ":" + std::to_string(p.port) + "\t" + (m > 0 ? std::to_string(m) : m < 0 ? Str("x") : Str("?")) + "\t" + proxyKey(p) + "\t" + (proxyKey(p) == g_pin ? "1" : "0") + "\t" + (proxyKey(p) == g_curKey ? "1" : "0") + "\n"; }
    server.send(200, "text/plain; charset=utf-8", o.c_str()); });
  server.on("/sys", HTTP_GET, hSys);
  server.on("/pair", HTTP_GET, []() { if (!auth()) return; Config c; loadCfg(c); if (c.botPair.empty()) { char b[12]; snprintf(b, sizeof b, "%06u", (unsigned)(esp_random() % 1000000)); c.botPair = b; saveCfg(c); } server.send(200, "text/plain", c.botPair.c_str()); });
  server.on("/power", HTTP_POST, []() { if (!auth()) return; Config c; loadCfg(c); c.enabled = atoi(server.arg("on").c_str()) ? 1 : 0; saveCfg(c); g_cfgDirty = true;
    if (c.enabled) { g_nextRunMs = millis() + 3000; logLine("program ON"); } else { g_stop = true; logLine("program OFF"); } server.send(200, "text/plain", "ok"); });
  server.on("/stop", HTTP_POST, []() { if (!auth()) return; g_stop = true; server.send(200, "text/plain", "ok"); });
  server.on("/reindex", HTTP_POST, []() { if (!auth()) return; g_idxFull = true; g_idxNow = true; server.send(200, "text/plain", "ok"); });
  server.on("/dialogs", HTTP_GET, []() { if (!auth()) return; File f = LittleFS.open("/dialogs.txt", "r"); if (!f) { server.send(200, "text/plain; charset=utf-8", ""); return; } server.streamFile(f, "text/plain; charset=utf-8"); f.close(); });
  server.on("/api/dst", HTTP_GET, []() { if (!auth()) return; Config c; loadCfg(c); server.send(200, "text/plain; charset=utf-8", c.dst.c_str()); });
  server.on("/api/ping", HTTP_GET, []() { server.send(200, "text/plain", "TGH1 2.0"); });
  server.on("/wifi", HTTP_POST, []() {
    if (!auth()) return;
    Config c; loadCfg(c); c.wifiSsid = Str(server.arg("ssid").c_str()); c.wifiPass = Str(server.arg("pass").c_str());
    bool ok = saveCfg(c); server.send(ok ? 200 : 500, "text/plain", ok ? "ok, restarting" : "save failed");
    if (ok) { delay(600); ESP.restart(); }
  });
  server.on("/upload", HTTP_POST, hUploadDone, hUploadData);
  server.begin();
  g_nextRunMs = millis() + 20000;                                  // اولین دور ۲۰ ثانیه بعد از روشن‌شدن
  xTaskCreatePinnedToCore(hunterTask, "hunter", 32 * 1024, nullptr, 1, nullptr, 1);
  xTaskCreatePinnedToCore(botTask, "bot", 24 * 1024, nullptr, 1, nullptr, 0);
}
void loop() { server.handleClient(); netTick(); delay(2); }
