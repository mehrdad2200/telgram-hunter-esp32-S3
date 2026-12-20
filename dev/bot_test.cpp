// تست میزبان: BotClient (DH + ورود + دریافت آپدیت + پاسخ) در برابر mock_bot.py
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <poll.h>
#include "rsa_test_keys.h"
#include "../tg_hunter_esp32/bot.h"
uint64_t g_host_slept_ms = 0;
struct HostConn : Conn {
  int fd = -1;
  bool tcp(int port) { fd = socket(AF_INET, SOCK_STREAM, 0); sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons(port); inet_pton(AF_INET, "127.0.0.1", &a.sin_addr); return ::connect(fd, (sockaddr *)&a, sizeof a) == 0; }
  bool readFull(uint8_t *p, size_t n, uint32_t tmo) override { size_t g = 0; while (g < n) { pollfd pf{fd, POLLIN, 0}; if (poll(&pf, 1, tmo) <= 0) return false; ssize_t r = ::read(fd, p + g, n - g); if (r <= 0) return false; g += r; } return true; }
  bool writeAll(const uint8_t *p, size_t n) override { while (n) { ssize_t w = ::write(fd, p, n); if (w <= 0) return false; p += w; n -= w; } return true; }
  void close() override { if (fd >= 0) ::close(fd); fd = -1; }
  bool alive() override { pollfd pf{fd, POLLIN, 0}; if (poll(&pf, 1, 0) > 0) { char c; return recv(fd, &c, 1, MSG_PEEK) > 0; } return true; }
  bool waitReadable(uint32_t ms) override { pollfd pf{fd, POLLIN, 0}; return poll(&pf, 1, ms) > 0; }
};
int main(int argc, char **argv) {
  int port = atoi(argv[1]); BotClient bc; bc.logf = [](const char *m) { printf("MT: %s\n", m); };
  for (int cycle = 0; cycle < 2; cycle++) {
    HostConn hc; if (!hc.tcp(port)) { printf("TCP FAIL\n"); return 2; }
    if (!bc.open(&hc, 12345)) { printf("OPEN FAIL %s\n", bc.err); return 3; }
    BStr e; if (!bc.login("123:TOKEN", "apihash", 12345, e)) { printf("LOGIN FAIL %s\n", e.c_str()); return 4; }
    printf("READY %d key=%d\n", cycle, (int)bc.haveKey); fflush(stdout);
    bool quit = false; int idle = 0;
    while (!quit && idle < 300) {
      int r = bc.mt.pump(100); if (r < 0) { printf("DEAD\n"); return 5; } if (r == 0) idle++; else idle = 0;
      if (idle % 50 == 49) bc.mt.sendPing();
      for (auto &m : bc.inbox) {
        printf("MSG %lld %s\n", (long long)m.uid, m.text.c_str());
        if (m.text == "/quit") { quit = true; continue; }
        std::vector<std::vector<BStr>> kb = {{"📊 وضعیت", "▶️ اجرا"}, {"⚙️ تنظیمات"}};
        int64_t h = bc.hashes.count(m.uid) ? bc.hashes[m.uid] : 0;
        bool ok = bc.sendText(m.uid, h, "echo:" + m.text, m.text == "/start" || m.text.rfind("/start", 0) == 0 ? &kb : nullptr);
        printf("SENT %d\n", (int)ok);
      }
      bc.inbox.clear();
      fflush(stdout);
    }
    bc.close(); hc.close();
    if (cycle == 0) { printf("RECONNECT\n"); fflush(stdout); }
  }
  printf("DONE\n"); return 0;
}
