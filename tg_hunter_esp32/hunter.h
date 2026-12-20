// hunter.h — پورت «حالت خودکار (صید و افزودن خودکار)» برنامه‌ی پایتون (move_adv.a_auto_cycle + music.a_music_scan "hunt")
#pragma once
#include <algorithm>
#include <stdarg.h>
#include <functional>
#include "mtproto.h"
#include "hunt_util.h"

enum Kind { K_TEXT, K_AUDIO, K_VOICE, K_VNOTE, K_GIF, K_STICKER, K_VIDEO, K_PHOTO, K_POLL, K_FILE, K_SERVICE, K_OTHER };
struct Peer { char type = 'C'; int64_t id = 0, hash = 0; Str name, user; };   // C=کانال/سوپرگروه H=گروه عادی U=کاربر S=پیام‌های ذخیره‌شده

#ifndef HK_BATCH
#define HK_BATCH 25     // تعداد کاندید در حافظه پیش از ارسال دسته‌ای
#endif
struct Msg {
  int32_t id = 0, date = 0; Kind kind = K_OTHER; DocInfo di;
  bool isDoc = false, isPhoto = false, voice = false, round = false, anim = false, sticker = false, audioAttr = false, videoAttr = false;
  bool service = false, empty = false, poll = false; int64_t mhash = 0; Str ref, mime;
};

static inline bool is_media_ctor(uint32_t c) { for (int i = 0; i < TL_MEDIA_N; i++) if (TL_MEDIA[i] == c) return true; return false; }

struct MsgSink : TLSink {
  std::vector<Msg> out; Msg cur; bool inMsg = false; int sp = 0, md = 0; uint32_t stk[48]; bool docOk = false, phOk = false;
  void enter(uint32_t c) override {
    if (sp < 48) stk[sp] = c; sp++;
    if (!inMsg) {
      if (c == C_MESSAGE || c == C_MESSAGE_SERVICE || c == C_MESSAGE_EMPTY) {
        inMsg = true; md = sp; cur = Msg(); docOk = phOk = false;
        cur.service = c == C_MESSAGE_SERVICE; cur.empty = c == C_MESSAGE_EMPTY;
      }
      return;
    }
    if (sp == md + 1 && is_media_ctor(c)) { cur.di.hasMedia = true; if (c == C_MEDIA_POLL) cur.poll = true; return; }
    if (sp == md + 2 && c == C_DOCUMENT && stk[sp - 2] == C_MEDIA_DOC && !cur.isDoc) { cur.isDoc = docOk = true; return; }
    if (sp == md + 2 && c == C_PHOTO && stk[sp - 2] == C_MEDIA_PHOTO && !cur.isPhoto) { cur.isPhoto = phOk = true; return; }
    if (sp == md + 3 && docOk && stk[sp - 2] == C_DOCUMENT) {
      if (c == C_DA_AUDIO) cur.audioAttr = true; else if (c == C_DA_VIDEO) cur.videoAttr = true;
      else if (c == C_DA_ANIMATED) cur.anim = true; else if (c == C_DA_STICKER) cur.sticker = true;
    }
  }
  void leave(uint32_t c) override {
    sp--;
    if (inMsg && sp == md - 1) {
      inMsg = false; Msg &m = cur; DocInfo &d = m.di;
      if (m.service) m.kind = K_SERVICE; else if (m.empty) m.kind = K_OTHER;
      else if (m.isDoc) m.kind = m.audioAttr ? (m.voice ? K_VOICE : K_AUDIO) : m.round ? K_VNOTE : (m.anim || m.mime == "image/gif") ? K_GIF : m.sticker ? K_STICKER : m.videoAttr ? K_VIDEO : K_FILE;
      else if (m.isPhoto) m.kind = K_PHOTO; else if (m.poll) m.kind = K_POLL;
      else m.kind = hk_strip(d.text).empty() ? K_OTHER : K_TEXT;
      if (m.isDoc) d.hasMedia = true;
      out.push_back(m);
    }
    (void)c;
  }
  void val(uint32_t c, uint8_t tag, const TLVal &v) override {
    if (!inMsg) return;
    if ((c == C_MESSAGE || c == C_MESSAGE_SERVICE || c == C_MESSAGE_EMPTY) && sp == md) {
      if (tag == T_ID) cur.id = (int32_t)v.i; else if (tag == T_DATE) cur.date = (int32_t)v.i; else if (tag == T_MESSAGE && c == C_MESSAGE) cur.di.text.assign((const char *)v.p, v.n);
      return;
    }
    if (c == C_DOCUMENT && docOk && sp == md + 2) {
      if (tag == T_ID) cur.di.docId = v.i; else if (tag == T_ACCESS_HASH) cur.mhash = v.i; else if (tag == T_FILE_REFERENCE) cur.ref.assign((const char *)v.p, v.n);
      else if (tag == T_SIZE) cur.di.size = v.i; else if (tag == T_MIME_TYPE) cur.mime.assign((const char *)v.p, v.n);
      return;
    }
    if (c == C_PHOTO && phOk && sp == md + 2) {
      if (tag == T_ID) cur.di.photoId = v.i; else if (tag == T_ACCESS_HASH) cur.mhash = v.i; else if (tag == T_FILE_REFERENCE) cur.ref.assign((const char *)v.p, v.n);
      return;
    }
    if (docOk && sp == md + 3) {
      if (c == C_DA_AUDIO) {
        if (tag == T_FLAGS) cur.voice = (v.i & 1024) != 0; else if (tag == T_TITLE) cur.di.title.assign((const char *)v.p, v.n);
        else if (tag == T_PERFORMER) cur.di.perf.assign((const char *)v.p, v.n); else if (tag == T_DURATION) cur.di.dur = (int)v.i;
      } else if (c == C_DA_FILENAME && tag == T_FILE_NAME) cur.di.fname.assign((const char *)v.p, v.n);
      else if (c == C_DA_VIDEO && tag == T_FLAGS) cur.round = (v.i & 1) != 0;
    }
  }
};

