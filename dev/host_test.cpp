// Host-side end-to-end test: real firmware logic (hunter.h/mtproto.h/socks5.h) against mock_server.py through a SOCKS5 proxy.
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <poll.h>
#include <fstream>
#include <iostream>
#include <map>
#include "../tg_hunter_esp32/socks5.h"
#include "../tg_hunter_esp32/hunter.h"
#include "../tg_hunter_esp32/mtp.h"

uint64_t g_host_slept_ms = 0;

struct HostConn : Conn {
  int fd = -1;
  bool tcp(const char *ip, int port) {
    fd = socket(AF_INET, SOCK_STREAM, 0); sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons(port); inet_pton(AF_INET, ip, &a.sin_addr);
    return ::connect(fd, (sockaddr *)&a, sizeof a) == 0;
  }
  bool readFull(uint8_t *p, size_t n, uint32_t tmo) override {
    size_t got = 0;
    while (got < n) { pollfd pf{fd, POLLIN, 0}; if (poll(&pf, 1, tmo) <= 0) return false; ssize_t r = ::read(fd, p + got, n - got); if (r <= 0) return false; got += r; }
    return true;
  }
  bool writeAll(const uint8_t *p, size_t n) override { while (n) { ssize_t w = ::write(fd, p, n); if (w <= 0) return false; p += w; n -= w; } return true; }
  void close() override { if (fd >= 0) ::close(fd); fd = -1; }
};

struct MemStore : HStore {
  std::vector<uint32_t> have; std::map<std::string, int64_t> kv;
  size_t haveCount() override { return have.size(); }
  void haveScan(const uint32_t *s, size_t n, uint8_t *f) override {
    for (uint32_t h : have) { const uint32_t *it = std::lower_bound(s, s + n, h); if (it != s + n && *it == h) f[it - s] = 1; }
  }
  bool haveAppend(const uint32_t *h, size_t n) override { have.insert(have.end(), h, h + n); return true; }
  void haveReset() override { have.clear(); }
  int64_t getI(const char *k, int64_t d) override { auto it = kv.find(k); return it == kv.end() ? d : it->second; }
  void setI(const char *k, int64_t v) override { kv[k] = v; }
};

static std::string unhex(const std::string &h) { std::string o; for (size_t i = 0; i + 1 < h.size(); i += 2) o += (char)strtol(h.substr(i, 2).c_str(), 0, 16); return o; }

int main(int argc, char **argv) {
  if (argc == 3 && std::string(argv[1]) == "keys") {   // unit: hash/norm/caption helpers vs python
    std::string l; while (std::getline(std::cin, l)) { printf("%u\t%s\n", hk_hash(l), hk_norm(l).c_str()); } return 0; }
  if (argc < 12) { fprintf(stderr, "usage\n"); return 2; }
  int proxyPort = atoi(argv[1]), srvPort = atoi(argv[2]); std::string keyhex = argv[3], user = argv[4], pass = argv[5];
  HCfg cfg; cfg.kindsAll = atoi(argv[6]); cfg.per = atoi(argv[7]); cfg.cap = atoi(argv[8]); cfg.nextNum = atoi(argv[9]); cfg.start = atoi(argv[10]);
  { std::ifstream f(argv[11], std::ios::binary); std::string s((std::istreambuf_iterator<char>(f)), {}); cfg.tpl = s; }
  int rounds = argc > 12 ? atoi(argv[12]) : 2; int skew = argc > 13 ? atoi(argv[13]) : 0; int pageSize = argc > 14 ? atoi(argv[14]) : 20;
  Peer s1; s1.id = 101; s1.hash = 11; s1.name = "S1"; Peer s2; s2.id = 102; s2.hash = 12; s2.name = "S2";
  cfg.src = {s1, s2}; cfg.dst.id = 900; cfg.dst.hash = 99; cfg.dst.name = "T"; cfg.dstTag = "@MyMusic"; cfg.dstTitle = "My Music";
  MtClient mt; std::string key = unhex(keyhex); mt.setKey((const uint8_t *)key.data()); mt.apiId = 12345; mt.timeOffset = skew;
  mt.logf = [](const char *m) { printf("MT: %s\n", m); };
  MemStore st; Hunter h; h.mt = &mt; h.st = &st; h.cfg = cfg; h.sendGapMs = 10; h.pageSize = pageSize;
  if (argc > 15) {   // ایندکس صادرشده از ابزار پایتون
    std::ifstream f(argv[15], std::ios::binary); std::string b((std::istreambuf_iterator<char>(f)), {});
    if (b.size() >= 16 && b.compare(0, 4, "HVX1") == 0) { uint32_t mx; memcpy(&mx, b.data() + 4, 4); st.kv["max"] = mx; st.kv["indexed"] = 1; st.have.resize((b.size() - 16) / 4); memcpy(st.have.data(), b.data() + 16, st.have.size() * 4); }
  }
  HostConn conn; volatile bool stop = false; h.stop = &stop;
  h.log = [](const char *m) { printf("LOG: %s\n", m); };
  MtpConn mc;
  h.connect = [&]() -> bool {
    if (getenv("MTP_PORT")) {          // حالت MTProxy: مستقیم به پراکسی، اتصال به DC را خود پراکسی می‌سازد
      if (!conn.tcp("127.0.0.1", atoi(getenv("MTP_PORT")))) return false;
      MtpSecret sc = mtp_parse_secret(getenv("MTP_SECRET")); char err[80];
      if (!sc.ok) { printf("LOG: bad secret\n"); return false; }
      if (getenv("MTP_PING")) { mc.handshake(&conn, sc, 2, hal_unix(), err, sizeof err); int ms = hk_pq_ping(mc, 5000); printf("PING %d\n", ms); conn.close(); if (!conn.tcp("127.0.0.1", atoi(getenv("MTP_PORT")))) return false; }
      if (!mc.handshake(&conn, sc, 2, hal_unix(), err, sizeof err)) { printf("LOG: mtp: %s\n", err); return false; }
      return mt.begin(&mc);
    }
    if (!conn.tcp("127.0.0.1", proxyPort)) return false;
    uint8_t ip[4] = {127, 0, 0, 1}; char err[80];
    if (!socks5_handshake(conn, ip, srvPort, user.c_str(), pass.c_str(), err, sizeof err)) { printf("LOG: socks: %s\n", err); return false; }
    return mt.begin(&conn);
  };
  for (int r = 0; r < rounds; r++) {
    HResult res; int guard = 0;
    do { res = h.run(); } while (res.indexIncomplete && ++guard < 50);
    printf("RESULT round=%d added=%d found=%d errors=%d last=%lld ok=%d fatal=%d note=%s have=%zu\n", r, res.added, res.found, res.errors, (long long)res.last, res.ok, res.fatal, res.note.c_str(), st.have.size());
  }
  printf("SLEPT %llu\n", (unsigned long long)g_host_slept_ms);
  return 0;
}
