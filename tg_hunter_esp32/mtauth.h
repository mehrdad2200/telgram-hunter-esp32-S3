// mtauth.h — ساخت auth_key تازه (DH) روی یک اتصال TCP خام؛ برای ورود ربات (کلید جدا از نشست کاربر)
#pragma once
#include "mtproto.h"
#include "rsa_keys.h"
#include <vector>
#include <algorithm>
#if defined(ARDUINO)
  #include "mbedtls/bignum.h"
#else
  #include <openssl/bn.h>
#endif

// out = (b ^ e) mod m ؛ همه big-endian؛ خروجی mn بایت (چپ‌پر)
static bool hk_modexp(const uint8_t *b, size_t bn, const uint8_t *e, size_t en, const uint8_t *m, size_t mn, uint8_t *out) {
#if defined(ARDUINO)
  mbedtls_mpi B, E, M, R; mbedtls_mpi_init(&B); mbedtls_mpi_init(&E); mbedtls_mpi_init(&M); mbedtls_mpi_init(&R);
  bool ok = mbedtls_mpi_read_binary(&B, b, bn) == 0 && mbedtls_mpi_read_binary(&E, e, en) == 0 && mbedtls_mpi_read_binary(&M, m, mn) == 0 &&
            mbedtls_mpi_exp_mod(&R, &B, &E, &M, nullptr) == 0 && mbedtls_mpi_write_binary(&R, out, mn) == 0;
  mbedtls_mpi_free(&B); mbedtls_mpi_free(&E); mbedtls_mpi_free(&M); mbedtls_mpi_free(&R); return ok;
#else
  BN_CTX *x = BN_CTX_new(); BIGNUM *B = BN_bin2bn(b, bn, nullptr), *E = BN_bin2bn(e, en, nullptr), *M = BN_bin2bn(m, mn, nullptr), *R = BN_new();
  bool ok = BN_mod_exp(R, B, E, M, x) == 1 && BN_bn2binpad(R, out, (int)mn) == (int)mn;
  BN_free(B); BN_free(E); BN_free(M); BN_free(R); BN_CTX_free(x); return ok;
#endif
}

// ── تجزیه‌ی pq (≤ ۶۴ بیت) با Pollard-rho ──
static uint64_t hk_mulmod(uint64_t a, uint64_t b, uint64_t m) {
  uint64_t r = 0; a %= m;
  while (b) { if (b & 1) r = (r >= m - a) ? r - (m - a) : r + a; a = (a >= m - a) ? a - (m - a) : a + a; b >>= 1; }
  return r;
}
static uint64_t hk_gcd(uint64_t a, uint64_t b) { while (b) { uint64_t t = a % b; a = b; b = t; } return a; }
static bool hk_factor(uint64_t n, uint64_t &p, uint64_t &q) {
  if (n < 4) return false;
  if ((n & 1) == 0) { p = 2; q = n / 2; return true; }
  for (uint64_t c = 1; c < 60; c++) {
    auto f = [&](uint64_t v) { uint64_t r = hk_mulmod(v, v, n); return r >= n - c ? r - (n - c) : r + c; };
    uint64_t x = 2 + c, y = x, d = 1;
    while (d == 1) {
      uint64_t sx = x, sy = y, prod = 1;
      for (int i = 0; i < 100; i++) { x = f(x); y = f(f(y)); uint64_t df = x > y ? x - y : y - x; if (df == 0) { prod = 0; break; } prod = hk_mulmod(prod, df, n); }
      d = hk_gcd(prod, n);
      if (d == n || prod == 0) { x = sx; y = sy; d = 1; for (int i = 0; i < 100 && d == 1; i++) { x = f(x); y = f(f(y)); d = hk_gcd(x > y ? x - y : y - x, n); } if (d == n || d == 0) break; }
    }
    if (d > 1 && d < n) { p = d; q = n / d; if (p > q) std::swap(p, q); return true; }
  }
  return false;
}

static void hk_sha1(std::initializer_list<std::pair<const uint8_t *, size_t>> parts, uint8_t out[20]) { Sha1 h; for (auto &p : parts) h.add(p.first, p.second); h.done(out); }
static void be_bytes(uint64_t v, std::vector<uint8_t> &o) { o.clear(); bool st = false; for (int i = 7; i >= 0; i--) { uint8_t b = (v >> (8 * i)) & 255; if (b || st) { o.push_back(b); st = true; } } }

