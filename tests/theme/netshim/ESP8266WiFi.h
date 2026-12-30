// A model of the ESP8266 core's WiFiClient / BearSSL::WiFiClientSecure for the
// theme data client test (tests/theme/test_data_client.cpp). It is a model: a
// reading of the core's source, not the core. What it keeps from the core
// (framework-arduinoespressif8266 3.30102.0 = core 3.1.2,
// libraries/ESP8266WiFi/src):
//  - WiFiClient::clone() is `std::make_unique<WiFiClient>(*this)` (WiFiClient.cpp:102):
//    a COPY of the base class; a derived class that does not override clone()
//    is sliced. The copy constructor shares the socket context (`_client`),
//    but a copy made BEFORE connect() has none: the socket made by connect()
//    is held by the object that connected, so the original never has it.
//  - available() is the socket's buffered byte count; when that is 0 it lets
//    the network stack run (optimistic_yield) and still returns 0
//    (WiFiClient.cpp:246-257).
//  - connected() is `_client && state != CLOSED && (state == ESTABLISHED || available())`
//    (WiFiClient.cpp:324-330); a client that never connected has no `_client`
//    and reports 0 / not connected.
//  - availableForWrite() is the socket's, 0 without one (WiFiClient.cpp:203).
//  - BearSSL::WiFiClientSecure keeps everything in one shared `_ctx`: its copy
//    constructor shares it (WiFiClientSecureBearSSL.h:258), its clone() returns
//    such a copy (:263), and connect(), read(), connected() and the other
//    virtuals all go to `_ctx` (:262-285). So the original and its copy see
//    the same socket, and a setInsecure() on the original holds for the copy.
// The "network" is the scripted Server below: bytes appear at set times.
#pragma once
#include "Arduino.h"
#include <memory>
#include <string>
#include <vector>

struct Segment { uint32_t at; std::string bytes; };   // `at`: ms after connect
struct Server {
  bool accept = true;
  std::vector<Segment> segments;
  uint32_t closeAt = 0xffffffffu;                       // ms after connect: server's FIN
  // The last segment and the server's close land while available() lets the
  // network run, and that call still returns 0 (what the core's available()
  // does with an empty buffer). The socket then reads as closed, with the
  // bytes waiting (measured on a device: the case of #219).
  bool lastLandsInAvailable = false;
  // what the code under test did
  unsigned connects = 0;
  unsigned secureConnects = 0;
  bool mfln = true;
  std::string probeHost;
  unsigned probePort = 0, probeSize = 0, probeMs = 0;
  unsigned probeCost = 0, clients = 0, rx = 0, tx = 0;
  size_t requestBytes = 0;                              // bytes written to a connected socket
  unsigned askedNoSocket = 0;                           // connected() asked of a client that never connected
  void reset() { *this = Server(); }
};
extern Server g_server;

enum TcpState { CLOSED = 0, ESTABLISHED = 4, CLOSE_WAIT = 7 };
struct SocketCtx {                                      // the core's ClientContext
  uint32_t t0 = 0;
  size_t consumed = 0;
  bool stopped = false;
  bool landed = false;                                  // the racing last segment and the close are in
  bool lastIsRacing() const { return g_server.lastLandsInAvailable && !g_server.segments.empty(); }
  std::string arrived() const {
    std::string all;
    for (size_t i = 0; i < g_server.segments.size(); ++i) {
      const Segment& s = g_server.segments[i];
      const bool racing = lastIsRacing() && i + 1 == g_server.segments.size();
      if (racing ? landed : g_now >= t0 + s.at) all += s.bytes;
    }
    return all;
  }
  int getSize() {
    if (stopped) return 0;
    const int waiting = int(arrived().size() - consumed);
    if (waiting == 0 && lastIsRacing() && !landed && g_now >= t0 + g_server.segments.back().at) landed = true;
    return waiting;                                     // this call says 0; the next one sees the bytes
  }
  int read() { std::string a = arrived(); return consumed < a.size() ? (unsigned char)a[consumed++] : -1; }
  size_t read(char* dst, size_t n) {
    std::string a = arrived(); size_t k = 0;
    while (k < n && consumed < a.size()) dst[k++] = a[consumed++];
    return k;
  }
  TcpState state() const {
    if (stopped || landed) return CLOSED;
    return g_now >= t0 + g_server.closeAt ? CLOSE_WAIT : ESTABLISHED;
  }
  int availableForWrite() const { return stopped ? 0 : 2920; }   // two segments of the send window
};

