// Stand-ins for the ESP8266 core classes that Platform.h and ThemeMode.cpp
// name, as tests/fuzz/shim/ESP8266WiFi.h has them, with the two numbers the
// theme mode reads (free heap, largest block) set by the test, and a Wi-Fi
// that is never connected.
#pragma once
#include "Arduino.h"
#include <memory>
struct WiFiClient { virtual ~WiFiClient() {} };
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
  // Never connected, unless a test sets `connected` (a theme's data fetch
  // starts only while the Wi-Fi is up). `up` is the same flag under the name
  // the location tests use.
  bool connected = false;
  bool& up = connected;
  int status() { return connected ? WL_CONNECTED : WL_DISCONNECTED; }
};
extern WiFiClass WiFi;
struct ESP8266WebServer {};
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
  unsigned getMaxFreeBlockSize() { return maxBlock; }
  unsigned getFreeContStack() { return 0; }
  unsigned getFreeHeap() { return freeHeap; }
  void wdtFeed() {}
};
extern EspClass ESP;
inline void configTime(const char*, const char*, const char*) {}
inline void analogWriteRange(int) {}
