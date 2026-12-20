// botfmt.h — قالب‌بندی پیام‌های ربات (آمار، مدت‌زمان، نوار) — بدون وابستگی به Arduino، قابل تست روی PC
#pragma once
#include <string>
#include <vector>
#include <map>
#include <algorithm>
#include <stdio.h>
#include <stdlib.h>

struct HistEnt { long long t = 0; std::string src, title; };
static std::vector<HistEnt> hist_parse(const std::string &txt) {
  std::vector<HistEnt> o; size_t i = 0;
  while (i < txt.size()) {
    size_t e = txt.find('\n', i); if (e == std::string::npos) e = txt.size();
    std::string l = txt.substr(i, e - i); i = e + 1;
    size_t a = l.find('|'); if (a == std::string::npos) continue; size_t b = l.find('|', a + 1); if (b == std::string::npos) continue;
    HistEnt h; h.t = atoll(l.substr(0, a).c_str()); h.src = l.substr(a + 1, b - a - 1); h.title = l.substr(b + 1);
    while (!h.title.empty() && (h.title.back() == '\r')) h.title.pop_back(); o.push_back(h);
  }
  return o;
}
static std::string fmt_ago(long long secs) {
  if (secs < 0) secs = 0; char b[48];
  if (secs < 90) return "همین الان";
  if (secs < 3600) { snprintf(b, sizeof b, "%lld دقیقه پیش", secs / 60); return b; }
  if (secs < 86400) { snprintf(b, sizeof b, "%lld ساعت پیش", secs / 3600); return b; }
  snprintf(b, sizeof b, "%lld روز پیش", secs / 86400); return b;
}
static std::string fmt_dur(long long secs) {
  if (secs < 0) secs = 0; char b[64]; long long d = secs / 86400, h = (secs % 86400) / 3600, m = (secs % 3600) / 60;
  if (d) snprintf(b, sizeof b, "%lld روز و %lld ساعت", d, h); else if (h) snprintf(b, sizeof b, "%lld ساعت و %lld دقیقه", h, m); else snprintf(b, sizeof b, "%lld دقیقه", m);
  return b;
}
static std::string bar10(int pct) { int n = (pct * 10 + 50) / 100; if (n > 10) n = 10; std::string s; for (int i = 0; i < 10; i++) s += i < n ? "█" : "░"; return s; }
static std::string clip(const std::string &s, size_t n) {         // کوتاه‌کردن امن UTF-8
  if (s.size() <= n) return s; size_t k = n; while (k > 0 && ((unsigned char)s[k] & 0xC0) == 0x80) k--; return s.substr(0, k) + "…";
}
// آمار «hours» ساعت گذشته از تاریخچه
static std::string hist_stats(const std::vector<HistEnt> &h, long long now, int hours, int showLast = 5) {
  long long from = now - (long long)hours * 3600; std::vector<const HistEnt *> in; for (auto &e : h) if (e.t >= from && e.t <= now + 600) in.push_back(&e);
  char b[160]; std::string o; snprintf(b, sizeof b, "📈 آمار %d ساعت گذشته\n━━━━━━━━━━━━━━\n", hours); o += b;
  if (in.empty()) { o += "هیچ موردی اضافه نشده.\n"; return o; }
  snprintf(b, sizeof b, "🎵 مجموع موارد افزوده‌شده: %d\n", (int)in.size()); o += b;
  std::map<std::string, int> cnt; for (auto *e : in) cnt[e->src.empty() ? "?" : e->src]++;
  std::vector<std::pair<int, std::string>> v; for (auto &kv : cnt) v.push_back({kv.second, kv.first}); std::sort(v.begin(), v.end(), [](const std::pair<int, std::string> &a, const std::pair<int, std::string> &b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
  o += "\n📥 به تفکیک منبع:\n";
  for (size_t i = 0; i < v.size() && i < 6; i++) { int pct = v[i].first * 100 / (int)in.size(); snprintf(b, sizeof b, "%s %d  (%d%%)\n", bar10(pct).c_str(), v[i].first, pct); o += b; o += "   " + clip(v[i].second, 40) + "\n"; }
  if (v.size() > 6) { snprintf(b, sizeof b, "… و %d منبع دیگر\n", (int)v.size() - 6); o += b; }
  std::sort(in.begin(), in.end(), [](const HistEnt *a, const HistEnt *b) { return a->t > b->t; });
  o += "\n🕒 آخرین‌ها:\n";
  for (int i = 0; i < showLast && i < (int)in.size(); i++) o += "• " + clip(in[i]->title, 36) + " — " + clip(in[i]->src, 22) + " (" + fmt_ago(now - in[i]->t) + ")\n";
  return o;
}
// تاریخ شمسی + ساعت محلی: jal_str(unix, tzMin) → "۱۴۰۵/۰۹/۲۷ ۱۶:۴۸" (ارقام لاتین)
static std::string jal_str(long long t, int tzMin, bool withTime = true) {
  long long l = t + (long long)tzMin * 60, days = l / 86400; if (l < 0 && l % 86400) days--;
  long long sec = l - days * 86400; long long z = days + 719468, era = (z >= 0 ? z : z - 146096) / 146097, doe = z - era * 146097;
  long long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, y = yoe + era * 400, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
  int d = (int)(doy - (153 * mp + 2) / 5 + 1), m = (int)(mp < 10 ? mp + 3 : mp - 9); if (m <= 2) y++;
  int gy = (int)y, gm = m, gd = d;
  static const int gdm[] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
  int gy2 = gm > 2 ? gy + 1 : gy; long long dn = 355666 + 365LL * gy + (gy2 + 3) / 4 - (gy2 + 99) / 100 + (gy2 + 399) / 400 + gd + gdm[gm - 1];
  long long jy = -1595 + 33 * (dn / 12053); dn %= 12053; jy += 4 * (dn / 1461); dn %= 1461;
  if (dn > 365) { jy += (dn - 1) / 365; dn = (dn - 1) % 365; }
  int jm, jd; if (dn < 186) { jm = 1 + (int)(dn / 31); jd = 1 + (int)(dn % 31); } else { jm = 7 + (int)((dn - 186) / 30); jd = 1 + (int)((dn - 186) % 30); }
  char b[40]; if (withTime) snprintf(b, sizeof b, "%04d/%02d/%02d %02d:%02d", (int)jy, jm, jd, (int)(sec / 3600), (int)(sec % 3600 / 60)); else snprintf(b, sizeof b, "%04d/%02d/%02d", (int)jy, jm, jd);
  return b;
}
