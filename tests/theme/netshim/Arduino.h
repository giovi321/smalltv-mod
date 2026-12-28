// Stand-in Arduino core for tests/theme/test_data_client.cpp (host only). String comes from
// the fuzz shim. Stream, millis() and delay() follow the ESP8266 core as far
// as the theme data client depends on them: time moves only when something
// waits (delay(), yield-style loops), so a test controls it exactly.
#pragma once
#include "../../fuzz/shim/Arduino.h"
#include <cstdint>
#include <memory>

extern uint32_t g_now;                       // the clock, in ms, set by the test
static inline uint32_t millis() { return g_now; }
static inline void delay(uint32_t ms) { g_now += ms ? ms : 1; }
static inline void esp_yield() { g_now += 1; }       // one scheduler round
static inline void optimistic_yield(uint32_t) {}
static inline void yield() {}

class Print {
 public:
  virtual ~Print() {}
  virtual size_t write(uint8_t) = 0;
  virtual size_t write(const uint8_t* buf, size_t n) { size_t k = 0; while (k < n && write(buf[k])) ++k; return k; }
};
// Stream::timedRead / readStringUntil / readBytes as in cores/esp8266/Stream.cpp:
// read() is retried until _timeout ms have passed.
class Stream : public Print {
 public:
  virtual int available() = 0;
  virtual int read() = 0;
  virtual int peek() = 0;
  virtual void flush() {}
  void setTimeout(unsigned long t) { _timeout = t; }
  virtual size_t readBytes(char* buffer, size_t length) {
    size_t n = 0;
    while (n < length) { int c = timedRead(); if (c < 0) break; *buffer++ = char(c); ++n; }
    return n;
  }
  virtual size_t readBytes(uint8_t* buffer, size_t length) { return readBytes(reinterpret_cast<char*>(buffer), length); }
  String readStringUntil(char terminator) {
    String ret;
    int c = timedRead();
    while (c >= 0 && c != terminator) { ret += char(c); c = timedRead(); }
    return ret;
  }
 protected:
  int timedRead() {
    uint32_t start = millis();
    do { int c = read(); if (c >= 0) return c; esp_yield(); } while (millis() - start < _timeout);
    return -1;
  }
  unsigned long _timeout = 1000;
};
struct IPAddress {};
class Client : public Stream {
 public:
  using Stream::readBytes;
  virtual int connect(IPAddress, uint16_t) = 0;
  virtual int connect(const char*, uint16_t) = 0;
  virtual int read(uint8_t*, size_t) = 0;
  using Stream::read;
  virtual void stop() = 0;
  virtual uint8_t connected() = 0;
  virtual operator bool() = 0;
};