class WiFiClient : public Client {
 public:
  WiFiClient() {}
  WiFiClient(const WiFiClient& other) : ctx_(other.ctx_) { _timeout = other._timeout; }
  virtual ~WiFiClient() {}
  // WiFiClient.cpp:102 -- copies the base class only.
  virtual std::unique_ptr<WiFiClient> clone() const { return std::unique_ptr<WiFiClient>(new WiFiClient(*this)); }
  int connect(IPAddress, uint16_t) override { return 0; }
  int connect(const char*, uint16_t) override {
    ++g_server.connects;
    if (!g_server.accept) return 0;
    sock() = std::make_shared<SocketCtx>();
    sock()->t0 = g_now;
    noteConnect();
    return 1;
  }
  size_t write(uint8_t) override { return write(&scratch_, 1); }
  size_t write(const uint8_t*, size_t n) override {
    if (!sock() || sock()->stopped) return 0;
    g_server.requestBytes += n;
    return n;
  }
  virtual int availableForWrite() { return sock() ? sock()->availableForWrite() : 0; }
  int available() override { return sock() ? sock()->getSize() : 0; }
  int read() override { return available() ? sock()->read() : -1; }
  int read(uint8_t* buf, size_t n) override { return sock() ? int(sock()->read(reinterpret_cast<char*>(buf), n)) : 0; }
  int peek() override { return -1; }
  void stop() override { if (sock()) sock()->stopped = true; }
  uint8_t connected() override {
    if (!sock()) ++g_server.askedNoSocket;                // the question about an object that never connected
    if (!sock() || sock()->state() == CLOSED) return 0;
    return sock()->state() == ESTABLISHED || available();
  }
  operator bool() override { return connected(); }
  void setNoDelay(bool) {}
  size_t readBytes(char* b, size_t n) override { return Client::readBytes(b, n); }
 protected:
  virtual void noteConnect() {}
  // Where this object keeps its socket: its own `_client`. A BearSSL client keeps it in the shared `_ctx`.
  virtual std::shared_ptr<SocketCtx>& sock() { return ctx_; }
  std::shared_ptr<SocketCtx> ctx_;
  uint8_t scratch_ = 0;
};

namespace BearSSL {
struct Session {};
class WiFiClientSecure : public ::WiFiClient {
 public:
  WiFiClientSecure() : shared_(std::make_shared<Shared>()) { ++g_server.clients; }
  // WiFiClientSecureBearSSL.h:258: the copy shares `_ctx`, with its socket and its trust setting.
  WiFiClientSecure(const WiFiClientSecure& rhs) : ::WiFiClient(), shared_(rhs.shared_) { _timeout = rhs._timeout; }
  std::unique_ptr<::WiFiClient> clone() const override { return std::unique_ptr<::WiFiClient>(new WiFiClientSecure(*this)); }
  int connect(const char* host, uint16_t port) override {
    if (!shared_->insecure) return 0;                     // no trust anchors and not insecure: the handshake fails
    g_server.rx = shared_->rx;
    g_server.tx = shared_->tx;
    return ::WiFiClient::connect(host, port);
  }
  using ::WiFiClient::connect;
  void setInsecure() { shared_->insecure = true; }
  static bool probeMaxFragmentLength(const char* host, uint16_t port, uint16_t size);
  void setBufferSizes(int rx, int tx) { shared_->rx = rx; shared_->tx = tx; }
  void setSession(Session*) {}
  void setCiphersLessSecure() {}
 protected:
  struct Shared { std::shared_ptr<SocketCtx> sock; bool insecure = false; int rx = 16384, tx = 512; };
  void noteConnect() override { ++g_server.secureConnects; }
  std::shared_ptr<SocketCtx>& sock() override { return shared_->sock; }
  std::shared_ptr<Shared> shared_;
};
}
struct rst_info { int reason; unsigned epc1, excvaddr; };
#define REASON_EXCEPTION_RST 2
struct WiFiClass { void hostname(const char*) {} int encryptionType(int) { return 0; } };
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
  unsigned freeHeap = 0, maxBlock = 0;                    // set by the test
  unsigned getMaxFreeBlockSize() { return maxBlock; }
  unsigned getFreeContStack() { return 0; }
  unsigned getFreeHeap() { return freeHeap; }
  void wdtFeed() {}
};
extern EspClass ESP;
inline void configTime(const char*, const char*, const char*) {}
inline void analogWriteRange(int) {}

inline bool BearSSL::WiFiClientSecure::probeMaxFragmentLength(const char* host, uint16_t port, uint16_t size) {
  g_server.probeHost = host;
  g_server.probePort = port;
  g_server.probeSize = size;
  g_now += g_server.probeMs;
  ESP.freeHeap -= g_server.probeCost;
  return g_server.mfln;
}
