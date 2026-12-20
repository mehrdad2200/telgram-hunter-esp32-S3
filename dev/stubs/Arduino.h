#pragma once
#include <string>
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <time.h>
#define PROGMEM
struct String : std::string {
  String() {} String(const char *s) : std::string(s) {} String(const std::string &s) : std::string(s) {} String(int v) : std::string(std::to_string(v)) {}
  String substring(int a) const { return substr(a); } String substring(int a, int b) const { return substr(a, b - a); }
  int indexOf(char c) const { size_t p = find(c); return p == npos ? -1 : (int)p; } long toInt() const { return atol(c_str()); }
};
uint32_t millis(); void delay(uint32_t);
struct T_Serial { void begin(int) {} void printf(const char *, ...) {} void print(char) {} void println(const char *) {} };
extern T_Serial Serial;
struct T_ESP { void restart() {} uint32_t getFreeHeap() { return 0; } uint32_t getMaxAllocHeap() { return 0; } uint32_t getPsramSize() { return 0; } uint32_t getFreePsram() { return 0; } uint32_t getHeapSize() { return 0; } uint32_t getMinFreeHeap() { return 0; } uint32_t getFlashChipSize() { return 0; } uint32_t getSketchSize() { return 0; } uint32_t getFreeSketchSpace() { return 0; } uint32_t getCpuFreqMHz() { return 240; } };
extern T_ESP ESP;
bool psramFound(); void *ps_malloc(size_t);
typedef void *SemaphoreHandle_t; SemaphoreHandle_t xSemaphoreCreateMutex(); void xSemaphoreTake(SemaphoreHandle_t, uint32_t); void xSemaphoreGive(SemaphoreHandle_t);
#define portMAX_DELAY 0xffffffff
#define pdMS_TO_TICKS(x) (x)
void vTaskDelay(uint32_t); int xTaskCreatePinnedToCore(void (*)(void *), const char *, uint32_t, void *, int, void *, int);

inline float temperatureRead() { return 40.f; }

inline bool setCpuFrequencyMhz(int) { return true; }
