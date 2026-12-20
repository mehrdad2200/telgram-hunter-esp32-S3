#pragma once
struct T_MDNS { bool begin(const char *) { return 1; } void addService(const char *, const char *, int) {} };
extern T_MDNS MDNS;
