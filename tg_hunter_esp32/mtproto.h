// mtproto.h — کلاینت سبک MTProto 2.0 (ترنسپورت abridged) با auth_key آماده؛ بدون ساخت کلید و بدون لاگین
#pragma once
#include "portable.h"
#include "tl.h"
#include "inflate.h"

struct Conn {                       // کانال TCP (مستقیم یا از راه SOCKS5)
  virtual bool readFull(uint8_t *p, size_t n, uint32_t timeout_ms) = 0;
  virtual bool writeAll(const uint8_t *p, size_t n) = 0;
  virtual void close() = 0;
  virtual bool alive() { return true; }
  virtual bool waitReadable(uint32_t ms) { (void)ms; return true; }     // true = داده آماده (یا اتصال بسته شده)
  virtual ~Conn() {}
};

struct RpcResult {
  bool ok = false;                  // نتیجه‌ی معمولی رسید
  int code = 0;                     // کد rpc_error (۰ = بدون خطا)
  char err[80] = {0};
  int flood = 0;                    // FLOOD_WAIT_x → x
  const uint8_t *d = nullptr; size_t n = 0;     // بدنه‌ی شیء TL (از ctor) — تا call بعدی معتبر است
};

static void mt_ige(AesCtx &a, bool encrypt, const uint8_t iv[32], uint8_t *buf, size_t n) {
  uint8_t pc[16], pp[16], t[16], blk[16];
  memcpy(pc, iv, 16); memcpy(pp, iv + 16, 16);
  for (size_t o = 0; o + 16 <= n; o += 16) {
    memcpy(blk, buf + o, 16);
    if (encrypt) {
      for (int i = 0; i < 16; i++) t[i] = blk[i] ^ pc[i];
      a.enc(t, t);
      for (int i = 0; i < 16; i++) t[i] ^= pp[i];
      memcpy(buf + o, t, 16); memcpy(pp, blk, 16); memcpy(pc, t, 16);
    } else {
      for (int i = 0; i < 16; i++) t[i] = blk[i] ^ pp[i];
      a.dec(t, t);
      for (int i = 0; i < 16; i++) t[i] ^= pc[i];
      memcpy(buf + o, t, 16); memcpy(pc, blk, 16); memcpy(pp, t, 16);
    }
  }
}
static void mt_kdf(const uint8_t *key, const uint8_t *msgKey, int x, uint8_t ak[32], uint8_t iv[32]) {
  uint8_t a[32], b[32];
  { Sha256 h; h.add(msgKey, 16); h.add(key + x, 36); h.done(a); }
  { Sha256 h; h.add(key + 40 + x, 36); h.add(msgKey, 16); h.done(b); }
  memcpy(ak, a, 8); memcpy(ak + 8, b + 8, 16); memcpy(ak + 24, a + 24, 8);
  memcpy(iv, b, 8); memcpy(iv + 8, a + 8, 16); memcpy(iv + 24, b + 24, 8);
}

class MtClient {
 public:
  uint8_t key[256]; uint8_t keyId[8];
  int apiId = 0; const char *deviceModel = "ESP32", *sysVer = "1.0", *appVer = "1.0", *lang = "en";
  size_t maxFrame = 48 * 1024, maxInflate = 96 * 1024;
  int64_t timeOffset = 0;
  void (*logf)(const char *) = nullptr;
  int lastTransportErr = 0;
  bool tooBig = false;                              // فریم از maxFrame بزرگ‌تر بود (برای کوچک‌کردن صفحه)

