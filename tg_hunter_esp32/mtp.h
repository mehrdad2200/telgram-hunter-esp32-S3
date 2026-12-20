// mtp.h — اتصال از راه MTProxy (obfuscated2 ساده / dd / Fake-TLS ee). MtClient همان abridged را می‌نویسد؛
// MtpConn آن را به‌صورت جریان رمزشده‌ی پراکسی درمی‌آورد و برعکس.
#pragma once
#include "mtproto.h"
#include <string>
#include <vector>

static void hk_hmac_sha256(const uint8_t *key, size_t kn, const uint8_t *msg, size_t mn, uint8_t out[32]) {
  uint8_t k[64] = {0}, ip[64], op[64];
  if (kn > 64) { Sha256 h; h.add(key, kn); h.done(k); } else memcpy(k, key, kn);
  for (int i = 0; i < 64; i++) { ip[i] = k[i] ^ 0x36; op[i] = k[i] ^ 0x5c; }
  uint8_t in[32]; { Sha256 h; h.add(ip, 64); h.add(msg, mn); h.done(in); }
  Sha256 h; h.add(op, 64); h.add(in, 32); h.done(out);
}

struct AesCtr {                       // AES-256-CTR (شمارنده‌ی ۱۲۸ بیتی big-endian)
  AesCtx a; uint8_t ctr[16], ks[16]; int pos = 16;
  void init(const uint8_t key[32], const uint8_t iv[16]) { a.setEnc(key); memcpy(ctr, iv, 16); pos = 16; }
  void apply(uint8_t *p, size_t n) {
    for (size_t i = 0; i < n; i++) {
      if (pos == 16) { a.enc(ctr, ks); pos = 0; for (int j = 15; j >= 0; j--) if (++ctr[j]) break; }
      p[i] ^= ks[pos++];
    }
  }
};

struct MtpSecret { bool ok = false, tls = false, padded = false; uint8_t key[16]; std::string domain; };
static bool mtp_is_hex(const std::string &s) { if (s.empty() || s.size() % 2) return false; for (char c : s) if (!isxdigit((unsigned char)c)) return false; return true; }
static std::vector<uint8_t> mtp_unhex(const char *s) { std::vector<uint8_t> o; for (; s[0] && s[1]; s += 2) { char t[3] = {s[0], s[1], 0}; o.push_back((uint8_t)strtol(t, 0, 16)); } return o; }
static MtpSecret mtp_parse_secret(const std::string &hex) {
  MtpSecret s; if (!mtp_is_hex(hex)) return s;
  std::vector<uint8_t> b = mtp_unhex(hex.c_str());
  if (b.size() == 16) { memcpy(s.key, b.data(), 16); s.ok = true; }
  else if (b.size() == 17 && b[0] == 0xdd) { memcpy(s.key, b.data() + 1, 16); s.padded = true; s.ok = true; }
  else if (b.size() > 17 && b[0] == 0xee) { memcpy(s.key, b.data() + 1, 16); s.domain.assign((const char *)b.data() + 17, b.size() - 17); s.tls = s.padded = true; s.ok = s.domain.size() < 200; }
  return s;
}

