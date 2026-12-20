#pragma once
#include "WiFi.h"
struct WiFiClientSecure : WiFiClient { void setInsecure() {} void print(const char *) {} int read() { return -1; } using WiFiClient::read; };
