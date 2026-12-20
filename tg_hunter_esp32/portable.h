// portable.h — لایه‌ی سازگاری: ESP32 (mbedtls/Arduino) و کامپیوتر (OpenSSL، فقط برای تست)
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>

#ifdef ARDUINO
  #include <Arduino.h>
  #include "mbedtls/aes.h"
  #include "mbedtls/sha256.h"
  #include "mbedtls/sha1.h"
  #include <esp_system.h>
  static inline void hal_random(uint8_t *p, size_t n) { while (n) { uint32_t r = esp_random(); size_t k = n < 4 ? n : 4; memcpy(p, &r, k); p += k; n -= k; } }
  static inline uint32_t hal_millis() { return millis(); }
  static inline void hal_sleep_ms(uint32_t ms) { delay(ms); }
  static inline void hal_heap(uint32_t &freeB, uint32_t &maxBlk) { freeB = ESP.getFreeHeap(); maxBlk = ESP.getMaxAllocHeap(); }
  static inline void *hal_alloc(size_t n) { void *p = nullptr;
  #if defined(BOARD_HAS_PSRAM) || defined(CONFIG_SPIRAM)
    if (n > 8192 && psramFound()) p = ps_malloc(n);
  #endif
    return p ? p : malloc(n); }
  struct AesCtx {
    mbedtls_aes_context c;
    AesCtx() { mbedtls_aes_init(&c); }
    ~AesCtx() { mbedtls_aes_free(&c); }
    void setEnc(const uint8_t *k) { mbedtls_aes_setkey_enc(&c, k, 256); }
    void setDec(const uint8_t *k) { mbedtls_aes_setkey_dec(&c, k, 256); }
    void enc(const uint8_t *i, uint8_t *o) { mbedtls_aes_crypt_ecb(&c, MBEDTLS_AES_ENCRYPT, i, o); }
    void dec(const uint8_t *i, uint8_t *o) { mbedtls_aes_crypt_ecb(&c, MBEDTLS_AES_DECRYPT, i, o); }
  };
  struct Sha256 {
    mbedtls_sha256_context c;
    Sha256() { mbedtls_sha256_init(&c); mbedtls_sha256_starts(&c, 0); }
    ~Sha256() { mbedtls_sha256_free(&c); }
    void add(const void *p, size_t n) { mbedtls_sha256_update(&c, (const unsigned char *)p, n); }
    void done(uint8_t out[32]) { mbedtls_sha256_finish(&c, out); }
  };
  struct Sha1 {
    mbedtls_sha1_context c;
    Sha1() { mbedtls_sha1_init(&c); mbedtls_sha1_starts(&c); }
    ~Sha1() { mbedtls_sha1_free(&c); }
    void add(const void *p, size_t n) { mbedtls_sha1_update(&c, (const unsigned char *)p, n); }
    void done(uint8_t out[20]) { mbedtls_sha1_finish(&c, out); }
  };
#else
  #include <openssl/aes.h>
  #include <openssl/sha.h>
  #include <unistd.h>
  #include <random>
  extern uint64_t g_host_slept_ms;
  static inline void hal_random(uint8_t *p, size_t n) { static std::mt19937_64 g(12345); for (size_t i = 0; i < n; i++) p[i] = (uint8_t)g(); }
  static inline uint32_t hal_millis() { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000); }
  static inline void hal_sleep_ms(uint32_t ms) { g_host_slept_ms += ms; }           // در تست واقعاً نمی‌خوابد
  static inline void hal_heap(uint32_t &freeB, uint32_t &maxBlk) { freeB = maxBlk = 0; }
  static inline void *hal_alloc(size_t n) { return malloc(n); }
  struct AesCtx {
    AES_KEY k;
    void setEnc(const uint8_t *key) { AES_set_encrypt_key(key, 256, &k); }
    void setDec(const uint8_t *key) { AES_set_decrypt_key(key, 256, &k); }
    void enc(const uint8_t *i, uint8_t *o) { AES_encrypt(i, o, &k); }
    void dec(const uint8_t *i, uint8_t *o) { AES_decrypt(i, o, &k); }
  };
  struct Sha256 { SHA256_CTX c; Sha256() { SHA256_Init(&c); } void add(const void *p, size_t n) { SHA256_Update(&c, p, n); } void done(uint8_t o[32]) { SHA256_Final(o, &c); } };
  struct Sha1 { SHA_CTX c; Sha1() { SHA1_Init(&c); } void add(const void *p, size_t n) { SHA1_Update(&c, p, n); } void done(uint8_t o[20]) { SHA1_Final(o, &c); } };
#endif

static inline int64_t hal_unix() { return (int64_t)time(nullptr); }

// بافر قابل‌رشد ساده (بدون وابستگی به STL)
struct Buf {
  uint8_t *p = nullptr; size_t n = 0, cap = 0; bool bad = false;
  ~Buf() { if (p) free(p); }
  Buf() {}
  Buf(const Buf &) = delete; Buf &operator=(const Buf &) = delete;
  void clear() { n = 0; bad = false; }
  bool reserve(size_t c) {
    if (c <= cap) return true;
    size_t nc = cap ? cap : 256; while (nc < c) nc *= 2;
    uint8_t *q = (uint8_t *)realloc(p, nc);
    if (!q) { bad = true; return false; }
    p = q; cap = nc; return true;
  }
  bool reserveExact(size_t c) { if (c <= cap) return true; uint8_t *q = (uint8_t *)realloc(p, c); if (!q) { bad = true; return false; } p = q; cap = c; return true; }
  bool add(const void *d, size_t k) { if (!reserve(n + k)) return false; if (k) memcpy(p + n, d, k); n += k; return true; }
  bool add8(uint8_t v) { return add(&v, 1); }
  void release() { if (p) free(p); p = nullptr; n = cap = 0; }
};
