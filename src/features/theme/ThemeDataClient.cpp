#include "ThemeDataClient.h"
#if WITH_THEME
#include "Platform.h"
#if defined(SMALLTV_ESP8266)
#include "TlsGate.h"
#else
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#endif
#include <new>

namespace {
// The fetch's deadline: `limitMs` from its start (smalltv::dataTimeoutMs), or
// a cancel.
struct Deadline {
  smalltv::DataFetch& request;
  const uint32_t limitMs;
  uint32_t started = millis();
  Deadline(smalltv::DataFetch& r, uint32_t limit) : request(r), limitMs(limit) {}
  bool expired() const {
    return request.cancelled() || uint32_t(millis() - started) >= limitMs;
  }
};

// HTTPClient's timeout is an idle timeout, including for header parsing. Stop
// its transport at the overall deadline too, so trickling headers cannot keep
// the worker alive indefinitely. No other task touches this socket.
template <class Transport>
class BoundedClient : public Transport {
 public:
  explicit BoundedClient(Deadline& deadline) : deadline_(deadline) {}
  using Transport::connect;
  // ESP8266's Client has no connect(host,port,timeout) overload; allowed()
  // already bounds every socket call regardless, so the missing explicit
  // connect timeout costs nothing there.
#if defined(SMALLTV_ESP8266)
  int connect(const char* host, uint16_t port) override {
    if (!allowed()) return 0;
    int result = Transport::connect(host, port);
    return allowed() ? result : 0;
  }
#else
  int connect(const char* host, uint16_t port, int32_t timeout) override {
    if (!allowed()) return 0;
    int result = Transport::connect(host, port, timeout);
    return allowed() ? result : 0;
  }
#endif
#if defined(SMALLTV_ESP8266)
  // The ESP8266 HTTPClient does not keep the client it is given: begin()
  // stores client.clone() (core 3.1.2). WiFiClient::clone() would copy only
  // the plain base of this class, without the deadline. The copy shares the
  // socket, and so the availableForWrite() the request is sent by.
  std::unique_ptr<WiFiClient> clone() const override {
    return std::unique_ptr<WiFiClient>(new BoundedClient(*this));
  }
#endif
  int available() override { return allowed() ? Transport::available() : 0; }
  uint8_t connected() override { return allowed() ? Transport::connected() : 0; }
  int read() override { return allowed() ? Transport::read() : -1; }
  int read(uint8_t* buffer, size_t count) override { return allowed() ? Transport::read(buffer, count) : -1; }
  size_t write(uint8_t byte) override { return write(&byte, 1); }
  size_t write(const uint8_t* buffer, size_t count) override { return allowed() ? Transport::write(buffer, count) : 0; }
 private:
  bool allowed() {
    if (!deadline_.expired()) return true;
    Transport::stop();
    // Also end Stream::readStringUntil's internal timedRead after cancellation.
    this->setTimeout(1);
    return false;
  }
  Deadline& deadline_;
};

// After GET(), read the body through HTTPClient's stream (the same pattern
// StockClient and OtaUpdate use): HTTPClient owns the response from that
// point, and on ESP8266 the raw client behind it never yields body bytes, so
// every theme-data fetch failed at the body-read stage despite HTTP 200.
//
// connected() asks the stream the body is read from. On ESP8266 HTTPClient
// connects and reads through its own copy of the client (begin() stores
// client.clone()). The object given to begin() has no socket of its own when it
// is a plain WiFiClient: it always says "closed".
struct BodyStream {
  Client& stream;
  Deadline& deadline;
  uint32_t now() const { return millis(); }
  bool cancelled() const { return deadline.expired(); }
  int available() { return stream.available(); }
  bool connected() { return stream.connected(); }
  int read(uint8_t* buffer, size_t count) { return (int)stream.readBytes(buffer, count); }
  void idle() { delay(1); }
};

// How a fetch ended, for the status (ThemeData.h, FetchStats).
enum class Outcome { Ok, Refused, Failed };
smalltv::FetchStats g_fetchStats;
void noteFetch(Outcome outcome) { g_fetchStats.note(static_cast<int>(outcome)); }

#if defined(SMALLTV_ESP8266)
// Keep only a yes. A dropped connection also gives a no, and the full
// receive buffer will not fit the standard image. Try again on the source's
// normal retry schedule. One theme's worth of entries, shared across rotations.
struct MflnEntry {
  char host[48];
  uint16_t port;   // zero when unused
  uint8_t connectFails;

