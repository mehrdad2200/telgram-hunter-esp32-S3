#pragma once
#include "Arduino.h"
struct IPAddress { IPAddress() {} IPAddress(uint8_t, uint8_t, uint8_t, uint8_t) {} String toString() const { return String(); } };
struct WiFiClient { bool connect(IPAddress, uint16_t, int32_t) { return 1; } bool connect(const char *, uint16_t, int32_t) { return 1; } int available() { return 0; } int read(uint8_t *, size_t) { return 0; } bool connected() { return 0; } size_t write(const uint8_t *, size_t) { return 0; } void stop() {} void setNoDelay(bool) {} };
enum { WL_CONNECTED = 3, WIFI_STA, WIFI_AP_STA };
struct T_WiFi { std::string SSID() { return "x"; } int status() { return 0; } void mode(int) {} void setSleep(bool) {} void setAutoReconnect(bool) {} void begin(const char *, const char *) {} IPAddress localIP() { return IPAddress(); } int RSSI() { return 0; } void softAP(const char *, const char *) {} };
extern T_WiFi WiFi;
void configTime(long, int, const char *, const char *, const char *);
