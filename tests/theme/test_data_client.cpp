// The theme data fetch on the ESP8266 (src/features/theme/ThemeDataClient.cpp):
// a reply that arrives in pieces, and the 3 s deadline over the headers.
//
// The HTTP client of the ESP8266 core does not keep the client it is given:
// HTTPClient::begin(WiFiClient&, url) stores client.clone()
// (ESP8266HTTPClient.cpp:88, :111, core 3.1.2). A BoundedClient without a
// clone() is copied as a plain WiFiClient, so the copy has no deadline checks,
// and BodyStream asked the original object, which never connected, whether the
// socket was still open.
//
// This builds the REAL ThemeDataClient.cpp (the SMALLTV_ESP8266 path, 32-bit)
// and calls the real startThemeDataFetch(). The network is a MODEL of core
// 3.1.2 (tests/theme/netshim), written from the core's source: it is a reading
// of the core, not the core, and it has not been checked on a device. Each
// reply has a 1,400-byte body and a Content-Length. The CONTROL cases use the
// ESP32 core's behaviour (HTTPClient keeps a pointer, no copy) on the same
// source: they pass with or without the fix, so a red case is the clone and
// not the model.
#include "Platform.h"
#include "netshim/harness.h"

static const std::string kUrl = "http://weather.example.invalid/v1/forecast";

struct Case {
  const char* name;
  std::vector<Segment> segments;
  bool storeCopy;            // true: the ESP8266 core (a copy), false: the ESP32 core (a pointer)
  bool expectOk;
  uint32_t maxElapsed;
  bool lastLands = false;    // the last bytes and the close land inside available()
  const char* url = kUrl.c_str();
  unsigned secure = 0;       // TLS connects expected
};

static void scenario(const Case& c) {
  g_server.reset();
  g_server.segments = c.segments;
  g_server.closeAt = c.segments.empty() ? 0 : c.segments.back().at + 5;   // the server closes after its last bytes (HTTP/1.0)
  g_server.lastLandsInAvailable = c.lastLands;
  g_now += 100000;                                           // far from the last run
  HTTPClient::storeCopy = c.storeCopy;
  ESP.freeHeap = 30000; ESP.maxBlock = 8000;
  Result r = runFetch(c.url);
  std::printf("[%s] core=%s outcome=%s value=%s elapsed=%ums asked-the-never-connected-client=%u request-bytes=%u\n", c.name,
              c.storeCopy ? "esp8266(copy)" : "esp32(pointer)", lastName(r.last), r.value.c_str(), r.elapsed,
              g_server.askedNoSocket, unsigned(g_server.requestBytes));
  CHECK(r.ok == c.expectOk, "[%s] expected %s, got %s", c.name, c.expectOk ? "Ok" : "Failed", lastName(r.last));
  if (c.expectOk) {
    CHECK(r.value == "21.5", "[%s] value '%s'", c.name, r.value.c_str());
    CHECK(g_server.requestBytes == sizeof kModelRequest - 1, "[%s] the server got %u request bytes", c.name,
          unsigned(g_server.requestBytes));
  }
  CHECK(r.elapsed <= c.maxElapsed, "[%s] took %u ms, limit %u ms", c.name, r.elapsed, c.maxElapsed);
  CHECK(g_server.secureConnects == c.secure, "[%s] %u TLS connects, expected %u", c.name, g_server.secureConnects, c.secure);
}