// ClientHello ۵۱۷ بایتی (همان ساختار mtproxy.py / Telegram Desktop)
static std::vector<uint8_t> mtp_client_hello(const MtpSecret &sc, int64_t now) {
  auto u16 = [](std::vector<uint8_t> &v, uint16_t x) { v.push_back(x >> 8); v.push_back(x & 255); };
  auto cat = [](std::vector<uint8_t> &v, const std::vector<uint8_t> &x) { v.insert(v.end(), x.begin(), x.end()); };
  auto ext = [&](std::vector<uint8_t> &v, uint16_t t, const std::vector<uint8_t> &b) { u16(v, t); u16(v, (uint16_t)b.size()); cat(v, b); };
  std::vector<uint8_t> e, b, r32(32); const std::string &d = sc.domain;
  ext(e, 0x0a0a, {});
  b.clear(); u16(b, (uint16_t)(d.size() + 3)); b.push_back(0); u16(b, (uint16_t)d.size()); b.insert(b.end(), d.begin(), d.end()); ext(e, 0x0000, b);
  ext(e, 0x0017, {}); ext(e, 0xff01, {0});
  b.clear(); u16(b, 8); cat(b, mtp_unhex("2a2a001d00170018")); ext(e, 0x000a, b);
  ext(e, 0x000b, {1, 0}); ext(e, 0x0023, {});
  b.clear(); u16(b, 14); b.push_back(2); b.push_back('h'); b.push_back('2'); b.push_back(8); for (const char *a = "http/1.1"; *a; a++) b.push_back(*a); ext(e, 0x0010, b);
  ext(e, 0x0005, {1, 0, 0, 0, 0});
  b.clear(); u16(b, 16); cat(b, mtp_unhex("04030804040105030805050108060601")); ext(e, 0x000d, b);
  ext(e, 0x0012, {});
  b.clear(); u16(b, 41); cat(b, mtp_unhex("2a2a000100")); cat(b, mtp_unhex("001d0020")); hal_random(r32.data(), 32); cat(b, r32); ext(e, 0x0033, b);
  ext(e, 0x002d, {1, 1});
  b.clear(); b.push_back(0x0a); cat(b, mtp_unhex("2a2a0304030303020301")); ext(e, 0x002b, b);
  ext(e, 0x001b, {2, 0, 2}); ext(e, 0x4a4a, {0});
  std::vector<uint8_t> h = mtp_unhex("16030102000100" "01fc0303");
  h.resize(h.size() + 32, 0); h.push_back(0x20); hal_random(r32.data(), 32); cat(h, r32);
  std::vector<uint8_t> suites = mtp_unhex("0a0a130113021303c02bc02fc02cc030cca9cca8c013c014009c009d002f0035");
  u16(h, (uint16_t)suites.size()); cat(h, suites); h.push_back(1); h.push_back(0);
  int fixed = (int)(h.size() + 2 + e.size()); int pad = 517 - fixed - 4;
  if (pad < 0) pad = 0;
  ext(e, 0x0015, std::vector<uint8_t>(pad, 0));
  u16(h, (uint16_t)e.size()); cat(h, e);
  uint8_t dig[32]; hk_hmac_sha256(sc.key, 16, h.data(), h.size(), dig);
  uint32_t ts = (uint32_t)now; for (int i = 0; i < 4; i++) dig[28 + i] ^= (uint8_t)(ts >> (8 * i));
  memcpy(h.data() + 11, dig, 32);
  return h;
}

struct MtpConn : Conn {
  Conn *lo = nullptr; MtpSecret sc; AesCtr enc, dec; bool swallow = true;
  std::vector<uint8_t> rx; size_t rxo = 0;           // بایت‌های abridged آماده‌ی تحویل به MtClient
  std::vector<uint8_t> raw; size_t rawo = 0;         // بایت‌های رمزگشایی‌شده‌ی خام (قبل از بازچینی)

