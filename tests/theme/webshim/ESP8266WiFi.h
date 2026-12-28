// tests/theme/modeshim/ESP8266WiFi.h with a WiFiClient that takes writes, and
// without the empty ESP8266WebServer (webshim/ESP8266WebServer.h has the one
// tests/theme/test_install_scope.cpp drives).
#pragma once
#include "Arduino.h"
#include <functional>
#include <memory>
#include <string>
// Where a test can have what a reply writes to the client collected (null: dropped).
inline std::string*& clientBody() { static std::string* body = nullptr; return body; }
struct WiFiClient {
  virtual ~WiFiClient() {}
  size_t write(const uint8_t* data, size_t n) {
    if (clientBody()) clientBody()->append(reinterpret_cast<const char*>(data), n);
    return n;
  }
  void setTimeout(unsigned) {}
  void abort() {}
  void stop() {}
};
struct IPAddress {};
struct rst_info { int reason; unsigned epc1, excvaddr; };
#define REASON_EXCEPTION_RST 2
namespace BearSSL {
struct Session {};
struct WiFiClientSecure : WiFiClient {
  void setInsecure() {}
  void setBufferSizes(int, int) {}
  void setSession(Session*) {}
  void setCiphersLessSecure() {}
};
}
enum { WL_DISCONNECTED = 6, WL_CONNECTED = 3 };
struct WiFiClass {
  void hostname(const char*) {}
  int encryptionType(int) { return 0; }
  int status() { return WL_DISCONNECTED; }
};
extern WiFiClass WiFi;
#define ENC_TYPE_NONE 7
struct MDNSClass { void update() {} };
extern MDNSClass MDNS;
struct UpdateClass { String getErrorString() { return String(); } };
extern UpdateClass Update;
struct EspClass {
  unsigned getChipId() { return 0; }
  String getResetReason() { return String(); }
  rst_info* getResetInfoPtr() { return nullptr; }
  unsigned freeHeap = 0;               // what getFreeHeap() reports
  unsigned maxBlock = 0;               // what getMaxFreeBlockSize() reports
  std::function<void()> beforeRead;    // if set, runs before each of the two readings: the test may change the numbers
  unsigned getMaxFreeBlockSize() { if (beforeRead) beforeRead(); return maxBlock; }
  unsigned getFreeContStack() { return 0; }
  unsigned getFreeHeap() { if (beforeRead) beforeRead(); return freeHeap; }
  void wdtFeed() {}
};
extern EspClass ESP;
inline void configTime(const char*, const char*, const char*) {}
inline void analogWriteRange(int) {}
