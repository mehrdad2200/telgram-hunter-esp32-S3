#pragma once
#include "WiFi.h"
#include <functional>
enum { HTTP_GET, HTTP_POST, UPLOAD_FILE_START, UPLOAD_FILE_WRITE, UPLOAD_FILE_END };
struct HTTPUpload { String filename; int status; uint8_t *buf; size_t currentSize; };
struct WebServer { template<class F> size_t streamFile(F&, const char *) { return 0; } WebServer(int) {} typedef std::function<void()> H;
  void on(const char *, int, H) {} void on(const char *, int, H, H) {} bool authenticate(const char *, const char *) { return 1; } void requestAuthentication() {}
  void send(int, const char *, const char *) {} void sendHeader(const char *, const char *) {} String arg(const char *) { return String(); } bool hasArg(const char *) { return 0; }
  HTTPUpload &upload() { static HTTPUpload u; return u; } void handleClient() {} void begin() {} };