  bool loRead(uint8_t *p, size_t n, uint32_t t) { return lo->readFull(p, n, t); }
  bool loWrite(const uint8_t *p, size_t n) {
    if (!sc.tls) return lo->writeAll(p, n);
    std::vector<uint8_t> o; for (size_t i = 0; i < n; i += 4096) { size_t k = n - i < 4096 ? n - i : 4096; o.push_back(0x17); o.push_back(3); o.push_back(3); o.push_back(k >> 8); o.push_back(k & 255); o.insert(o.end(), p + i, p + i + k); }
    return lo->writeAll(o.data(), o.size());
  }
  // n بایت رمزگشایی‌شده
  bool stream(uint8_t *p, size_t n, uint32_t t) {
    while (raw.size() - rawo < n) {
      if (rawo > 0 && rawo == raw.size()) { raw.clear(); rawo = 0; }
      if (sc.tls) {
        uint8_t h[5]; if (!loRead(h, 5, t)) return false; size_t ln = ((size_t)h[3] << 8) | h[4]; std::vector<uint8_t> body(ln); if (ln && !loRead(body.data(), ln, t)) return false;
        if (h[0] != 0x17) continue; dec.apply(body.data(), ln); raw.insert(raw.end(), body.begin(), body.end());
      } else {
        size_t need = n - (raw.size() - rawo); std::vector<uint8_t> c(need); if (!loRead(c.data(), need, t)) return false; dec.apply(c.data(), need); raw.insert(raw.end(), c.begin(), c.end());
      }
    }
    memcpy(p, raw.data() + rawo, n); rawo += n; return true;
  }
  // پس از اتصال TCP به پراکسی: (TLS) + هدر ۶۴ بایتی. dc = شماره‌ی DC
  bool handshake(Conn *lower, const MtpSecret &s, int dc, int64_t now, char *err, size_t en) {
    lo = lower; sc = s; swallow = true; rx.clear(); rxo = 0; raw.clear(); rawo = 0;
    if (sc.tls) {
      std::vector<uint8_t> h = mtp_client_hello(sc, now);
      if (!lo->writeAll(h.data(), h.size())) { snprintf(err, en, "tls write"); return false; }
      bool sawHello = false;
      for (int i = 0; i < 3; i++) {
        uint8_t hd[5]; if (!lo->readFull(hd, 5, 8000)) { snprintf(err, en, "tls timeout"); return false; }
        size_t ln = ((size_t)hd[3] << 8) | hd[4]; std::vector<uint8_t> b(ln); if (ln && !lo->readFull(b.data(), ln, 8000)) { snprintf(err, en, "tls short"); return false; }
        if (hd[0] == 0x16) sawHello = true; if (hd[0] == 0x17) break;
        if (hd[0] != 0x16 && hd[0] != 0x14) { snprintf(err, en, "bad tls reply"); return false; }
      }
      if (!sawHello) { snprintf(err, en, "bad tls reply"); return false; }
      static const uint8_t ccs[6] = {0x14, 3, 3, 0, 1, 1}; if (!lo->writeAll(ccs, 6)) { snprintf(err, en, "tls write"); return false; }
    }
    uint8_t init[64];
    while (true) {
      hal_random(init, 64); uint32_t f = init[0] | init[1] << 8 | init[2] << 16 | (uint32_t)init[3] << 24, f2 = init[4] | init[5] << 8 | init[6] << 16 | (uint32_t)init[7] << 24;
      if (init[0] == 0xef || f == 0x44414548 || f == 0x54534f50 || f == 0x20544547 || f == 0xeeeeeeee || f == 0xdddddddd || f == 0x02010316 || f2 == 0) continue; break;
    }
    uint32_t tag = sc.padded ? 0xdddddddd : 0xefefefef; for (int i = 0; i < 4; i++) init[56 + i] = (uint8_t)(tag >> (8 * i));
    init[60] = (uint8_t)(dc & 255); init[61] = (uint8_t)((dc >> 8) & 255);
    uint8_t rev[48]; for (int i = 0; i < 48; i++) rev[i] = init[8 + 47 - i];
    uint8_t buf[48], k1[32], k2[32];
    memcpy(buf, init + 8, 32); memcpy(buf + 32, sc.key, 16); { Sha256 h; h.add(init + 8, 32); h.add(sc.key, 16); h.done(k1); }
    { Sha256 h; h.add(rev, 32); h.add(sc.key, 16); h.done(k2); }
    enc.init(k1, init + 40); dec.init(k2, rev + 32);
    uint8_t e[64]; memcpy(e, init, 64); enc.apply(e, 64);
    uint8_t out[64]; memcpy(out, init, 56); memcpy(out + 56, e + 56, 8);
    if (!loWrite(out, 64)) { snprintf(err, en, "write failed"); return false; }
    return true;
  }
  bool writeAll(const uint8_t *p, size_t n) override {
    if (swallow) { swallow = false; if (n == 1 && p[0] == 0xef) return true; }   // بایت ۰xef مربوط به MtClient؛ هدر خودمان فرستاده شده
    std::vector<uint8_t> o;
    if (sc.padded) {
      size_t off = 0, w = 0;
      if (n >= 1 && p[0] < 0x7f) { w = p[0]; off = 1; } else if (n >= 4 && p[0] == 0x7f) { w = p[1] | (p[2] << 8) | (p[3] << 16); off = 4; } else return false;
      if (off + w * 4 != n) return false;
      uint8_t padn[4]; hal_random(padn, 4); size_t pl = padn[0] & 3; size_t L = w * 4 + pl;
      o.reserve(4 + L); for (int i = 0; i < 4; i++) o.push_back((uint8_t)(L >> (8 * i))); o.insert(o.end(), p + off, p + n); for (size_t i = 0; i < pl; i++) o.push_back(padn[1 + i]);
    } else o.assign(p, p + n);
    enc.apply(o.data(), o.size()); return loWrite(o.data(), o.size());
  }
  bool readFull(uint8_t *p, size_t n, uint32_t t) override {
    if (!sc.padded) return stream(p, n, t);
    while (rx.size() - rxo < n) {
      if (rxo == rx.size()) { rx.clear(); rxo = 0; }
      uint8_t h[4]; if (!stream(h, 4, t)) return false;
      size_t L = h[0] | (h[1] << 8) | (h[2] << 16) | ((size_t)h[3] << 24); if (L > (16u << 20)) return false;
      std::vector<uint8_t> pl(L); if (L && !stream(pl.data(), L, t)) return false;
      size_t m = L & ~(size_t)3; size_t w = m / 4;
      if (w < 0x7f) rx.push_back((uint8_t)w); else { rx.push_back(0x7f); rx.push_back(w & 255); rx.push_back((w >> 8) & 255); rx.push_back((w >> 16) & 255); }
      rx.insert(rx.end(), pl.begin(), pl.begin() + m);
    }
    memcpy(p, rx.data() + rxo, n); rxo += n; return true;
  }
  void close() override { if (lo) lo->close(); }
  bool alive() override { return lo && lo->alive(); }
  bool waitReadable(uint32_t ms) override { if (rxo < rx.size() || rawo < raw.size()) return true; return lo && lo->waitReadable(ms); }
};