  void note(int code) {
    // As for Yahoo (#254), one failed connect may just be a timeout.
    if (code == HTTPC_ERROR_CONNECTION_FAILED && ++connectFails < 3) return;
    connectFails = 0;
    if (code < 0) port = 0;
  }
};
MflnEntry g_mfln[smalltv::MaxDataSources] = {};

MflnEntry* cachedMfln(const std::string& host, uint16_t port) {
  for (auto& entry : g_mfln) if (entry.port == port && host == entry.host) return &entry;
  return nullptr;
}

MflnEntry* rememberMfln(const std::string& host, uint16_t port) {
  // Bound the RAM cost. Probe longer names every time rather than truncate.
  if (host.size() >= sizeof g_mfln[0].host) return nullptr;
  static uint8_t next = 0;
  auto& entry = g_mfln[next];
  next = (next + 1) % smalltv::MaxDataSources;
  memcpy(entry.host, host.c_str(), host.size() + 1);
  entry.port = port;
  entry.connectFails = 0;
  return &entry;
}

// tlsHeapReady() can unload the theme making this request. Use its limits
// here without releasing anything. The measured handshake cost includes
// BearSSL's 1,496 B validator even with setInsecure() (#244).
bool themeTlsRoom(uint16_t rx) {
  // The stack thunk is the largest allocation at 512 B. At full size the
  // receive buffer itself needs 16,384 B plus 325 B and allocator overhead.
  const uint32_t block = rx == 512 ? TLS_LARGEST_BLOCK : 17000;
  return ESP.getFreeHeap() >= rx + TLS_HANDSHAKE_COST + WifiReserveFreeHeap && platformMaxFreeBlock() >= block;
}
#endif

// The request and the parse in one call: the reply goes from the socket
// straight into the filtered parse (readDataValues), so it is never held as a
// string. The network objects stay alive for the parse; they hold the heap
// FetchMeasuredCost counts (the largest real fetch measured took 3,120 B in all,
// the parse included; a reply of 2,048 B took 4,392 B, so it can go about 1.3 KB
// into the reserve), and the parse takes at most DataParseBudget of that.
__attribute__((noinline)) Outcome fetchValues(smalltv::DataFetch& request) {
  if (request.cancelled()) return Outcome::Failed;
  const bool https = request.source.url.rfind("https://", 0) == 0;
  // 3 s, or 10 s for HTTPS on the ESP32 boards, where the fetch has a task of
  // its own (ThemeData.h). The connect, handshake and idle timeouts below and
  // the read of the reply all take this one value.
  const uint32_t timeoutMs = smalltv::dataTimeoutMs(https);
  Deadline deadline(request, timeoutMs);
  std::unique_ptr<NetClient> client;
#if defined(SMALLTV_ESP8266)
  MflnEntry* entry = nullptr;
#endif
  if (https) {
#if defined(SMALLTV_ESP8266)
    // The probe opens its own socket. Check before it and again afterwards,
    // even on a yes. Unlike Yahoo, an arbitrary source can send full records.
    if (!themeTlsRoom(512)) return Outcome::Refused;
    uint16_t port = 443;
    const std::string host = smalltv::urlHost(request.source.url, &port);
    if (host.empty() || !port) return Outcome::Failed;
    entry = cachedMfln(host, port);
    uint16_t rx = 512;
    if (!entry) {
      if (SecureClient::probeMaxFragmentLength(host.c_str(), port, 512)) entry = rememberMfln(host, port);
      else rx = 16384;
    }
    if (!themeTlsRoom(rx)) return Outcome::Refused;
    if (deadline.expired()) return Outcome::Failed;
#else
    if (ESP.getFreeHeap() < 18000) return Outcome::Refused;
#endif
    auto secure = new(std::nothrow) BoundedClient<SecureClient>(deadline);
    if (!secure) return Outcome::Failed;
    // HTTPS reaches this path only after the manifest explicitly opted in.
    secure->setInsecure();
#if defined(SMALLTV_ESP8266)
    secure->setBufferSizes(rx, 512);
#else
    secure->setHandshakeTimeout(timeoutMs / 1000);
#endif
    client.reset(secure);
  } else client.reset(new(std::nothrow) BoundedClient<WiFiClient>(deadline));
  if (!client) return Outcome::Failed;
  // ESP8266's WiFiClient/HTTPClient have no separate connect-phase timeout;
  // Deadline (via BoundedClient::allowed()) already bounds every socket call
  // on every platform, so these are ESP32-only belt-and-suspenders.
#if !defined(SMALLTV_ESP8266)
  client->setConnectionTimeout(timeoutMs);
#endif
  HTTPClient http;
#if !defined(SMALLTV_ESP8266)
  http.setConnectTimeout(timeoutMs);
#endif
  http.setTimeout(timeoutMs);
  http.setReuse(false);
  http.useHTTP10(true);
  if (!http.begin(*client, request.source.url.c_str())) return Outcome::Failed;
  http.addHeader("Accept", "application/json");
  const int code = http.GET();
#if defined(SMALLTV_ESP8266)
  if (entry) entry->note(code);
#endif
  if (code != HTTP_CODE_OK || deadline.expired()) return Outcome::Failed;
#if defined(SMALLTV_ESP8266)
  // The network objects are up now, so the heap that is free is what the parse
  // has. The allocator keeps the parse inside DataParseBudget; refuse when
  // that much is not there rather than let a failed allocation restart the
  // device. The source keeps its old values.
  if (ESP.getFreeHeap() < smalltv::FetchParseHeap) return Outcome::Refused;
#endif
  BodyStream stream{http.getStream(), deadline};
  bool shortRead = false;
  const bool complete = smalltv::readDataValues(stream, http.getSize(), request.source, request.values, smalltv::DataParseBudget, timeoutMs, &shortRead);
  http.end();
#if defined(SMALLTV_ESP8266)
  // A record too large for the buffer can cut a reply short (#140).
  // Invalid JSON in a complete reply says nothing about the TLS transport.
  if (entry && shortRead) entry->port = 0;
#endif
  return complete && !request.cancelled() ? Outcome::Ok : Outcome::Failed;
}
bool fetchThemeSource(smalltv::DataFetch& request) {
  const Outcome outcome = fetchValues(request);
  if (!request.cancelled()) noteFetch(outcome);   // a fetch dropped by a theme change says nothing
  return outcome == Outcome::Ok;
}
#if !defined(SMALLTV_ESP8266)
void runFetch(void* parameter) {
  {
    std::unique_ptr<std::shared_ptr<smalltv::DataFetch>> context(
        static_cast<std::shared_ptr<smalltv::DataFetch>*>(parameter));
    auto request = std::move(*context);
    context.reset();
    request->finish(fetchThemeSource(*request));
  } // release every C++ object before FreeRTOS deletes the task's stack
  vTaskDelete(nullptr);
}
#endif
}

