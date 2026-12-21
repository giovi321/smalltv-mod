// Stand-ins for the ESP8266 core classes that Platform.h and the ticker name.
// The network is a body the test sets (networkBody()), as in tests/radar/shim.
#pragma once
#include "Arduino.h"
#include <memory>
struct IPAddress { operator uint32_t() const { return 0; } };
struct rst_info { int reason; unsigned epc1, excvaddr; };
#define REASON_EXCEPTION_RST 2
inline Stream*& networkBody() { static Stream* body = nullptr; return body; }
inline unsigned& connectCount() { static unsigned n = 0; return n; }
class WiFiClient : public Client {
 public:
  virtual ~WiFiClient() {}
  int connect(const char*, uint16_t) override { ++connectCount(); return 1; }
  int read() override { return networkBody() ? networkBody()->read() : -1; }
  int read(uint8_t* out, size_t n) override { return networkBody() ? (int)networkBody()->readBytes((char*)out, n) : -1; }
  int peek() override { return networkBody() ? networkBody()->peek() : -1; }
  int available() override { return networkBody() ? networkBody()->available() : 0; }
};
namespace BearSSL {
struct Session {};
struct WiFiClientSecure : WiFiClient {
  void setInsecure() {}
  void setBufferSizes(int, int) {}
  void setSession(Session*) {}
  void setCiphersLessSecure() {}
  static bool probeMaxFragmentLength(const char*, unsigned, unsigned) { return true; }
};
}
struct WiFiClass { void hostname(const char*) {} int encryptionType(int) { return 0; }
  int hostByName(const char*, IPAddress&, uint32_t) { return 0; } };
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
  unsigned maxBlock = 100000;
  unsigned freeHeap = 100000;
  unsigned getMaxFreeBlockSize() { return maxBlock; }
  unsigned getFreeContStack() { return 0; }
  unsigned getFreeHeap() { return freeHeap; }
  void wdtFeed() {}
};
extern EspClass ESP;
inline void configTime(const char*, const char*, const char*) {}
inline void analogWriteRange(int) {}
