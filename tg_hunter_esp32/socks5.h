// socks5.h — دست‌دادن SOCKS5 روی یک اتصال TCP که قبلاً به پراکسی وصل شده
#pragma once
#include "mtproto.h"

static bool socks5_handshake(Conn &c, const uint8_t ip[4], uint16_t port, const char *user, const char *pass, char *err, size_t en) {
  bool auth = user && *user;
  uint8_t g[4] = {5, (uint8_t)(auth ? 2 : 1), 0, 2};
  if (!c.writeAll(g, auth ? 4 : 3)) { snprintf(err, en, "proxy write"); return false; }
  uint8_t r[2];
  if (!c.readFull(r, 2, 8000) || r[0] != 5) { snprintf(err, en, "proxy not socks5"); return false; }
  if (r[1] == 2) {
    if (!auth) { snprintf(err, en, "proxy needs auth"); return false; }
    uint8_t m[600]; size_t ul = strlen(user), pl = pass ? strlen(pass) : 0; if (ul > 255 || pl > 255) return false;
    size_t n = 0; m[n++] = 1; m[n++] = (uint8_t)ul; memcpy(m + n, user, ul); n += ul; m[n++] = (uint8_t)pl; if (pl) memcpy(m + n, pass, pl); n += pl;
    if (!c.writeAll(m, n) || !c.readFull(r, 2, 8000) || r[1] != 0) { snprintf(err, en, "proxy auth failed"); return false; }
  } else if (r[1] != 0) { snprintf(err, en, "proxy auth method %d", r[1]); return false; }
  uint8_t q[10] = {5, 1, 0, 1, ip[0], ip[1], ip[2], ip[3], (uint8_t)(port >> 8), (uint8_t)(port & 255)};
  if (!c.writeAll(q, 10)) { snprintf(err, en, "proxy write"); return false; }
  uint8_t h[4];
  if (!c.readFull(h, 4, 12000)) { snprintf(err, en, "proxy connect timeout"); return false; }
  if (h[0] != 5 || h[1] != 0) { snprintf(err, en, "proxy refused (code %d)", h[1]); return false; }
  size_t rest = h[3] == 1 ? 6 : h[3] == 4 ? 18 : 0;
  if (h[3] == 3) { uint8_t l; if (!c.readFull(&l, 1, 4000)) return false; rest = (size_t)l + 2; }
  uint8_t sink[300]; if (rest > sizeof(sink) || !c.readFull(sink, rest, 4000)) { snprintf(err, en, "bad proxy reply"); return false; }
  return true;
}
