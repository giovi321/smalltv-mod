// The stand-in Arduino core of tests/fuzz/shim (String and the like), plus the
// clock that test_heap.cpp moves by hand, and the Print / Stream / Client
// classes the ticker's HTTP code reads from.
#pragma once
#include_next <Arduino.h>
#include <cstddef>
#include <cstdint>
#include <math.h>
extern uint32_t g_millis;
static inline uint32_t millis() { return g_millis; }
static inline void delay(unsigned long ms) { g_millis += (uint32_t)ms; }
static inline void yield() {}
// The ESP8266 core has strlcpy(); glibc has it from 2.38 (the dev image's 2.36 does not).
#include <string.h>
#if defined(__GLIBC__) && !(__GLIBC__ > 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ >= 38))
static inline size_t strlcpy(char* dst, const char* src, size_t size) {
  size_t n = strlen(src);
  if (size) { size_t c = n < size - 1 ? n : size - 1; memcpy(dst, src, c); dst[c] = 0; }
  return n;
}
#endif

class Print {
 public:
  virtual ~Print() {}
  virtual size_t write(uint8_t) { return 1; }
  virtual size_t write(const uint8_t*, size_t n) { return n; }
};
class Printable {
 public:
  virtual ~Printable() {}
  virtual size_t printTo(Print&) const = 0;
};
class Stream : public Print {
 public:
  virtual ~Stream() {}
  virtual int read() = 0;
  virtual int peek() = 0;
  virtual int available() = 0;
  virtual void flush() {}
  void setTimeout(unsigned long t) { timeout_ = t; }
  virtual size_t readBytes(char* buffer, size_t size) {
    size_t n = 0;
    while (n < size) {
      int c = read();
      if (c < 0) break;
      buffer[n++] = (char)c;
    }
    return n;
  }
 protected:
  unsigned long timeout_ = 1000;
};
class Client : public Stream {
 public:
  using Stream::read;
  virtual int connect(const char*, uint16_t) { return 1; }
  virtual uint8_t connected() { return 1; }
  virtual void stop() {}
  virtual int read(uint8_t*, size_t) = 0;
};
