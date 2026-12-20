// bot.h — ربات تلگرام روی MTProto (بدون Bot API): کلید جدا با DH، ورود با توکن، دریافت پیام، ارسال پاسخ
#pragma once
#include "mtproto.h"
#include "mtauth.h"
#include <map>
#include <string>
#include <vector>
typedef std::string BStr;

struct BotMsg { int64_t uid = 0; BStr text; };

struct BotUpdSink : TLSink {
  std::vector<BotMsg> msgs; std::map<int64_t, int64_t> hashes;
  int inMsg = 0; uint32_t flags = 0; int64_t uid = 0; bool haveUid = false; BStr text;
  bool inUser = false; int64_t uId = 0, uHash = 0;
  void enter(uint32_t c) override {
    if (c == C_MESSAGE || c == C_UPDATE_SHORT_MESSAGE) { inMsg++; flags = 0; uid = 0; haveUid = false; text.clear(); }
    else if (c == C_USER) { inUser = true; uId = 0; uHash = 0; }
  }
  void val(uint32_t c, uint8_t tag, const TLVal &v) override {
    if (c == C_USER && inUser) { if (tag == T_ID) uId = v.i; else if (tag == T_ACCESS_HASH) uHash = v.i; return; }
    if (c == C_MESSAGE || c == C_UPDATE_SHORT_MESSAGE) {
      if (tag == T_FLAGS) flags = (uint32_t)v.i; else if (tag == T_MESSAGE && v.p) text.assign((const char *)v.p, v.n);
      else if (tag == T_USER_ID && c == C_UPDATE_SHORT_MESSAGE) { uid = v.i; haveUid = true; }
    } else if (c == C_PEER_USER && tag == T_USER_ID && inMsg && !haveUid) { uid = v.i; haveUid = true; }
  }
  void leave(uint32_t c) override {
    if (c == C_USER) { if (uId && uHash) hashes[uId] = uHash; inUser = false; }
    else if ((c == C_MESSAGE || c == C_UPDATE_SHORT_MESSAGE) && inMsg) {
      inMsg--; if (!(flags & 2) && haveUid && !text.empty()) { BotMsg m; m.uid = uid; m.text = text; msgs.push_back(m); }
    }
  }
};

class BotClient {
 public:
  MtClient mt; Conn *tr = nullptr;
  std::vector<BotMsg> inbox; std::map<int64_t, int64_t> hashes;           // دسته‌ی دریافتی و access_hash کاربران
  uint8_t key[256]; bool haveKey = false, fresh = false; uint64_t salt = 0; int64_t toff = 0;
  void (*logf)(const char *) = nullptr; char err[100] = {0};

  BotClient() { mt.wantUpdates = true; mt.onUpdate = &BotClient::thunk; mt.ctx = this; mt.maxFrame = 96 * 1024; mt.maxInflate = 192 * 1024; }
  static void thunk(void *self, const uint8_t *d, size_t n) { ((BotClient *)self)->onUpd(d, n); }
  void onUpd(const uint8_t *d, size_t n) {
    BotUpdSink s; if (!tl_walk(d, n, &s)) { /* ناقص یا نوع ناشناخته؛ هرچه جمع شده را نگه می‌داریم */ }
    for (auto &kv : s.hashes) hashes[kv.first] = kv.second;
    for (auto &m : s.msgs) inbox.push_back(m);
  }
  // transport: اتصال آماده (TCP/پراکسی) که هنوز چیزی روی آن نوشته نشده
  bool open(Conn *transport, int apiId) {
    tr = transport; mt.apiId = apiId; mt.logf = logf;
    if (!haveKey) {
      if (!hk_make_authkey(*tr, key, salt, toff, err, sizeof err)) return false;
      haveKey = true; fresh = true;
      mt.setKey(key); mt.timeOffset = toff; mt.setSalt(salt); return mt.begin(tr, false);
    }
    mt.setKey(key); mt.timeOffset = toff; mt.setSalt(salt);
    return mt.begin(tr, true);
  }
  void close() { mt.end(); tr = nullptr; }
  bool login(const BStr &token, const BStr &apiHash, int apiId, BStr &e) {
    Buf q; w_u32(q, C_AUTH_BOT_LOGIN); w_u32(q, 0); w_i32(q, apiId); w_str(q, apiHash.c_str()); w_str(q, token.c_str());
    RpcResult r; if (!mt.call(q.p, q.n, r, 30000)) { e = "no reply"; return false; }
    if (!r.ok) { e = r.err[0] ? r.err : "login failed"; return false; }
    return true;
  }
  // پاسخ متنی؛ kb خالی = بدون کیبورد. هر سطر = چند دکمه
  bool sendText(int64_t uid, int64_t hash, const BStr &text, const std::vector<std::vector<BStr>> *kb = nullptr) {
    Buf q; int64_t rid; hal_random((uint8_t *)&rid, 8);
    bool hasKb = kb && !kb->empty();
    w_u32(q, C_SEND_MESSAGE); w_u32(q, 2 | (hasKb ? 4 : 0));
    w_u32(q, C_INPUT_PEER_USER); w_i64(q, uid); w_i64(q, hash);
    w_str(q, (const uint8_t *)text.data(), text.size()); w_i64(q, rid);
    if (hasKb) {
      w_u32(q, C_REPLY_KB); w_u32(q, 1 | 2);                           // resize + single_use: بسته می‌شود و با آیکن کیبورد باز می‌شود
      w_u32(q, TL_VECTOR); w_u32(q, (uint32_t)kb->size());
      for (auto &row : *kb) { w_u32(q, C_KB_ROW); w_u32(q, TL_VECTOR); w_u32(q, (uint32_t)row.size()); for (auto &b : row) { w_u32(q, C_KB_BTN); w_u32(q, 0); w_str(q, b.c_str()); w_u32(q, C_BTN_DEFAULT); } }
    }
    if (q.bad) return false;
    RpcResult r; if (!mt.call(q.p, q.n, r, 30000)) return false;
    if (!r.ok) { snprintf(err, sizeof err, "%s", r.err); return false; }
    return true;
  }
};