static bool un_send(Conn &c, const std::vector<uint8_t> &body) {
  static uint64_t last = 0; uint64_t mid = ((uint64_t)hal_unix() << 32) | (((uint64_t)(hal_millis() % 1000) * 4294967ull) & ~3ull); if (mid <= last) mid = last + 4; last = mid;
  std::vector<uint8_t> m(20 + body.size(), 0); memcpy(&m[8], &mid, 8); uint32_t l = (uint32_t)body.size(); memcpy(&m[16], &l, 4); memcpy(&m[20], body.data(), body.size());
  size_t w = m.size() / 4; std::vector<uint8_t> f; if (w < 0x7f) f.push_back((uint8_t)w); else { f.push_back(0x7f); f.push_back(w & 255); f.push_back((w >> 8) & 255); f.push_back((w >> 16) & 255); }
  f.insert(f.end(), m.begin(), m.end()); return c.writeAll(f.data(), f.size());
}
static bool un_recv(Conn &c, std::vector<uint8_t> &body, uint32_t tmo) {
  uint8_t h; if (!c.readFull(&h, 1, tmo)) return false; size_t w = h; if (h == 0x7f) { uint8_t b[3]; if (!c.readFull(b, 3, tmo)) return false; w = b[0] | (b[1] << 8) | (b[2] << 16); }
  if (w < 6 || w > 4096) return false; std::vector<uint8_t> m(w * 4); if (!c.readFull(m.data(), m.size(), tmo)) return false;
  uint32_t l; memcpy(&l, &m[16], 4); if (20 + (size_t)l > m.size()) return false; body.assign(m.begin() + 20, m.begin() + 20 + l); return true;
}
static void tl_bytes(std::vector<uint8_t> &v, const uint8_t *d, size_t n) { Buf b; w_str(b, d, n); v.insert(v.end(), b.p, b.p + b.n); }
static void tl_u32(std::vector<uint8_t> &v, uint32_t x) { v.insert(v.end(), (uint8_t *)&x, (uint8_t *)&x + 4); }
static void tl_i64(std::vector<uint8_t> &v, int64_t x) { v.insert(v.end(), (uint8_t *)&x, (uint8_t *)&x + 8); }
static void tl_raw(std::vector<uint8_t> &v, const uint8_t *d, size_t n) { v.insert(v.end(), d, d + n); }

