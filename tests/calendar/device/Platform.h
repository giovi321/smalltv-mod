// Host stand-in for src/Platform.h in test_cal_fetch.cpp: a scripted server
// behind NetClient and HTTPClient, on a fake clock. Only what CalClient.cpp's
// device side names.
#pragma once
#include <Arduino.h>   // tests/fuzz/shim
#include <string>

#include "FakeNet.h"

struct NetClient {
  virtual ~NetClient() {}
  int available() { g_srv.tick(); return (int)(g_srv.arrived - g_srv.pos); }
  size_t readBytes(char* buf, size_t n) {
    size_t k = 0;
    while (k < n && g_srv.pos < g_srv.arrived) buf[k++] = g_srv.body[g_srv.pos++];
    return k;
  }
  // As the ESP8266 core: false once the server has closed, even with bytes left.
  bool connected() { g_srv.tick(); return !g_srv.closed; }
};
struct WiFiClient : NetClient {};
struct SecureClient : NetClient {};
inline SecureClient* platformMakeSecureClient(uint16_t) { return new SecureClient(); }

#define HTTP_CODE_OK 200
#define HTTPC_STRICT_FOLLOW_REDIRECTS 1
class HTTPClient {
 public:
  void setTimeout(uint16_t) {}
  void setReuse(bool) {}
  void useHTTP10(bool) {}
  void setFollowRedirects(int) {}
  void setRedirectLimit(int) {}
  void setUserAgent(const char*) {}
  void addHeader(const char*, const char*) {}
  bool begin(NetClient& c, const String&) { c_ = &c; return true; }
  int GET() { g_srv.gets++; g_srv.pos = 0; return g_srv.code; }
  int getSize() { return g_srv.length == -2 ? (int)g_srv.body.size() : (int)g_srv.length; }
  NetClient& getStream() { return *c_; }
  void end() {}
 private:
  NetClient* c_ = nullptr;
};
