// hunt_util.h — توابع خالص: نرمال‌سازی نام، اثرانگشت‌ها (همان msg_keys برنامه)، کپشن شماره‌دار
#pragma once
#include <string>
#include <vector>
#include <stdint.h>
#include "portable.h"

typedef std::string Str;

static inline uint32_t hk_hash(const Str &k) {                 // FNV-1a 64 → تا شده به 32 بیت (همان در export_for_esp32.py)
  uint64_t h = 1469598103934665603ULL;
  for (unsigned char c : k) { h ^= c; h *= 1099511628211ULL; }
  return (uint32_t)(h ^ (h >> 32));
}
static inline Str i64s(int64_t v) { char b[32]; snprintf(b, sizeof b, "%lld", (long long)v); return b; }

// UTF-8
static inline bool u8next(const Str &s, size_t &i, uint32_t &cp) {
  if (i >= s.size()) return false;
  unsigned char c = s[i];
  int n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
  if (n == 1) { cp = c; i++; return true; }
  if (i + n > s.size()) { cp = c; i++; return true; }
  cp = c & (0xFF >> (n + 1));
  for (int k = 1; k < n; k++) cp = (cp << 6) | ((unsigned char)s[i + k] & 0x3F);
  i += n; return true;
}
static inline void u8put(Str &o, uint32_t cp) {
  if (cp < 0x80) o += (char)cp;
  else if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 63)); }
  else if (cp < 0x10000) { o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 63)); o += (char)(0x80 | (cp & 63)); }
  else { o += (char)(0xF0 | (cp >> 18)); o += (char)(0x80 | ((cp >> 12) & 63)); o += (char)(0x80 | ((cp >> 6) & 63)); o += (char)(0x80 | (cp & 63)); }
}
static inline uint32_t cp_lower(uint32_t c) {
  if (c >= 'A' && c <= 'Z') return c + 32;
  if (c < 0x80) return c;
  if ((c >= 0xC0 && c <= 0xDE && c != 0xD7)) return c + 32;
  if (c >= 0x391 && c <= 0x3A9) return c + 32;
  if (c >= 0x410 && c <= 0x42F) return c + 32;
  if (c >= 0x400 && c <= 0x40F) return c + 80;
  if (c >= 0x100 && c <= 0x17F && c != 0x130 && c != 0x131 && c != 0x138 && c != 0x149 && c != 0x17F) {
    bool oddUpper = (c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E);
    if (oddUpper) return (c & 1) ? c + 1 : c; else return (c & 1) ? c : c + 1;
  }
  return c;
}
// معادل تقریبی \w در پایتون (حروف/ارقام یونیکد؛ بدون علامت‌های ترکیبی و نویسه‌ی نیم‌فاصله)
static inline bool cp_word(uint32_t c) {
  if (c < 0x80) return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
  if (c == 0xAA || c == 0xB5 || c == 0xBA || c == 0xB2 || c == 0xB3 || c == 0xB9) return true;
  if (c >= 0xC0 && c <= 0x24F) return c != 0xD7 && c != 0xF7;
  if (c >= 0x370 && c <= 0x3FF) return c != 0x37E && c != 0x387 && c != 0x375 && c != 0x384 && c != 0x385;
  if (c >= 0x400 && c <= 0x52F) return !(c >= 0x482 && c <= 0x489);
  if (c >= 0x5D0 && c <= 0x5EA) return true;
  if (c >= 0x600 && c <= 0x6FF) {
    if (c <= 0x61F) return false;
    if (c >= 0x64B && c <= 0x65F) return false;
    if (c >= 0x66A && c <= 0x66D) return false;
    if (c == 0x670 || c == 0x6D4 || c == 0x6DD || c == 0x6DE || c == 0x6E9 || c == 0x6FD || c == 0x6FE) return false;
    if ((c >= 0x6D6 && c <= 0x6DC) || (c >= 0x6DF && c <= 0x6E4) || c == 0x6E7 || c == 0x6E8 || (c >= 0x6EA && c <= 0x6ED)) return false;
    return true;
  }
  if (c >= 0x3041 && c <= 0x30FF) return !(c >= 0x3099 && c <= 0x309C);
  if (c >= 0x4E00 && c <= 0x9FFF) return true;
  if (c >= 0xAC00 && c <= 0xD7A3) return true;
  return false;
}
static inline Str hk_lower(const Str &s) { Str o; size_t i = 0; uint32_t c; while (u8next(s, i, c)) u8put(o, cp_lower(c)); return o; }
static inline bool is_ws(unsigned char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f'; }
static inline Str hk_strip(const Str &s) {
  size_t a = 0, b = s.size();
  while (a < b && is_ws(s[a])) a++;
  while (b > a && is_ws(s[b - 1])) b--;
  return s.substr(a, b - a);
}
static inline Str hk_norm(const Str &s) {     // re.sub(r"[\W_]+", "", s.lower())
  Str o; size_t i = 0; uint32_t c;
  while (u8next(s, i, c)) { c = cp_lower(c); if (cp_word(c)) u8put(o, c); }
  return o;
}
static inline Str hk_collapse_ws_lower(const Str &s) {   // " ".join(s.split()).lower()
  Str o; bool pend = false;
  for (unsigned char c : s) { if (is_ws(c)) { pend = !o.empty(); continue; } if (pend) { o += ' '; pend = false; } o += (char)c; }
  return hk_lower(o);
}

struct DocInfo {          // اطلاعات لازم برای کلیدها و کپشن
  int64_t docId = 0, photoId = 0; int64_t size = 0; int dur = 0;
  Str title, perf, fname;       // title/perf از ویژگی‌ی audio؛ fname نام فایل
  bool hasMedia = false; Str text;
};
// همان msg_keys برنامه
static inline void hk_keys(const DocInfo &m, std::vector<Str> &ks) {
  if (m.photoId) ks.push_back("p:" + i64s(m.photoId));
  if (m.docId) ks.push_back("d:" + i64s(m.docId));
  if (m.docId) {                                    // m.file فقط برای سند (عکس: نام و عنوان ندارد)
    Str nm = hk_lower(hk_strip(m.fname)), ttl = hk_lower(hk_strip(m.title));
    if (m.size && !nm.empty()) ks.push_back("s:" + i64s(m.size) + ":" + nm);
    if (m.size && !ttl.empty()) ks.push_back("a:" + i64s(m.size) + ":" + ttl + ":" + hk_lower(hk_strip(m.perf)));
    if (!ttl.empty()) ks.push_back("n:" + hk_norm(m.perf) + "|" + hk_norm(ttl));
  }
  if (!m.hasMedia) {
    Str t = hk_collapse_ws_lower(m.text);
    if (!t.empty()) {
      Sha1 sh; sh.add(t.data(), t.size()); uint8_t d[20]; sh.done(d);
      char hex[41]; for (int i = 0; i < 20; i++) snprintf(hex + i * 2, 3, "%02x", d[i]);
      hex[20] = 0; ks.push_back(Str("t:") + hex);
    }
  }
}

// برای کم‌کردن حجم ایندکس فقط کلیدهای مؤثر ذخیره/مقایسه می‌شوند: a: همیشه حذف (زیرمجموعه‌ی n:) و s: برای آهنگ‌ها حذف
static inline void hk_filter(std::vector<Str> &ks, bool audio) {
  std::vector<Str> o;
  for (Str &k : ks) { if (k.compare(0, 2, "a:") == 0) continue; if (audio && (k.compare(0, 2, "s:") == 0 || k.compare(0, 2, "t:") == 0)) continue; o.push_back(k); }
  ks.swap(o);
}

// اطلاعات آهنگ مثل audio_info + _enrich(بدون ID3)
struct SongInfo { Str title, perf, name; int dur = 0; Str size; };
static inline Str hk_splitext(const Str &n) { size_t d = n.rfind('.'); if (d == Str::npos || d == 0 || n.find('/', d) != Str::npos) return n; return n.substr(0, d); }
static inline void hk_replace_all(Str &s, const Str &a, const Str &b) { if (a.empty()) return; size_t p = 0; while ((p = s.find(a, p)) != Str::npos) { s.replace(p, a.size(), b); p += b.size(); } }
static inline SongInfo hk_song(const DocInfo &m) {
  SongInfo s; s.title = m.title; s.perf = m.perf; s.name = m.fname; s.dur = m.dur;
  if (s.title.empty()) s.title = s.name.empty() ? Str() : hk_splitext(s.name);
  if ((s.perf.empty() || s.title.empty()) && !s.name.empty()) {
    Str base = hk_strip(hk_splitext(s.name)); hk_replace_all(base, "_", " "); base = hk_strip(base);
    Str fp, ft; size_t k = base.find(" - ");
    if (k != Str::npos) { fp = hk_strip(base.substr(0, k)); ft = hk_strip(base.substr(k + 3)); } else ft = base;
    if (s.perf.empty()) s.perf = fp;
    if (s.title.empty()) s.title = ft;
  }
  char b[32]; snprintf(b, sizeof b, "%.1f MB", (double)m.size / 1048576.0); s.size = b;
  return s;
}
static inline Str hk_song_key(const SongInfo &s) { return s.title.empty() ? Str() : "n:" + hk_norm(s.perf) + "|" + hk_norm(s.title); }
static inline Str hk_caption(const Str &tpl, const SongInfo &s, int n, const Str &chan, const Str &tag) {
  Str o = tpl; hk_replace_all(o, "{size}", s.size); hk_replace_all(o, "{tag}", tag);
  char d[24]; snprintf(d, sizeof d, "%d:%02d", s.dur / 60, s.dur % 60);
  hk_replace_all(o, "{title}", s.title); hk_replace_all(o, "{performer}", s.perf); hk_replace_all(o, "{duration}", d);
  hk_replace_all(o, "{name}", s.name); hk_replace_all(o, "{n}", i64s(n)); hk_replace_all(o, "{channel}", chan); hk_replace_all(o, "{size}", s.size);
  Str r; int nl = 0;                                   // \n{3,} → \n\n
  for (char c : o) { if (c == '\n') { nl++; if (nl <= 2) r += c; } else { nl = 0; r += c; } }
  return hk_strip(r);
}
// NUM_RX: ^\s*[●•]\s*(\d+)
static inline int64_t hk_num_prefix(const Str &t) {
  size_t i = 0; while (i < t.size() && is_ws(t[i])) i++;
  if (t.compare(i, 3, "\xE2\x97\x8F") == 0 || t.compare(i, 3, "\xE2\x80\xA2") == 0) i += 3; else return -1;
  while (i < t.size() && is_ws(t[i])) i++;
  if (i >= t.size() || t[i] < '0' || t[i] > '9') return -1;
  int64_t v = 0; while (i < t.size() && t[i] >= '0' && t[i] <= '9') { v = v * 10 + (t[i] - '0'); i++; }
  return v;
}
static const char *HK_DEFAULT_TPL = "\xE2\x97\x8F {n}\n\n   | Band: {performer}\n   | Title: {title}\n   | Duration: {duration}\n   | Size: {size}\n\n\xF0\x9F\x86\x94 {tag}";

// ───────── پیام‌های خودکار (زمان‌بندی) ─────────
// هر خط:  i|30|C|id|hash|متن   (هر ۳۰ دقیقه)      d|21:30|C|id|hash|متن   (هر روز ساعت ۲۱:۳۰ به وقت محلی)
struct MsgEnt { char mode = 0; int val = 0, hh = 0, mm = 0; char ptype = 'C'; int64_t id = 0, hash = 0; Str text; };
static inline bool hk_parse_msg(const Str &line, MsgEnt &m) {
  size_t pos[5]; size_t a = 0;
  for (int i = 0; i < 5; i++) { a = line.find('|', i ? pos[i - 1] + 1 : 0); if (a == Str::npos) return false; pos[i] = a; }
  Str mode = line.substr(0, pos[0]), val = line.substr(pos[0] + 1, pos[1] - pos[0] - 1), pt = line.substr(pos[1] + 1, pos[2] - pos[1] - 1);
  if (mode.size() != 1 || pt.size() != 1) return false;
  m.mode = mode[0]; m.ptype = pt[0];
  m.id = atoll(line.substr(pos[2] + 1, pos[3] - pos[2] - 1).c_str()); m.hash = atoll(line.substr(pos[3] + 1, pos[4] - pos[3] - 1).c_str());
  m.text = line.substr(pos[4] + 1); hk_replace_all(m.text, "\\n", "\n");
  if (m.text.empty()) return false;
  if (m.mode == 'i') { m.val = atoi(val.c_str()); return m.val >= 1; }
  if (m.mode == 'd') { int h, mi; if (sscanf(val.c_str(), "%d:%d", &h, &mi) != 2 || h < 0 || h > 23 || mi < 0 || mi > 59) return false; m.hh = h; m.mm = mi; return true; }
  return false;
}
// بازه‌ی روزانه: از لحظه‌ی تعیین‌شده تا ۳۰ دقیقه بعد (اگر دستگاه دیر روشن شد) و فقط یک‌بار در روز
static inline bool hk_daily_due(int64_t localEpoch, int hh, int mm, int64_t lastDay) {
  int64_t day = localEpoch / 86400; int cur = (int)((localEpoch % 86400) / 60), tgt = hh * 60 + mm;
  return day != lastDay && cur >= tgt && cur - tgt < 30;
}

// ───────── ویرایش کپشن (همان edit_caption برنامه؛ بدون regex) ─────────
struct CapOpts { Str mode = "template", rules, prefix, suffix; bool nolinks = false, nomen = false, nohash = false; };
static inline bool hk_is_word(unsigned char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c >= 0x80; }
static inline Str hk_lower_ascii(Str s) { for (char &c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; }
static inline void hk_replace_ci(Str &t, const Str &a, const Str &b) {
  if (a.empty()) return; Str lt = hk_lower_ascii(t), la = hk_lower_ascii(a), o; size_t i = 0;
  while (i < t.size()) { if (lt.compare(i, la.size(), la) == 0) { o += b; i += la.size(); } else o += t[i++]; }
  t = o;
}
static inline Str hk_tidy(const Str &t) {           // [ \t]{2,}→" " · [ \t]+\n→\n · \n{3,}→\n\n · strip
  Str a; for (size_t i = 0; i < t.size();) { if (t[i] == ' ' || t[i] == '\t') { size_t j = i; while (j < t.size() && (t[j] == ' ' || t[j] == '\t')) j++; if (j - i >= 2) a += ' '; else a += t[i]; i = j; } else a += t[i++]; }
  Str b; for (size_t i = 0; i < a.size(); i++) { if (a[i] == ' ' || a[i] == '\t') { size_t j = i; while (j < a.size() && (a[j] == ' ' || a[j] == '\t')) j++; if (j < a.size() && a[j] == '\n') { i = j - 1; continue; } } b += a[i]; }
  Str c; int nl = 0; for (char ch : b) { if (ch == '\n') { nl++; if (nl <= 2) c += ch; } else { nl = 0; c += ch; } }
  return hk_strip(c);
}
static inline Str hk_strip_kind(const Str &t, int how) {   // 0 لینک · 1 @آیدی · 2 هشتگ
  Str o; size_t n = t.size();
  for (size_t i = 0; i < n;) {
    unsigned char ch = t[i]; bool pw = i > 0 && hk_is_word((unsigned char)t[i - 1]); size_t e = 0;
    if (how == 0) {
      Str h = hk_lower_ascii(t.substr(i, 8));
      size_t st = 0; if (h.compare(0, 7, "http://") == 0) st = 7; else if (h.compare(0, 8, "https://") == 0) st = 8;
      else if (h.compare(0, 5, "t.me/") == 0 && !(pw || (i > 0 && t[i - 1] == '/'))) st = 5;
      if (st) { size_t j = i + st; while (j < n && !(t[j] == ' ' || t[j] == '\t' || t[j] == '\n' || t[j] == '\r' || t[j] == '<' || t[j] == '>' || t[j] == '"' || t[j] == '\'')) j++; if (j > i + st) e = j; }
    } else if (how == 1 && ch == '@' && !pw) {
      size_t j = i + 1; while (j < n && j - i - 1 < 32 && ((t[j] >= '0' && t[j] <= '9') || (t[j] >= 'a' && t[j] <= 'z') || (t[j] >= 'A' && t[j] <= 'Z') || t[j] == '_')) j++; if (j - i - 1 >= 4) e = j;
    } else if (how == 2 && ch == '#' && !pw) {
      size_t j = i + 1; while (j < n && !(t[j] == ' ' || t[j] == '\t' || t[j] == '\n' || t[j] == '\r' || t[j] == '#')) j++; if (j > i + 1) e = j;
    }
    if (e) i = e; else o += t[i++];
  }
  return hk_tidy(o);
}
static inline Str hk_edit_caption(const Str &text, const CapOpts &c) {
  Str t = text;
  size_t i = 0; while (i <= c.rules.size()) {
    size_t e = c.rules.find('\n', i); if (e == Str::npos) e = c.rules.size(); Str ln = c.rules.substr(i, e - i); i = e + 1;
    size_t p = ln.find("=>"); if (p == Str::npos) continue; Str a = hk_strip(ln.substr(0, p)), b = hk_strip(ln.substr(p + 2)); if (a.empty()) continue;
    hk_replace_all(b, "\\n", "\n"); hk_replace_ci(t, a, b);
  }
  if (c.nolinks) t = hk_strip_kind(t, 0);
  if (c.nomen) t = hk_strip_kind(t, 1);
  if (c.nohash) t = hk_strip_kind(t, 2);
  Str pre = c.prefix, suf = c.suffix; hk_replace_all(pre, "\\n", "\n"); hk_replace_all(suf, "\\n", "\n");
  if (!pre.empty()) t = t.empty() ? pre : pre + "\n" + t;
  if (!suf.empty()) t = t.empty() ? suf : t + "\n" + suf;
  return hk_strip(t);
}
