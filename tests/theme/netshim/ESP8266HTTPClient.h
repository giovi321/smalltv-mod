// A model of ESP8266HTTPClient (framework-arduinoespressif8266 3.30102.0 =
// core 3.1.2) as far as the theme data client uses it. A model: a reading of
// the core's source, not the core.
//   begin(client, url)  : `_client = client.clone()`            (ESP8266HTTPClient.cpp:88, :111)
//   connect()           : `_client->connect(host, port)`        (:898)
//   sendHeader()        : `StreamConstPtr(header).sendAll(_client)` (:972). sendAll
//                         writes only what availableForWrite() allows; the
//                         model gives up at once when that is 0 (the core waits
//                         for the stream's timeout first).
//   handleHeaderResponse: `while (connected())` reads header lines with
//                         readStringUntil('\n'); with nothing to read it gives
//                         up after _tcpTimeout of silence        (:979-1083)
//   connected()         : `_client->connected() || _client->available() > 0` (:242-245)
//   getStream()         : `*_client` if connected(), else an empty client (:605)
//   getSize()           : the Content-Length header, else -1
// The ESP32 core (arduino-esp32 3.x HTTPClient.cpp:126) instead does
// `_client = &client` -- no copy. `HTTPClient::storeCopy = false` models that
// (used as the control: same code under test, wrapper kept).
#pragma once
#include "ESP8266WiFi.h"
#define HTTP_CODE_OK 200
#define HTTPC_ERROR_CONNECTION_FAILED (-1)
#define HTTPC_ERROR_SEND_HEADER_FAILED (-2)
#define HTTPC_ERROR_READ_TIMEOUT (-11)
#define HTTPC_ERROR_CONNECTION_LOST (-5)
#define HTTPC_ERROR_NOT_CONNECTED (-4)
// What the model sends as its request: the test checks the server got all of it.
static const char kModelRequest[] = "GET / HTTP/1.0\r\nHost: x\r\nAccept: application/json\r\n\r\n";
class HTTPClient {
 public:
  static bool storeCopy;
  void setTimeout(uint16_t t) { tcpTimeout_ = t; }
  void setReuse(bool) {}
  void useHTTP10(bool) {}
  void addHeader(const char*, const char*) {}
  bool begin(WiFiClient& client, const String& url) {
    int i = url.indexOf(':');
    if (i < 0) return false;
    port_ = url.startsWith("https") ? 443 : 80;
    if (storeCopy) { owned_ = client.clone(); client_ = owned_.get(); } else client_ = &client;
    size_t s = url.indexOf("//") + 2;
    host_ = std::string(url.c_str() + s);
    return true;
  }
  int GET() {
    if (!client_) return HTTPC_ERROR_CONNECTION_FAILED;
    client_->setTimeout(tcpTimeout_);
    if (!client_->connect(host_.c_str(), port_)) return HTTPC_ERROR_CONNECTION_FAILED;
    if (!connected()) return HTTPC_ERROR_NOT_CONNECTED;
    // sendHeader(): the request line and headers through sendAll.
    const char* request = kModelRequest;
    const size_t length = sizeof kModelRequest - 1;
    size_t sent = 0;
    while (sent < length) {
      const int room = client_->availableForWrite();
      if (room <= 0) return HTTPC_ERROR_SEND_HEADER_FAILED;
      const size_t chunk = std::min(size_t(room), length - sent);
      const size_t wrote = client_->write(reinterpret_cast<const uint8_t*>(request) + sent, chunk);
      if (!wrote) return HTTPC_ERROR_SEND_HEADER_FAILED;
      sent += wrote;
    }
    // handleHeaderResponse()
    code_ = -1; size_ = -1;
    uint32_t lastDataTime = millis();
    while (connected()) {
      if (client_->available() > 0) {
        String line = client_->readStringUntil('\n');
        lastDataTime = millis();
        if (line.startsWith("HTTP/1.")) { code_ = atoi(line.c_str() + line.indexOf(' ') + 1); continue; }
        int sep = line.indexOf(':');
        if (sep > 0) {
          String name = line.substring(0, sep), value = line.substring(sep + 1);
          value.trim();
          if (name.equalsIgnoreCase("Content-Length")) size_ = int(value.toInt());
          continue;
        }
        line.trim();
        if (line.isEmpty()) return code_;
      } else {
        if (millis() - lastDataTime > tcpTimeout_) return HTTPC_ERROR_READ_TIMEOUT;
        esp_yield();
      }
    }
    return HTTPC_ERROR_CONNECTION_LOST;
  }
  bool connected() { return client_ && (client_->connected() || client_->available() > 0); }
  WiFiClient& getStream() { if (connected()) return *client_; static WiFiClient empty; return empty; }
  int getSize() { return size_; }
  void end() { if (client_) client_->stop(); }
 private:
  std::unique_ptr<WiFiClient> owned_;
  WiFiClient* client_ = nullptr;
  std::string host_;
  uint16_t port_ = 80, tcpTimeout_ = 5000;
  int code_ = -1, size_ = -1;
};
