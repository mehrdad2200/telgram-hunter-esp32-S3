// tl.h — نوشتن/خواندن TL و «پیمایشگر» عمومی ساختار (بر اساس جدول tl_schema.h)
#pragma once
#include "portable.h"
#include "tl_schema.h"
#include "tl_consts.h"

// ───────── نویسنده ─────────
static inline void w_u32(Buf &b, uint32_t v) { b.add(&v, 4); }               // little-endian (ESP32 و x86)
static inline void w_i32(Buf &b, int32_t v) { b.add(&v, 4); }
static inline void w_i64(Buf &b, int64_t v) { b.add(&v, 8); }
static inline void w_str(Buf &b, const uint8_t *d, size_t n) {
  size_t hdr;
  if (n < 254) { b.add8((uint8_t)n); hdr = 1; }
  else { b.add8(254); b.add8(n & 255); b.add8((n >> 8) & 255); b.add8((n >> 16) & 255); hdr = 4; }
  b.add(d, n);
  size_t pad = (4 - ((hdr + n) & 3)) & 3; for (size_t i = 0; i < pad; i++) b.add8(0);
}
static inline void w_str(Buf &b, const char *s) { w_str(b, (const uint8_t *)s, strlen(s)); }

// ───────── خواننده ─────────
struct TLR {
  const uint8_t *p, *e; bool ok = true;
  TLR(const uint8_t *d, size_t n) : p(d), e(d + n) {}
  size_t left() const { return e - p; }
  uint32_t u32() { if (left() < 4) { ok = false; return 0; } uint32_t v; memcpy(&v, p, 4); p += 4; return v; }
  int64_t i64() { if (left() < 8) { ok = false; return 0; } int64_t v; memcpy(&v, p, 8); p += 8; return v; }
  void skip(size_t n) { if (left() < n) { ok = false; p = e; } else p += n; }
  bool str(const uint8_t *&d, uint32_t &n) {
    if (left() < 1) { ok = false; return false; }
    uint32_t len = *p++, hdr = 1;
    if (len == 254) { if (left() < 3) { ok = false; return false; } len = p[0] | (p[1] << 8) | (p[2] << 16); p += 3; hdr = 4; }
    if (left() < len) { ok = false; return false; }
    d = p; n = len; p += len;
    size_t pad = (4 - ((hdr + len) & 3)) & 3; if (left() < pad) { p = e; } else p += pad;
    return true;
  }
};

// ───────── پیمایشگر عمومی ─────────
struct TLVal { int64_t i; const uint8_t *p; uint32_t n; };
struct TLSink {
  virtual void enter(uint32_t ctor) { (void)ctor; }
  virtual void leave(uint32_t ctor) { (void)ctor; }
  virtual void val(uint32_t ctor, uint8_t tag, const TLVal &v) { (void)ctor; (void)tag; (void)v; }
  virtual ~TLSink() {}
};

#define TL_VECTOR 0x1cb5c415u
static inline int tl_find(uint32_t c) {
  int lo = 0, hi = TL_N - 1;
  while (lo <= hi) { int m = (lo + hi) >> 1; uint32_t v = TL_CTOR[m]; if (v == c) return m; if (v < c) lo = m + 1; else hi = m - 1; }
  return -1;
}
static bool tl_obj(TLR &r, TLSink *s, int depth, uint32_t ctor);

static inline size_t tl_opsz(uint8_t op) {   // بایت‌های بعد از opcode
  if (op == 0x08) return 5;
  if (op >= 0x10 && op <= 0x2f) return ((op & 15) == 7) ? 5 : 1;
  return 1;
}
static bool tl_elem(TLR &r, TLSink *s, int depth, int kind, uint32_t bare) {
  switch (kind) {
    case 0: r.skip(4); break; case 1: case 2: r.skip(8); break; case 3: r.skip(16); break; case 4: r.skip(32); break;
    case 5: { const uint8_t *d; uint32_t n; r.str(d, n); break; }
    case 6: return tl_obj(r, s, depth + 1, r.u32());
    case 7: return tl_obj(r, s, depth + 1, bare);
  }
  return r.ok;
}
static bool tl_obj(TLR &r, TLSink *s, int depth, uint32_t ctor) {
  if (!r.ok || depth > 40) return false;
  if (ctor == 0x997275b5u || ctor == 0xbc799737u || ctor == 0x56730bccu) return true;   // boolTrue/boolFalse/null
  if (ctor == TL_VECTOR) { uint32_t n = r.u32(); if (!r.ok || n > 100000 || n > r.left()) return false; for (uint32_t i = 0; i < n; i++) if (!tl_obj(r, s, depth + 1, r.u32())) return false; return true; }
  int ix = tl_find(ctor);
  if (ix < 0) return false;
  const uint8_t *o = TL_OPS + TL_OFF[ix], *oe = TL_OPS + TL_OFF[ix + 1];
  uint32_t F[2] = {0, 0};
  if (s) s->enter(ctor);
  while (o < oe && r.ok) {
    uint8_t op = *o++; bool on = true;
    if (op & 0x80) { on = (F[(op >> 5) & 1] >> (op & 31)) & 1; op = *o++; }
    if (!on) { o += tl_opsz(op); continue; }
    if (op == 0x30 || op == 0x31) { uint32_t f = r.u32(); F[op & 1] = f; uint8_t tg = *o++; if (s && tg) { TLVal v{(int64_t)f, nullptr, 0}; s->val(ctor, tg, v); } continue; }
    if (op >= 0x10 && op <= 0x2f) {
      int kind = op & 15; bool hdr = op < 0x20; uint32_t bare = 0;
      if (kind == 7) { memcpy(&bare, o, 4); o += 4; }
      o++;                                                                  // tag
      if (hdr && r.u32() != TL_VECTOR) return false;
      uint32_t n = r.u32(); if (!r.ok || n > 200000 || n > r.left()) return false;
      for (uint32_t i = 0; i < n; i++) if (!tl_elem(r, s, depth, kind, bare)) return false;
      continue;
    }
    if (op == 0x08) { uint32_t bare; memcpy(&bare, o, 4); o += 5; if (!tl_obj(r, s, depth + 1, bare)) return false; continue; }
    uint8_t tg = *o++; TLVal v{0, nullptr, 0};
    switch (op) {
      case 0x01: v.i = (int32_t)r.u32(); break;
      case 0x02: v.i = r.i64(); break;
      case 0x03: r.skip(8); break;
      case 0x04: r.skip(16); break;
      case 0x05: r.skip(32); break;
      case 0x06: r.str(v.p, v.n); break;
      case 0x07: if (!tl_obj(r, s, depth + 1, r.u32())) return false; continue;
      case 0x09: r.skip(4); break;
      default: return false;
    }
    if (s && tg) s->val(ctor, tg, v);
  }
  if (s) s->leave(ctor);
  return r.ok;
}
// یک شیء کامل (boxed) را با ctor خوانده‌شده از ابتدای r پیمایش می‌کند
static inline bool tl_walk(const uint8_t *d, size_t n, TLSink *s, uint32_t *ctor_out = nullptr) {
  TLR r(d, n); uint32_t c = r.u32(); if (ctor_out) *ctor_out = c;
  return tl_obj(r, s, 0, c);
}
