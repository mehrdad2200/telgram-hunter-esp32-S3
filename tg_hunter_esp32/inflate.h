// inflate.h — gzip/deflate (برگرفته از الگوریتم puff؛ دامنه‌ی عمومی) برای بسته‌های gzip_packed تلگرام
#pragma once
#include "portable.h"

struct Inflater {
  const uint8_t *in; size_t inlen, incnt = 0; int bitbuf = 0, bitcnt = 0;
  Buf *out; size_t maxout; bool err = false;
  struct Huff { short count[16]; short symbol[288]; };

  int bits(int need) {
    long val = bitbuf;
    while (bitcnt < need) {
      if (incnt >= inlen) { err = true; return 0; }
      val |= (long)in[incnt++] << bitcnt; bitcnt += 8;
    }
    bitbuf = (int)(val >> need); bitcnt -= need;
    return (int)(val & ((1L << need) - 1));
  }
  void put(uint8_t b) { if (out->n >= maxout) { err = true; return; } if (!out->add8(b)) err = true; }
  int decode(const Huff &h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= 15; len++) {
      code |= bits(1); if (err) return -1;
      int count = h.count[len];
      if (code - count < first) return h.symbol[index + (code - first)];
      index += count; first += count; first <<= 1; code <<= 1;
    }
    return -1;
  }
  static int construct(Huff &h, const short *length, int n) {
    short offs[16];
    for (int l = 0; l <= 15; l++) h.count[l] = 0;
    for (int s = 0; s < n; s++) h.count[length[s]]++;
    if (h.count[0] == n) return 0;
    int left = 1;
    for (int l = 1; l <= 15; l++) { left <<= 1; left -= h.count[l]; if (left < 0) return left; }
    offs[1] = 0;
    for (int l = 1; l < 15; l++) offs[l + 1] = offs[l] + h.count[l];
    for (int s = 0; s < n; s++) if (length[s] != 0) h.symbol[offs[length[s]]++] = s;
    return left;
  }
  bool codes(const Huff &lc, const Huff &dc) {
    static const short lens[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
    static const short lext[29] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
    static const short dists[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
    static const short dext[30] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};
    for (;;) {
      int sym = decode(lc); if (err || sym < 0) return false;
      if (sym < 256) { put((uint8_t)sym); if (err) return false; }
      else if (sym == 256) return true;
      else {
        sym -= 257; if (sym >= 29) return false;
        int len = lens[sym] + bits(lext[sym]);
        int ds = decode(dc); if (err || ds < 0 || ds >= 30) return false;
        size_t dist = dists[ds] + bits(dext[ds]); if (err) return false;
        if (dist > out->n) return false;
        if (out->n + len > maxout) return false;
        if (!out->reserve(out->n + len)) return false;
        for (int i = 0; i < len; i++) { out->p[out->n] = out->p[out->n - dist]; out->n++; }
      }
    }
  }
  bool run() {
    int last;
    do {
      last = bits(1); int type = bits(2); if (err) return false;
      if (type == 0) {
        bitbuf = 0; bitcnt = 0;
        if (incnt + 4 > inlen) return false;
        unsigned len = in[incnt] | (in[incnt + 1] << 8);
        if (len != (unsigned)(~(in[incnt + 2] | (in[incnt + 3] << 8)) & 0xFFFF)) return false;
        incnt += 4;
        if (incnt + len > inlen || out->n + len > maxout) return false;
        if (!out->add(in + incnt, len)) return false;
        incnt += len;
      } else if (type == 1) {
        static Huff *dummy = nullptr; (void)dummy;
        Huff lc, dc; short lengths[288]; int s = 0;
        for (; s < 144; s++) lengths[s] = 8; for (; s < 256; s++) lengths[s] = 9; for (; s < 280; s++) lengths[s] = 7; for (; s < 288; s++) lengths[s] = 8;
        construct(lc, lengths, 288);
        for (s = 0; s < 30; s++) lengths[s] = 5;
        construct(dc, lengths, 30);
        if (!codes(lc, dc)) return false;
      } else if (type == 2) {
        static const short order[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
        short lengths[320]; Huff lc, dc;
        int nlen = bits(5) + 257, ndist = bits(5) + 1, ncode = bits(4) + 4; if (err) return false;
        if (nlen > 286 || ndist > 30) return false;
        int idx;
        for (idx = 0; idx < ncode; idx++) lengths[order[idx]] = bits(3);
        for (; idx < 19; idx++) lengths[order[idx]] = 0;
        if (construct(lc, lengths, 19) != 0) return false;
        idx = 0;
        while (idx < nlen + ndist) {
          int sym = decode(lc); if (err || sym < 0) return false;
          if (sym < 16) lengths[idx++] = sym;
          else {
            int len = 0, rep;
            if (sym == 16) { if (idx == 0) return false; len = lengths[idx - 1]; rep = 3 + bits(2); }
            else if (sym == 17) rep = 3 + bits(3); else rep = 11 + bits(7);
            if (err || idx + rep > nlen + ndist) return false;
            while (rep--) lengths[idx++] = len;
          }
        }
        if (lengths[256] == 0) return false;
        int e = construct(lc, lengths, nlen); if (e < 0 || (e > 0 && nlen - lc.count[0] != 1)) return false;
        e = construct(dc, lengths + nlen, ndist); if (e < 0 || (e > 0 && ndist - dc.count[0] != 1)) return false;
        if (!codes(lc, dc)) return false;
      } else return false;
    } while (!last);
    return !err;
  }
};

// gzip (سربرگ ۱۰ بایتی + deflate) → out. maxout سقف حجم خروجی.
static inline bool gunzip(const uint8_t *d, size_t n, Buf &out, size_t maxout) {
  if (n < 18 || d[0] != 0x1f || d[1] != 0x8b || d[2] != 8) return false;
  size_t pos = 10; uint8_t fl = d[3];
  if (fl & 4) { if (pos + 2 > n) return false; pos += 2 + (d[pos] | (d[pos + 1] << 8)); }
  if (fl & 8) { while (pos < n && d[pos]) pos++; pos++; }
  if (fl & 16) { while (pos < n && d[pos]) pos++; pos++; }
  if (fl & 2) pos += 2;
  if (pos >= n) return false;
  uint32_t isz = (uint32_t)d[n - 4] | ((uint32_t)d[n - 3] << 8) | ((uint32_t)d[n - 2] << 16) | ((uint32_t)d[n - 1] << 24);
  if (isz > maxout) return false;                                   // قبل از گرفتن حتی یک بایت حافظه رد می‌شود
  if (isz && !out.reserveExact(out.n + isz)) return false;          // یک‌بار و دقیق؛ بدون رشد دوبرابری و کپی
  Inflater z; z.in = d + pos; z.inlen = n - pos; z.out = &out; z.maxout = maxout;
  return z.run();
}