// ساخت کلید جدید. پیش‌شرط: ۰xef مربوط به abridged قبلاً توسط لایه‌ی بالا (یا همین تابع) فرستاده نشده؛ این تابع خودش می‌فرستد.
static bool hk_make_authkey(Conn &c, uint8_t key[256], uint64_t &salt, int64_t &timeOffset, char *err, size_t en) {
  auto fail = [&](const char *m) { snprintf(err, en, "%s", m); return false; };
  uint8_t ef = 0xef; if (!c.writeAll(&ef, 1)) return fail("write");
  uint8_t nonce[16], snonce[16], newn[32]; hal_random(nonce, 16);
  std::vector<uint8_t> q, a; tl_u32(q, 0xbe7e8ef1); tl_raw(q, nonce, 16);
  if (!un_send(c, q) || !un_recv(c, a, 15000)) return fail("step1 io");
  TLR r(a.data(), a.size()); if (r.u32() != 0x05162463) return fail("step1 bad reply");
  if (r.left() < 32 || memcmp(r.p, nonce, 16) != 0) return fail("step1 nonce"); memcpy(snonce, r.p + 16, 16); r.skip(32);
  const uint8_t *pqd; uint32_t pqn; if (!r.str(pqd, pqn) || pqn == 0 || pqn > 8) return fail("pq size");
  uint64_t pq = 0; for (uint32_t i = 0; i < pqn; i++) pq = (pq << 8) | pqd[i];
  if (r.u32() != TL_VECTOR) return fail("fp vec"); uint32_t nf = r.u32(); std::vector<int64_t> fps; for (uint32_t i = 0; i < nf && i < 16; i++) fps.push_back(r.i64());
  if (!r.ok) return fail("resPQ parse");
  const HkRsaKey *rk = nullptr; for (int64_t f : fps) for (int i = 0; i < HK_RSA_N; i++) if (HK_RSA[i].fp == f) { rk = &HK_RSA[i]; break; }
  if (!rk) return fail("no known RSA key");
  uint64_t p, qq; if (!hk_factor(pq, p, qq)) return fail("factor failed");
  hal_random(newn, 32);
  std::vector<uint8_t> pb, qb, pqb; be_bytes(p, pb); be_bytes(qq, qb); be_bytes(pq, pqb);
  std::vector<uint8_t> inner; tl_u32(inner, 0x83c95aec); tl_bytes(inner, pqb.data(), pqb.size()); tl_bytes(inner, pb.data(), pb.size()); tl_bytes(inner, qb.data(), qb.size());
  tl_raw(inner, nonce, 16); tl_raw(inner, snonce, 16); tl_raw(inner, newn, 32);
  if (inner.size() > 144) return fail("inner too long");
  uint8_t blk[255]; { uint8_t h[20]; hk_sha1({{inner.data(), inner.size()}}, h); memcpy(blk, h, 20); } memcpy(blk + 20, inner.data(), inner.size()); hal_random(blk + 20 + inner.size(), 255 - 20 - inner.size());
  uint8_t enc[256], e3[3] = {1, 0, 1}; if (!hk_modexp(blk, 255, e3, 3, rk->n, 256, enc)) return fail("rsa");
  q.clear(); tl_u32(q, 0xd712e4be); tl_raw(q, nonce, 16); tl_raw(q, snonce, 16); tl_bytes(q, pb.data(), pb.size()); tl_bytes(q, qb.data(), qb.size()); tl_i64(q, rk->fp); tl_bytes(q, enc, 256);
  if (!un_send(c, q) || !un_recv(c, a, 20000)) return fail("step2 io");
  TLR r2(a.data(), a.size()); uint32_t ct = r2.u32(); if (ct != 0xd0e8075c) return fail("step2 not ok");
  if (r2.left() < 32 || memcmp(r2.p, nonce, 16) || memcmp(r2.p + 16, snonce, 16)) return fail("step2 nonce"); r2.skip(32);
  const uint8_t *ea; uint32_t en2; if (!r2.str(ea, en2) || en2 % 16 || en2 < 64) return fail("step2 answer");
  uint8_t tk[32], tiv[32]; { uint8_t h1[20], h2[20], h3[20];
    hk_sha1({{newn, 32}, {snonce, 16}}, h1); hk_sha1({{snonce, 16}, {newn, 32}}, h2); hk_sha1({{newn, 32}, {newn, 32}}, h3);
    memcpy(tk, h1, 20); memcpy(tk + 20, h2, 12); memcpy(tiv, h2 + 12, 8); memcpy(tiv + 8, h3, 20); memcpy(tiv + 28, newn, 4); }
  std::vector<uint8_t> pl(ea, ea + en2); { AesCtx ac; ac.setDec(tk); mt_ige(ac, false, tiv, pl.data(), pl.size()); }
  TLR r3(pl.data() + 20, pl.size() - 20); if (r3.u32() != 0xb5890dba) return fail("step3 bad inner");
  if (r3.left() < 32 || memcmp(r3.p, nonce, 16) || memcmp(r3.p + 16, snonce, 16)) return fail("step3 nonce"); r3.skip(32);
  int32_t g = (int32_t)r3.u32(); const uint8_t *pd, *gad; uint32_t pn, gan; if (!r3.str(pd, pn) || !r3.str(gad, gan)) return fail("step3 parse"); int32_t stime = (int32_t)r3.u32();
  if (!r3.ok || pn != 256 || gan > 256 || gan == 0 || g < 2 || g > 7) return fail("dh params");
  { size_t il = (size_t)(r3.p - (pl.data() + 20)); uint8_t h[20]; hk_sha1({{pl.data() + 20, il}}, h); if (memcmp(h, pl.data(), 20) != 0) return fail("answer hash mismatch"); }
  uint8_t ga[256] = {0}; memcpy(ga + 256 - gan, gad, gan);
  { bool nz = false; for (int i = 0; i < 8; i++) if (ga[i]) nz = true; if (!nz) return fail("g_a small"); if (memcmp(ga, pd, 256) >= 0) return fail("g_a >= p"); }
  uint8_t b[256], gb[256], gbytes[1] = {(uint8_t)g}; hal_random(b, 256);
  if (!hk_modexp(gbytes, 1, b, 256, pd, 256, gb) || !hk_modexp(ga, 256, b, 256, pd, 256, key)) return fail("dh modexp");
  { bool nz = false; for (int i = 0; i < 8; i++) if (gb[i]) nz = true; if (!nz) return fail("g_b small"); }
  size_t gl = 0; while (gl < 255 && gb[gl] == 0) gl++;
  std::vector<uint8_t> ci; tl_u32(ci, 0x6643b654); tl_raw(ci, nonce, 16); tl_raw(ci, snonce, 16); tl_i64(ci, 0); tl_bytes(ci, gb + gl, 256 - gl);
  std::vector<uint8_t> cd(20); { uint8_t h[20]; hk_sha1({{ci.data(), ci.size()}}, h); memcpy(cd.data(), h, 20); } cd.insert(cd.end(), ci.begin(), ci.end());
  while (cd.size() % 16) cd.push_back(0);
  { AesCtx ac; ac.setEnc(tk); mt_ige(ac, true, tiv, cd.data(), cd.size()); }
  q.clear(); tl_u32(q, 0xf5045f1f); tl_raw(q, nonce, 16); tl_raw(q, snonce, 16); tl_bytes(q, cd.data(), cd.size());
  if (!un_send(c, q) || !un_recv(c, a, 20000)) return fail("step4 io");
  TLR r4(a.data(), a.size()); if (r4.u32() != 0x3bcbf734) return fail("dh_gen not ok");
  if (r4.left() < 48 || memcmp(r4.p, nonce, 16) || memcmp(r4.p + 16, snonce, 16)) return fail("step4 nonce");
  uint8_t aux[20]; hk_sha1({{key, 256}}, aux);
  { uint8_t one = 1, h[20]; hk_sha1({{newn, 32}, {&one, 1}, {aux, 8}}, h); if (memcmp(h + 4, r4.p + 32, 16) != 0) return fail("new_nonce_hash1 mismatch"); }
  uint64_t sl = 0, nl = 0; memcpy(&sl, snonce, 8); memcpy(&nl, newn, 8); salt = nl ^ sl; timeOffset = (int64_t)stime - hal_unix();
  return true;
}
