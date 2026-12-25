// Just enough Arduino for running Cell Life on a computer.
#pragma once
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <string>
#include "Print.h"
using std::max;
using std::min;
typedef bool boolean;
#define radians(d) ((d) * 0.017453292519943295)
#define F(s) ((const __FlashStringHelper *)(s))
#define PROGMEM
#define D3 0
#define D4 2
#define RANDOM_REG32 0u
#ifndef PI
#define PI 3.1415926535897932384626433832795
#endif
extern uint32_t hostMillis;
inline uint32_t millis() { return hostMillis; }
inline uint32_t micros() { return hostMillis * 1000; }
inline void delay(uint32_t ms) { hostMillis += ms; }
inline void yield() {}
extern std::string hostKeys;
struct HostSerial : Print {
  size_t write(uint8_t c) override { return fputc(c, stderr) != EOF; }
  void begin(long) {}
  int available() { return (int)hostKeys.size(); }
  int read() { char c = hostKeys[0]; hostKeys.erase(0, 1); return c; }
};
extern HostSerial Serial;
struct HostEsp { uint32_t getChipId(); uint32_t getFreeHeap() { return 0; } };
extern HostEsp ESP;