int main() {
  const std::string body = reply(1400);                      // a weather-sized reply
  const std::string head = headers(body.size());
  const uint32_t Deadline = smalltv::DataTimeoutMs;
  // Segments: {ms after connect, bytes}.
  // S1: headers and the whole body in one burst.
  const std::vector<Segment> oneBurst = {{0, head + body}};
  // S2: headers and the first 600 bytes, a gap of 40 ms, the rest.
  const std::vector<Segment> twoReads = {{0, head + body.substr(0, 600)}, {40, body.substr(600)}};
  // S3: the headers alone, then the body 30 ms later.
  const std::vector<Segment> bodyLater = {{0, head}, {30, body}};
  // S4: a header line every 2.5 s: never idle for 3 s, but 10 s in all.
  const std::vector<Segment> trickle = {{0, "HTTP/1.0 200 OK\r\n"}, {2500, "X-A: 1\r\n"}, {5000, "X-B: 1\r\n"},
                                        {7500, "Content-Length: " + std::to_string(body.size()) + "\r\n"}, {10000, "\r\n" + body}};
  // S6: the reply cut into 536-byte pieces (the ESP8266 lwIP default MSS), the
  // headers in the first, a piece every 2 ms.
  std::vector<Segment> mss;
  {
    const std::string all = head + body;
    uint32_t at = 0;
    for (size_t i = 0; i < all.size(); i += 536, at += 2) mss.push_back({at, all.substr(i, 536)});
  }
  // S5: the headers and the first 600 bytes at once, the rest `gap` ms later (0: no gap at all).
  auto split = [&](uint32_t gap) { return std::vector<Segment>{{0, head + body.substr(0, 600)}, {gap, body.substr(600)}}; };
  // R: a 322-byte reply (what #219 saw on a device) whose last bytes and close land while
  // available() lets the network run: that call says 0, then the socket reads as closed with
  // the bytes waiting. The 322 bytes must still be read whole.
  const std::string small = reply(322);
  const std::vector<Segment> raceBody = {{0, headers(small.size())}, {0, small}};
  const std::vector<Segment> raceNoLength = {{0, headers(small.size(), false)}, {0, small}};
  const std::vector<Segment> raceAfterGap = {{0, headers(small.size()) + small.substr(0, 100)}, {40, small.substr(100)}};

  std::printf("== ThemeDataClient.cpp on the ESP8266 core model (begin() copies the client) ==\n");
  scenario({"S1 one burst", oneBurst, true, true, Deadline});
  scenario({"S2 headers + 600 bytes, the rest 40 ms later", twoReads, true, true, Deadline});
  scenario({"S3 headers, then the body 30 ms later", bodyLater, true, true, Deadline});
  scenario({"S4 one header line every 2.5 s", trickle, true, false, Deadline + 500});
  scenario({"S6 536-byte pieces, 2 ms apart", mss, true, true, Deadline});
  for (uint32_t gap : {0u, 1u, 2u, 5u, 40u, 500u, 2000u}) {
    char name[64];
    std::snprintf(name, sizeof name, "S5 two pieces, gap %u ms", gap);
    scenario({name, split(gap), true, true, Deadline});
  }
  scenario({"R1 322 bytes, last bytes and close land in available()", raceBody, true, true, Deadline, true});
  scenario({"R2 the same, no Content-Length (read to the close)", raceNoLength, true, true, Deadline, true});
  scenario({"R3 two pieces 40 ms apart, the last lands in available()", raceAfterGap, true, true, Deadline, true});
  // https: the BearSSL client's copy shares the whole TLS context with the original, so the pieces
  // were never a problem there; the deadline over the headers was lost all the same.
  scenario({"T1 https, two pieces 40 ms apart", split(40), true, true, Deadline, false, "https://weather.example.invalid/v1/forecast", 1});
  scenario({"T2 https, one header line every 2.5 s", trickle, true, false, Deadline + 500, false, "https://weather.example.invalid/v1/forecast", 1});

  std::printf("== CONTROL: same source, HTTPClient keeps the pointer (arduino-esp32 behaviour) ==\n");
  scenario({"C1 one burst", oneBurst, false, true, Deadline});
  scenario({"C2 headers + 600 bytes, the rest 40 ms later", twoReads, false, true, Deadline});
  scenario({"C3 headers, then the body 30 ms later", bodyLater, false, true, Deadline});
  scenario({"C4 one header line every 2.5 s", trickle, false, false, Deadline + 500});
  scenario({"C6 536-byte pieces, 2 ms apart", mss, false, true, Deadline});
  scenario({"C5 two pieces, gap 2000 ms", split(2000), false, true, Deadline});
  scenario({"C7 322 bytes, last bytes and close land in available()", raceBody, false, true, Deadline, true});

  std::printf("RESULT: %d checks, %d failed\n", g_checks, g_failed);
  return g_failed ? 1 : 0;
}
