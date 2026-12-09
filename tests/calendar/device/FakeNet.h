// The scripted server and the fake clock of test_cal_fetch.cpp, shared by the
// test and the stand-in Platform.h.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string>

extern uint32_t g_ms;   // the test drives the clock
inline uint32_t millis() { return g_ms; }
inline void delay(uint32_t ms) { g_ms += ms; }

// The server of the next GET. The body arrives up to `arrived` bytes (the
// test moves it); `closed` once the server has closed the connection.
struct FakeServer {
  int code = 200;
  long length = -2;      // Content-Length: -2 = the body's size, -1 = none sent
  std::string body;
  size_t arrived = 0;
  bool closed = false;
  int gets = 0;          // GETs sent
  size_t pos = 0;        // bytes read by the device
};
extern FakeServer g_srv;
