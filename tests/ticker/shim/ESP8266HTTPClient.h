// HTTPClient as the ticker uses it: begin(), GET() and getStream(). The reply
// is the body the test put in networkBody(); the status code is httpStatus().
#pragma once
#include "ESP8266WiFi.h"
#define HTTP_CODE_OK 200
#define HTTPC_ERROR_CONNECTION_FAILED (-1)
#define HTTPC_STRICT_FOLLOW_REDIRECTS 1
inline int& httpStatus() { static int status = 200; return status; }
inline unsigned& httpRequests() { static unsigned n = 0; return n; }
class HTTPClient {
 public:
  void useHTTP10(bool) {}
  void setTimeout(unsigned) {}
  void setReuse(bool) {}
  bool begin(Client& c, const String&) { client_ = &c; return true; }
  void addHeader(const char*, const char*) {}
  void setUserAgent(const char*) {}
  void setFollowRedirects(unsigned) {}
  int GET() { client_->connect("feed", 80); ++httpRequests(); return httpStatus(); }
  Client& getStream() { return *client_; }
  void end() {}
 private:
  Client* client_ = nullptr;
};