// پینگ واقعی: req_pq_multi بدون رمز روی DC → ms (یا -1)
static int hk_pq_ping(Conn &c, uint32_t timeoutMs) {
  uint32_t t0 = hal_millis();
  uint8_t m[8 + 8 + 4 + 20]; memset(m, 0, sizeof m); uint8_t nonce[16]; hal_random(nonce, 16);
  uint64_t mid = ((uint64_t)hal_unix() << 32) | 4; memcpy(m + 8, &mid, 8); uint32_t len = 20, ctor = 0xbe7e8ef1; memcpy(m + 16, &len, 4); memcpy(m + 20, &ctor, 4); memcpy(m + 24, nonce, 16);
  uint8_t f[1 + sizeof m]; f[0] = (uint8_t)(sizeof m / 4); memcpy(f + 1, m, sizeof m);
  uint8_t ef = 0xef; if (!c.writeAll(&ef, 1) || !c.writeAll(f, sizeof f)) return -1;
  uint8_t h; if (!c.readFull(&h, 1, timeoutMs)) return -1;
  size_t w = h; if (h == 0x7f) { uint8_t x[3]; if (!c.readFull(x, 3, timeoutMs)) return -1; w = x[0] | (x[1] << 8) | (x[2] << 16); }
  if (w < 10 || w > 4096) return -1; std::vector<uint8_t> r(w * 4); if (!c.readFull(r.data(), r.size(), timeoutMs)) return -1;
  uint32_t rc; memcpy(&rc, r.data() + 20, 4);
  if (rc != 0x05162463 || memcmp(r.data() + 24, nonce, 16) != 0) return -1;
  int ms = (int)(hal_millis() - t0); return ms < 1 ? 1 : ms;
}