  void setKey(const uint8_t k[256]) { memcpy(key, k, 256); Sha1 s; s.add(k, 256); uint8_t h[20]; s.done(h); memcpy(keyId, h + 12, 8); }
  bool wantUpdates = false;                         // ربات: به‌روزرسانی‌ها (updates) دریافت شود
  void (*onUpdate)(void *, const uint8_t *, size_t) = nullptr; void *ctx = nullptr;
  void setSalt(uint64_t s) { salt = s; }
  bool begin(Conn *conn, bool sendTag = true) {
    c = conn; hal_random((uint8_t *)&session, 8); seq = 0; inited = false; nAck = 0; lastMsgId = 0; lastTransportErr = 0;
    if (!sendTag) return true;
    uint8_t b = 0xef; return c->writeAll(&b, 1);
  }
  // ۱ = یک فریم پردازش شد، ۰ = بیکار (چیزی نیامد)، -۱ = اتصال قطع/خراب
  int pump(uint32_t ms) {
    if (!c) return -1;
    if (nAck) flushAcks();
    if (!c->waitReadable(ms)) return c->alive() ? 0 : -1;
    RpcResult r; int ok = recvOne(r, 8000, 25000) ? 1 : -1;
    if (rx.cap > 4096) rx.release(); if (inf.cap > 4096) inf.release(); if (tx.cap > 4096) tx.release();   // ربات دائماً روشن است؛ رم را نگه ندارد
    return ok;
  }
  bool sendPing() { Buf b; int64_t id; hal_random((uint8_t *)&id, 8); w_u32(b, C_PING_DELAY); w_i64(b, id); w_i32(b, 75); return sendMsg(b.p, b.n, true, nullptr); }
  void end() { if (c) { flushAcks(); c->close(); } c = nullptr; }

  // یک درخواست (بدنه‌ی TL کامل). نتیجه در res.
  bool call(const uint8_t *q, size_t qlen, RpcResult &res, uint32_t timeout_ms = 40000) {
    tooBig = false;
    for (int attempt = 0; attempt < 6; attempt++) {
      Buf body;
      if (!inited) {
        w_u32(body, C_INVOKE_LAYER); w_i32(body, TL_LAYER);
        w_u32(body, C_INIT_CONN); w_u32(body, 0); w_i32(body, apiId);
        w_str(body, deviceModel); w_str(body, sysVer); w_str(body, appVer); w_str(body, lang); w_str(body, ""); w_str(body, lang);
      }
      if (!wantUpdates) w_u32(body, C_INVOKE_NOUPD);
      body.add(q, qlen);
      if (body.bad) return false;
      flushAcks();
      uint64_t rid;
      if (!sendMsg(body.p, body.n, true, &rid)) return false;
      pending = rid; resend = false; got = false; res = RpcResult();
      uint32_t t0 = hal_millis();
      while (!got && !resend) {
        uint32_t el = hal_millis() - t0; if (el >= timeout_ms) return false;
        int r = recvOne(res, timeout_ms - el);
        if (r <= 0) return false;
      }
      if (got) { if (res.ok) inited = true; return true; }
    }
    return false;
  }

 private:
  Conn *c = nullptr;
  uint64_t session = 0, salt = 0, lastMsgId = 0, pending = 0; uint32_t seq = 0;
  bool inited = false, resend = false, got = false;
  uint64_t acks[32]; int nAck = 0;
  Buf rx, inf, tx;