struct ResolveSink : TLSink {
  bool found = false; Peer p; int sp = 0; bool in = false;
  void enter(uint32_t c) override { sp++; if (!found && !in && (c == C_CHANNEL || c == C_CHAT)) { in = true; p = Peer(); p.type = c == C_CHANNEL ? 'C' : 'H'; } }
  void leave(uint32_t c) override { sp--; if (in && (c == C_CHANNEL || c == C_CHAT)) { in = false; found = true; } }
  void val(uint32_t c, uint8_t tag, const TLVal &v) override {
    if (!in || found) return;
    if (tag == T_ID) p.id = v.i; else if (tag == T_ACCESS_HASH) p.hash = v.i;
    else if (tag == T_TITLE) p.name.assign((const char *)v.p, v.n); else if (tag == T_USERNAME) p.user.assign((const char *)v.p, v.n);
    (void)c;
  }
};

struct DlgEnt { char type = 'C'; int64_t id = 0, hash = 0; Str name, user, kind; };
struct DialogSink : TLSink {          // chats[] از messages.dialogs
  std::vector<DlgEnt> out; DlgEnt cur; bool in = false; uint32_t ic = 0; bool skip = false;
  void enter(uint32_t c) override { if (!in && (c == C_CHANNEL || c == C_CHAT)) { in = true; ic = c; cur = DlgEnt(); cur.type = c == C_CHANNEL ? 'C' : 'H'; cur.kind = c == C_CHANNEL ? "channel" : "group"; skip = false; } }
  void leave(uint32_t c) override { if (in && c == ic) { in = false; if (!skip && cur.id && !cur.name.empty()) out.push_back(cur); } }
  void val(uint32_t c, uint8_t tag, const TLVal &v) override {
    if (!in || c != ic) return;
    if (tag == T_ID) cur.id = v.i; else if (tag == T_ACCESS_HASH) cur.hash = v.i;
    else if (tag == T_TITLE) cur.name.assign((const char *)v.p, v.n); else if (tag == T_USERNAME) cur.user.assign((const char *)v.p, v.n);
    else if (tag == T_FLAGS && c == C_CHANNEL) { cur.kind = (v.i & 256) ? "group" : (v.i & 32) ? "channel" : "other"; if (v.i & 4) skip = true; /* left */ }
    else if (tag == T_FLAGS && c == C_CHAT) { if (v.i & 4) skip = true; }
  }
};

// ذخیره‌گاه پایدار (در ESP32: LittleFS)
struct HStore {
  virtual size_t haveCount() = 0;
  virtual void haveScan(const uint32_t *sorted, size_t n, uint8_t *found) = 0;      // found[i]=1 اگر sorted[i] در فایل باشد
  virtual bool haveAppend(const uint32_t *h, size_t n) = 0;
  virtual void haveReset() = 0;
  virtual int64_t getI(const char *k, int64_t def) = 0;
  virtual void setI(const char *k, int64_t v) = 0;
  virtual ~HStore() {}
};

