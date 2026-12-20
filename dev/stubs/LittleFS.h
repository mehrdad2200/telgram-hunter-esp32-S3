#pragma once
#include "Arduino.h"
struct File { operator bool() const { return 0; } bool available() { return 0; } String readStringUntil(char) { return String(); } String readString() { return String(); } void print(const char *) {} void print(char) {} void printf(const char *, ...) {}
  size_t write(const uint8_t *, size_t) { return 0; } int read(uint8_t *, size_t) { return 0; } bool seek(size_t) { return 1; } size_t size() { return 0; } void close() {} };
struct T_LittleFS { bool begin(bool, const char * = nullptr, int = 0, const char * = nullptr) { return 1; } File open(const char *, const char *) { return File(); } bool exists(const char *) { return 0; } bool remove(const char *) { return 1; } bool rename(const char *, const char *) { return 1; } size_t totalBytes() { return 0; } size_t usedBytes() { return 0; } };
extern T_LittleFS LittleFS;