  void lg(const char *m) { if (logf) logf(m); }
  uint64_t newMsgId() {
    uint64_t secs = (uint64_t)(hal_unix() + timeOffset);
    uint64_t id = (secs << 32) | (((uint64_t)(hal_millis() % 1000) * 4294967ull) & ~3ull);
    if (id <= lastMsgId) id = lastMsgId + 4;
    lastMsgId = id; return id;
  }
  bool sendMsg(const uint8_t *body, size_t blen, bool content, uint64_t *idOut) {
    uint64_t mid = newMsgId(); if (idOut) *idOut = mid;
    uint32_t sn = content ? (seq * 2 + 1) : (seq * 2); if (content) seq++;
    size_t inner = 32 + blen;
    size_t pad = 12 + ((16 - ((inner + 12) % 16)) % 16);
    size_t total = inner + pad;
    tx.clear(); tx.reserve(8 + 16 + total + 4);
    tx.n = 4;                                                       // جا برای سرفریم abridged (بعداً جابه‌جا می‌شود)
    tx.add(keyId, 8);
    size_t mkAt = tx.n; uint8_t z16[16] = {0}; tx.add(z16, 16);
    size_t dAt = tx.n;
    w_i64(tx, (int64_t)salt); w_i64(tx, (int64_t)session); w_i64(tx, (int64_t)mid); w_u32(tx, sn); w_u32(tx, (uint32_t)blen);
    tx.add(body, blen);
    uint8_t padb[64]; hal_random(padb, sizeof(padb)); tx.add(padb, pad);      // pad ≤ 27
    if (tx.bad) return false;
    uint8_t big[32]; { Sha256 h; h.add(key + 88, 32); h.add(tx.p + dAt, total); h.done(big); }
    memcpy(tx.p + mkAt, big + 8, 16);
    uint8_t ak[32], iv[32]; mt_kdf(key, big + 8, 0, ak, iv);
    AesCtx a; a.setEnc(ak); mt_ige(a, true, iv, tx.p + dAt, total);
    size_t words = (8 + 16 + total) / 4;
    uint8_t *start; size_t len;
    if (words < 0x7f) { start = tx.p + 3; start[0] = (uint8_t)words; len = 1 + words * 4; }
    else { start = tx.p; start[0] = 0x7f; start[1] = words & 255; start[2] = (words >> 8) & 255; start[3] = (words >> 16) & 255; len = 4 + words * 4; }
    return c->writeAll(start, len);
  }
  void flushAcks() {
    if (!nAck || !c) return;
    Buf b; w_u32(b, C_MSGS_ACK); w_u32(b, TL_VECTOR); w_u32(b, nAck);
    for (int i = 0; i < nAck; i++) w_i64(b, (int64_t)acks[i]);
    nAck = 0; sendMsg(b.p, b.n, false, nullptr);
  }
  // یک فریم را می‌خواند و پردازش می‌کند. ۱ = موفق، ۰ = خطا/تایم‌اوت
  int recvOne(RpcResult &res, uint32_t tmo, uint32_t btmo = 0) {
    if (!btmo) btmo = tmo;
    uint8_t h; if (!c->readFull(&h, 1, tmo)) return 0;
    size_t words = h;
    if (h == 0x7f) { uint8_t b[3]; if (!c->readFull(b, 3, btmo)) return 0; words = b[0] | (b[1] << 8) | (b[2] << 16); }
    size_t len = words * 4;
    if (len > maxFrame) { tooBig = true; lg("frame too large — shrinking page"); return 0; }
    rx.clear(); if (!rx.reserve(len + 16)) return 0;
    if (!c->readFull(rx.p, len, btmo)) return 0;
    if (len == 4) { int32_t e; memcpy(&e, rx.p, 4); lastTransportErr = e; lg("transport error"); return 0; }
    if (len < 24 + 32 || ((len - 24) & 15)) return 0;
    if (memcmp(rx.p, keyId, 8) != 0) return 0;
    uint8_t *mk = rx.p + 8, *dp = rx.p + 24; size_t dn = len - 24;
    uint8_t ak[32], iv[32]; mt_kdf(key, mk, 8, ak, iv);
    AesCtx a; a.setDec(ak); mt_ige(a, false, iv, dp, dn);
    uint8_t big[32]; { Sha256 sh; sh.add(key + 96, 32); sh.add(dp, dn); sh.done(big); }
    if (memcmp(big + 8, mk, 16) != 0) { lg("bad msg_key"); return 0; }
    uint64_t sess, mid; uint32_t sn, bl;
    memcpy(&sess, dp + 8, 8); memcpy(&mid, dp + 16, 8); memcpy(&sn, dp + 24, 4); memcpy(&bl, dp + 28, 4);
    if (sess != session || bl > dn - 32) { lg("bad session/len"); return 0; }
    handle(dp + 32, bl, mid, (sn & 1) != 0, res);
    return 1;
  }
  void addAck(uint64_t id) { if (nAck >= 32) flushAcks(); acks[nAck++] = id; }
  void handle(const uint8_t *b, size_t n, uint64_t mid, bool content, RpcResult &res) {
    if (n < 4) return;
    if (content) addAck(mid);
    TLR r(b, n); uint32_t ct = r.u32();
    switch (ct) {
      case C_CONTAINER: {
        uint32_t cnt = r.u32();
        for (uint32_t i = 0; i < cnt && r.ok; i++) {
          uint64_t id = (uint64_t)r.i64(); uint32_t sn = r.u32(), bl = r.u32();
          if (!r.ok || bl > r.left()) break;
          handle(r.p, bl, id, (sn & 1) != 0, res); r.skip(bl);
        }
        break;
      }
      case C_RPC_RESULT: {
        uint64_t req = (uint64_t)r.i64(); if (!r.ok) return;
        if (req != pending) return;
        const uint8_t *d = r.p; size_t dn = r.left();
        uint32_t rc = 0; if (dn >= 4) memcpy(&rc, d, 4);
        if (rc == C_GZIP) {
          TLR g(d + 4, dn - 4); const uint8_t *z; uint32_t zn;
          if (!g.str(z, zn)) { return; }
          inf.clear();
          if (!gunzip(z, zn, inf, maxInflate)) { lg("gunzip failed (response too big) — shrinking page"); res.code = -1; strcpy(res.err, "GUNZIP_FAIL"); got = true; return; }
          d = inf.p; dn = inf.n; if (dn >= 4) memcpy(&rc, d, 4);
        }
        if (rc == C_RPC_ERROR) {
          TLR e(d + 4, dn - 4); res.code = (int32_t)e.u32(); const uint8_t *m; uint32_t mn;
          if (e.str(m, mn)) { size_t k = mn < sizeof(res.err) - 1 ? mn : sizeof(res.err) - 1; memcpy(res.err, m, k); res.err[k] = 0; }
          const char *f = strstr(res.err, "FLOOD_WAIT_"); if (f) res.flood = atoi(f + 11);
          const char *f2 = strstr(res.err, "SLOWMODE_WAIT_"); if (f2) res.flood = atoi(f2 + 14);
        } else res.ok = true;
        res.d = d; res.n = dn; got = true;
        break;
      }
      case C_BAD_SALT: {
        uint64_t bad = (uint64_t)r.i64(); r.u32(); r.u32(); uint64_t ns = (uint64_t)r.i64();
        if (r.ok) { salt = ns; if (bad == pending) resend = true; }
        break;
      }
      case C_NEW_SESSION: { r.i64(); r.i64(); uint64_t ns = (uint64_t)r.i64(); if (r.ok) salt = ns; break; }
      case C_BAD_MSG: {
        uint64_t bad = (uint64_t)r.i64(); r.u32(); uint32_t code = r.u32();
        if (!r.ok || bad != pending) break;
        if (code == 16 || code == 17) { timeOffset = (int64_t)(mid >> 32) - hal_unix(); lastMsgId = 0; resend = true; }
        else if (code == 32 || code == 33) { seq += 64; resend = true; }
        else if (code == 64) { resend = true; }
        else { res.code = -2; snprintf(res.err, sizeof(res.err), "BAD_MSG_%u", (unsigned)code); got = true; }
        break;
      }
      case C_UPDATES: case C_UPDATES_COMBINED: case C_UPDATE_SHORT: case C_UPDATE_SHORT_MESSAGE: case C_UPDATE_SHORT_CHAT_MESSAGE:
        if (onUpdate) onUpdate(ctx, b, n);
        break;
      case C_GZIP: {
        if (!onUpdate) break;
        TLR g(b + 4, n - 4); const uint8_t *z; uint32_t zn; if (!g.str(z, zn)) break;
        Buf t; if (!gunzip(z, zn, t, maxInflate)) break;
        handle(t.p, t.n, mid, false, res); break;
      }
      default: break;
    }
  }
};