struct HCfg {
  std::vector<Peer> src; Peer dst; Str dstTag, dstTitle, tpl;
  int start = 1, per = 15, cap = 10, nextNum = 0, gapMs = 1500; bool kindsAll = false; CapOpts co;
};
struct HResult { int added = 0, found = 0, errors = 0; int64_t last = 0; bool fatal = false, indexIncomplete = false, ok = false; Str note; };

class Hunter {
 public:
  MtClient *mt; HStore *st; HCfg cfg;
  std::function<void()> onLinkFail;                 // اتصال برقرار شد ولی جواب نیامد → پراکسی فعلی را خراب علامت بزن
  std::function<bool()> connect;                   // اتصال (از راه SOCKS5) و mt->begin
  std::function<void(const char *)> log, status;
  std::function<void(const Str &src, const Str &title, int num)> onAdded;   // برای تاریخچه/آمار
  volatile bool *stop = nullptr;
  int pageSize = 20, lastLim = 20; int scanPagesPerRun = 300; int sendGapMs = 1500;
  uint64_t rndCounter = 0;

  void S(const char *f, ...) { if (!status) return; char b[160]; va_list a; va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a); status(b); }
  void L(const char *f, ...) { if (!log) return; char b[200]; va_list a; va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a); log(b); }
  bool stopped() { return stop && *stop; }
  void disconnect() { if (up) { mt->end(); up = false; } }

  bool rpc(Buf &q, RpcResult &r, Str &err, bool &fatal) {
    for (int tries = 0; tries < 4; tries++) {
      if (stopped()) { err = "stopped"; return false; }
      if (!up) { if (!connect || !connect()) { err = "connect failed"; return false; } up = true; S("waiting for Telegram…"); }
      if (!mt->call(q.p, q.n, r)) {
        if (mt->tooBig) { err = "TOO_BIG"; disconnect(); return false; }     // فریم نیمه‌خوانده؛ اتصال باید دوباره برقرار شود
        if (mt->lastTransportErr == -404) { err = "auth key rejected (-404)"; fatal = true; disconnect(); return false; }
        disconnect(); L("no reply, trying next proxy"); if (onLinkFail) onLinkFail(); continue;
      }
      if (r.code && r.flood > 0) {
        if (r.flood > 900) { err = r.err; return false; }
        L("FloodWait %ds", r.flood); sleepStop((r.flood + 1) * 1000); continue;
      }
      if (r.code) {
        err = r.err;
        if (r.code == 401 || r.code == 406 || strstr(r.err, "AUTH_KEY") || strstr(r.err, "SESSION_")) fatal = true;
        return false;
      }
      return true;
    }
    if (err.empty()) err = "network";
    return false;
  }
  void sleepStop(uint32_t ms) { while (ms && !stopped()) { uint32_t s = ms > 1000 ? 1000 : ms; hal_sleep_ms(s); ms -= s; } }

  static void wPeer(Buf &b, const Peer &p) {
    if (p.type == 'S') { w_u32(b, C_INPUT_PEER_SELF); return; }
    w_u32(b, p.type == 'C' ? C_INPUT_PEER_CHANNEL : p.type == 'H' ? C_INPUT_PEER_CHAT : C_INPUT_PEER_USER);
    w_i64(b, p.id); if (p.type != 'H') w_i64(b, p.hash);
  }
  // اگر پاسخ برای حافظه زیادی بزرگ بود (GUNZIP_FAIL / TOO_BIG)، تعداد پست‌های هر صفحه نصف می‌شود و دوباره تلاش می‌کند
  bool history(const Peer &p, int offset_id, int limit, int min_id, std::vector<Msg> &out, Str &err, bool &fatal) {
    RpcResult r;
    for (;;) {
      Buf q; w_u32(q, C_GET_HISTORY); wPeer(q, p); w_i32(q, offset_id); w_i32(q, 0); w_i32(q, 0); w_i32(q, limit); w_i32(q, 0); w_i32(q, min_id); w_i64(q, 0);
      if (rpc(q, r, err, fatal)) { lastLim = limit; break; }
      if ((err == "GUNZIP_FAIL" || err == "TOO_BIG") && limit > 1 && !stopped()) {
        limit = limit / 2; if (limit < 1) limit = 1; if (limit < pageSize) pageSize = limit;
        uint32_t hf, hm; hal_heap(hf, hm); L("reply too big for RAM → page size %d (free %uK, biggest block %uK)", limit, (unsigned)(hf / 1024), (unsigned)(hm / 1024)); err.clear(); continue;
      }
      return false;
    }
    uint32_t ct; MsgSink s; out.clear();
    if (r.n >= 4) memcpy(&ct, r.d, 4); else { err = "short reply"; return false; }
    if (ct == C_M_NOT_MODIFIED) return true;
    if (ct != C_M_MESSAGES && ct != C_M_MESSAGES_SLICE && ct != C_M_CHANNEL_MESSAGES) { char b[40]; snprintf(b, sizeof b, "unexpected reply %08x", (unsigned)ct); err = b; return false; }
    if (!tl_walk(r.d, r.n, &s)) { err = "parse error (schema mismatch?)"; return false; }
    out.swap(s.out); return true;
  }
  bool getDialogs(std::vector<DlgEnt> &out, Str &err, bool &fatal) {
    Buf q; w_u32(q, C_GET_DIALOGS); w_u32(q, 0); w_i32(q, 0); w_i32(q, 0); w_u32(q, C_INPUT_PEER_EMPTY); w_i32(q, 100); w_i64(q, 0);
    RpcResult r; if (!rpc(q, r, err, fatal)) return false;
    uint32_t ct; if (r.n >= 4) memcpy(&ct, r.d, 4); else { err = "short reply"; return false; }
    if (ct != C_M_DIALOGS && ct != C_M_DIALOGS_SLICE) { char b[40]; snprintf(b, sizeof b, "unexpected reply %08x", (unsigned)ct); err = b; return false; }
    DialogSink s; if (!tl_walk(r.d, r.n, &s)) { err = "parse error (schema mismatch?)"; return false; }
    out.swap(s.out); return true;
  }
  bool sendText(const Peer &p, const Str &text, Str &err, bool &fatal) {
    Buf q; int64_t rid; hal_random((uint8_t *)&rid, 8);
    w_u32(q, C_SEND_MESSAGE); w_u32(q, 2); wPeer(q, p); w_str(q, (const uint8_t *)text.data(), text.size()); w_i64(q, rid);
    RpcResult r; return rpc(q, r, err, fatal);
  }
  // ایندکس مقصد: «کلید → هش ۳۲ بیتی» ؛ مثل a_dx_update (افزایشی با min_id)
  bool indexUpdate(HResult &res) {
    Str err; bool fatal = false; std::vector<Msg> page; std::vector<uint32_t> hs;
    bool full = st->getI("indexed", 0) == 0;
    int64_t mx = st->getI("max", 0); int64_t newMax = mx; int off = full ? (int)st->getI("scan_off", 0) : 0;
    int pages = full ? scanPagesPerRun : 60, n = 0;
    for (int pg = 0; pg < pages; pg++) {
      if (!history(cfg.dst, off, pageSize, full ? 0 : (int)mx, page, err, fatal)) { res.fatal |= fatal; res.note = "index: " + err; return false; }
      if (page.empty()) { if (full) st->setI("indexed", 1); if (newMax > mx) st->setI("max", newMax); return true; }
      hs.clear(); int lo = page[0].id;
      for (Msg &m : page) {
        std::vector<Str> ks; hk_keys(m.di, ks); hk_filter(ks, m.kind == K_AUDIO || m.audioAttr); for (Str &k : ks) hs.push_back(hk_hash(k));
        if (m.id > newMax) newMax = m.id; if (m.id < lo) lo = m.id; n++;
      }
      st->haveAppend(hs.data(), hs.size());
      off = lo;
      if (full) { st->setI("scan_off", off); st->setI("max", newMax); }
      if ((int)page.size() < lastLim) { if (full) st->setI("indexed", 1); st->setI("max", newMax); return true; }
      if (stopped()) return false;
      if (pg % 10 == 9) L("indexing destination… %d messages", n);
    }
    if (full) { res.indexIncomplete = true; L("index not finished yet (%d messages this run); continuing next round", n); return false; }
    st->setI("max", newMax); return true;
  }
  int64_t maxNumber(Str &err, bool &fatal) {                      // _max_number: اولین پست شماره‌دار از جدید به قدیم
    std::vector<Msg> page; int off = 0;
    for (int pg = 0; pg < 75; pg++) {
      if (!history(cfg.dst, off, pageSize, 0, page, err, fatal)) return -1;
      if (page.empty()) break;
      int lo = page[0].id;
      for (Msg &m : page) { int64_t v = hk_num_prefix(m.di.text); if (v >= 0) return v; if (m.id < lo) lo = m.id; }
      if ((int)page.size() < lastLim) break;
      off = lo;
    }
    return 0;
  }
  struct Cand { Msg m; std::vector<uint32_t> hs; Str src; };

  HResult run() {
    HResult res; Str err; bool fatal = false;
    do {
      L("round: %d source(s) · per %d · cap %d", (int)cfg.src.size(), cfg.per, cfg.cap);
      S("checking destination");
      if (!indexUpdate(res)) break;
      int64_t last = std::max<int64_t>(cfg.start - 1, maxNumber(err, fatal));
      if (last < 0) { res.note = "dest: " + err; res.fatal |= fatal; break; }
      if (cfg.nextNum > 0) last = cfg.nextNum - 1;
      std::vector<Cand> got; std::vector<uint32_t> seen, songSeen; int taken = 0; bool dead = false;
      auto flush = [&]() {                         // ارسال دسته‌ای: حافظه ثابت می‌ماند، هر cap دلخواه
        if (got.empty()) return;
        std::vector<Cand> fin;
      {
        std::vector<uint32_t> sk; for (Cand &c : got) if (c.m.kind == K_AUDIO) { Str k = hk_song_key(hk_song(c.m.di)); if (!k.empty()) sk.push_back(hk_hash(k)); }
        std::sort(sk.begin(), sk.end()); sk.erase(std::unique(sk.begin(), sk.end()), sk.end());
        std::vector<uint8_t> fnd(sk.size(), 0); if (!sk.empty()) st->haveScan(sk.data(), sk.size(), fnd.data());
        for (Cand &c : got) {
          if (c.m.kind == K_AUDIO) {
            Str k = hk_song_key(hk_song(c.m.di));
            if (!k.empty()) {
              uint32_t h = hk_hash(k); auto it = std::lower_bound(sk.begin(), sk.end(), h);
              if (fnd[it - sk.begin()] || std::find(songSeen.begin(), songSeen.end(), h) != songSeen.end()) continue;
              songSeen.push_back(h); c.hs.push_back(h);
            }
          }
          fin.push_back(std::move(c));
        }
      }
      res.found += (int)fin.size();
      L("batch: %d to add; next #%lld", (int)fin.size(), (long long)(last + 1));
      int sn = 0; for (Cand &c : fin) {
        if (stopped()) break; S("sending %d/%d", ++sn, (int)fin.size());
        Str cap; Buf q; Msg &m = c.m;
        bool numbered = m.kind == K_AUDIO && cfg.co.mode == "template";
        if (numbered) { SongInfo si = hk_song(m.di); cap = hk_caption(cfg.tpl.empty() ? Str(HK_DEFAULT_TPL) : cfg.tpl, si, (int)(last + 1), cfg.dstTitle, cfg.dstTag); }
        else if (cfg.co.mode == "clear") cap = "";
        else if (cfg.co.mode == "edit") cap = hk_edit_caption(m.di.text, cfg.co);
        else cap = m.di.text;
        int64_t rid; hal_random((uint8_t *)&rid, 8);
        if (m.isDoc || m.isPhoto) {
          w_u32(q, C_SEND_MEDIA); w_u32(q, 0); wPeer(q, cfg.dst);
          w_u32(q, m.isDoc ? C_INPUT_MEDIA_DOC : C_INPUT_MEDIA_PHOTO); w_u32(q, 0);
          w_u32(q, m.isDoc ? C_INPUT_DOC : C_INPUT_PHOTO); w_i64(q, m.isDoc ? m.di.docId : m.di.photoId); w_i64(q, m.mhash); w_str(q, (const uint8_t *)m.ref.data(), m.ref.size());
          w_str(q, (const uint8_t *)cap.data(), cap.size()); w_i64(q, rid);
        } else {
          w_u32(q, C_SEND_MESSAGE); w_u32(q, 2); wPeer(q, cfg.dst); w_str(q, (const uint8_t *)cap.data(), cap.size()); w_i64(q, rid);
        }
        RpcResult r; Str e2; bool f2 = false;
        if (rpc(q, r, e2, f2)) {
          res.added++; if (numbered) last++;
          st->haveAppend(c.hs.data(), c.hs.size());
          L("added #%d %s", numbered ? (int)last : 0, m.di.title.c_str());
          if (onAdded) onAdded(c.src, m.di.title.empty() ? Str(m.kind == K_AUDIO ? "(audio)" : "(media)") : m.di.title, numbered ? (int)last : 0);
        } else {
          res.errors++; res.fatal |= f2; L("send failed: %s", e2.c_str());
          if (e2.find("ADMIN_REQUIRED") != Str::npos || e2.find("WRITE_FORBIDDEN") != Str::npos || e2.find("CHANNEL_PRIVATE") != Str::npos || e2.find("BANNED") != Str::npos) { res.note = "no permission to post in destination: " + e2; dead = true; break; }
          if (f2) { dead = true; break; }
        }
        sleepStop(sendGapMs);
      }
        got.clear(); got.shrink_to_fit();
      };
      int si = 0, nsrc = (int)cfg.src.size(); std::vector<std::pair<Str, int64_t>> wms;   // «تا کجا دیده‌ام» برای هر منبع: دورهای بعد فقط پست‌های تازه را می‌خوانند
      for (const Peer &src : cfg.src) {
        si++; if (taken >= cfg.cap || dead || stopped()) break;
        int off = 0, have = 0, t0 = taken; std::vector<Msg> page; bool clean = true; int32_t top = 0;
        char wk[64]; snprintf(wk, sizeof wk, "w%lld_%d_%d_%d", (long long)src.id, cfg.per, cfg.kindsAll ? 1 : 0, (int)st->getI("wgen", 0)); int32_t wm = (int32_t)st->getI(wk, 0); L("[%d/%d] %s", si, nsrc, src.name.c_str()); S("[%d/%d] %s", si, nsrc, src.name.c_str());
        while (have < cfg.per && taken < cfg.cap && !dead && !stopped()) {          // صفحه‌به‌صفحه؛ هر صفحه همان لحظه با ایندکس سنجیده می‌شود (حافظه‌ی ثابت، per دلخواه)
          int lim = std::min(pageSize, cfg.per - have);
          if (!history(src, off, lim, wm, page, err, fatal)) { char b[160]; snprintf(b, sizeof b, "source %s: %s", src.name.c_str(), err.c_str()); L("%s", b); res.errors++; res.fatal |= fatal; clean = false; break; }
          if (page.empty()) break;
          int lo = page[0].id; for (Msg &m0 : page) if (m0.id > top) top = m0.id; std::vector<Cand> batch;
          for (Msg &m : page) {
            have++; if (m.id < lo) lo = m.id;
            if (m.kind == K_SERVICE || m.kind == K_OTHER || m.kind == K_POLL || (!cfg.kindsAll && m.kind != K_AUDIO)) continue;
            std::vector<Str> ks; hk_keys(m.di, ks); hk_filter(ks, m.kind == K_AUDIO); Cand c; c.m = m; c.src = src.name;
            for (Str &k : ks) c.hs.push_back(hk_hash(k));
            if (c.hs.empty()) continue;
            batch.push_back(std::move(c));
          }
          if (!batch.empty()) {
            std::vector<uint32_t> all; for (Cand &c : batch) all.insert(all.end(), c.hs.begin(), c.hs.end());
            std::sort(all.begin(), all.end()); all.erase(std::unique(all.begin(), all.end()), all.end());
            std::vector<uint8_t> fnd(all.size(), 0); st->haveScan(all.data(), all.size(), fnd.data());
            auto inHave = [&](uint32_t h) { auto it = std::lower_bound(all.begin(), all.end(), h); return it != all.end() && *it == h && fnd[it - all.begin()]; };
            for (Cand &c : batch) {
              if (taken >= cfg.cap) break;
              bool dup = false; for (uint32_t h : c.hs) if (inHave(h) || std::find(seen.begin(), seen.end(), h) != seen.end()) { dup = true; break; }
              if (dup) continue;
              seen.insert(seen.end(), c.hs.begin(), c.hs.end()); got.push_back(std::move(c)); taken++;
            }
          }
          S("[%d/%d] %s · scanned %d · new %d", si, nsrc, src.name.c_str(), have, taken - t0);
          if ((int)got.size() >= HK_BATCH) flush();
          if ((int)page.size() < lastLim) break;
          off = lo;
        }
        if (taken >= cfg.cap || dead || stopped()) clean = false;
        if (clean && top > wm) wms.push_back({Str(wk), top});
        L("   scanned %d · new %d%s", have, taken - t0, wm ? " (only newer than last visit)" : "");
      }
      if (stopped()) L("round stopped");
      flush(); res.last = last; res.ok = true;
      if (!dead && !stopped() && res.errors == 0) for (auto &w : wms) st->setI(w.first.c_str(), w.second);
    } while (false);
    disconnect();
    return res;
  }

 private:
  bool up = false;
};