const smalltv::FetchStats& themeFetchStats() { return g_fetchStats; }
void themeFetchNote(int outcome) { g_fetchStats.note(outcome); }

#if defined(SMALLTV_ESP8266)
// The gate of startThemeDataFetch below, with `extra` more bytes taken: free heap and the largest block
// both that much higher (the same two limits, so the two never drift apart).
bool themeFetchRoom(uint32_t extra) {
  return ESP.getFreeHeap() >= smalltv::FetchFreeHeap + extra && platformMaxFreeBlock() >= smalltv::FetchLargestBlock + extra;
}
// No FreeRTOS on this chip: run the bounded fetch synchronously on the
// caller's own stack, the same "one blocking call per main-loop tick"
// pattern the ticker and radar clients already use here. Deadline (inside
// fetchThemeSource) already bounds this to DataTimeoutMs (HTTPS too: dataTimeoutMs) plus body-read
// time, the same order of magnitude a TLS handshake already costs this
// chip elsewhere.
bool startThemeDataFetch(const std::shared_ptr<smalltv::DataFetch>& request) {
  // Short of heap the fetch is refused rather than started: a failed
  // allocation in the HTTP client would restart the device.
  if (ESP.getFreeHeap() < smalltv::FetchFreeHeap || platformMaxFreeBlock() < smalltv::FetchLargestBlock) {
    noteFetch(Outcome::Refused);
    return false;
  }
  request->finish(fetchThemeSource(*request));
  return true;
}
#else
constexpr uint32_t StackBytes = 8192;   // the stack of the fetch task
// An HTTPS fetch on an SDC2 (ESP32-C2) left 10,756 B of 61 KB free at its low
// point, so it needs about 50 KB with the task's stack; one started with 51 KB
// free restarted the board (#264). 50 KB plus 8 KB of margin, and one block
// for mbedTLS's 16 KB receive buffer with its header.
constexpr uint32_t HttpsFreeHeap = 58000;
constexpr uint32_t HttpsLargestBlock = 17000;
// The gate of startThemeDataFetch below, with `extra` more bytes taken.
bool themeFetchRoom(uint32_t extra) { return ESP.getFreeHeap() >= StackBytes + 18000 + extra; }
bool startThemeDataFetch(const std::shared_ptr<smalltv::DataFetch>& request) {
  // Short of heap, or of what the task needs, the fetch is refused and
  // counted, like on the ESP8266 (fetchRefused in /api/status).
  if (ESP.getFreeHeap() < StackBytes + 18000) {
    noteFetch(Outcome::Refused);
    return false;
  }
  // HTTPS takes far more here (mbedTLS and its 16 KB receive buffer): refuse
  // below what a working fetch was seen to need, rather than restart (#264).
  if (request->source.url.rfind("https://", 0) == 0 &&
      (ESP.getFreeHeap() < HttpsFreeHeap || platformMaxFreeBlock() < HttpsLargestBlock)) {
    noteFetch(Outcome::Refused);
    return false;
  }
  auto context = new(std::nothrow) std::shared_ptr<smalltv::DataFetch>(request);
  if (!context) {
    noteFetch(Outcome::Refused);
    return false;
  }
  if (xTaskCreate(runFetch, "theme-json", StackBytes, context, 1, nullptr) != pdPASS) {
    delete context;
    noteFetch(Outcome::Refused);
    return false;
  }
  return true;
}
#endif
#endif
