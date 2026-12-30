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
#include "TlsGate.h"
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

// ---- The heap gate: what is free before a fetch may start ----
// The floor is the Wi-Fi reserve plus what a fetch costs. 3,120 B is the largest drop of free heap
// measured during a real fetch on a device (a weather theme with 36 layers, real replies with headers
// of 165 to 493 B, 5 fetches). A reply near the 2,048 B limit measured 4,392 B, so one that starts
// right at the floor can go about 1.3 KB (4,392 - 3,120 = 1,272 B) into the reserve while it is read.
static const uint32_t kMeasuredFetchCost = 3120;
static const uint32_t kFloor = 5120 + 3120;                  // 8,240 B

struct GateRun {
  bool started = false;
  bool finished = false;
  bool success = false;
  unsigned refused = 0;                                      // fetchRefused: the count that moved
  int last = 0;
  unsigned connects = 0;
  size_t requestBytes = 0;
  std::string value;
  std::shared_ptr<smalltv::DataFetch> request;
};
static GateRun gateRun(unsigned freeHeap, unsigned maxBlock, const std::string& url = kUrl,
                       bool mfln = true, unsigned probeCost = 0, unsigned probeMs = 0) {
  const std::string body = reply(550);
  g_server.reset();
  g_server.segments = {{0, headers(body.size()) + body}};
  g_server.closeAt = 5;
  g_server.mfln = mfln;
  g_server.probeCost = probeCost;
  g_server.probeMs = probeMs;
  g_now += 100000;
  HTTPClient::storeCopy = true;
  ESP.freeHeap = freeHeap; ESP.maxBlock = maxBlock;
  GateRun g;
  g.request = std::make_shared<smalltv::DataFetch>(oneSource(url), 0);
  const unsigned refusedBefore = themeFetchStats().refused;
  g.started = startThemeDataFetch(g.request);
  g.finished = g.request->finished();
  g.success = g.request->success;
  g.refused = themeFetchStats().refused - refusedBefore;
  g.last = themeFetchStats().last;
  g.connects = g_server.connects;
  g.requestBytes = g_server.requestBytes;
  for (const auto& v : g.request->values) if (v.key == "w.t") g.value = v.value;
  return g;
}
// #240, #244: the HTTP floor alone cannot pay for BearSSL. A refusal must
// be counted just once and must precede even the secure client's constructor.
static void testHttpsGate() {
  const std::string url = "https://gate.example.invalid/v1/forecast";
  const unsigned floor = WifiReserveFreeHeap + TLS_HANDSHAKE_COST + 512;
  auto refused = [](const GateRun& g) {
    CHECK(g.finished && !g.success && g.last == 2 && g.refused == 1, "last %s, refused %u", lastName(g.last), g.refused);
    CHECK(!g_server.clients && !g.connects && !g.requestBytes, "a refused fetch built a client or sent a request");
  };
  refused(gateRun(18000, 8000, url));
  refused(gateRun(40000, 1536, url));
  refused(gateRun(floor - 1, 8000, url));
  CHECK(g_server.probeHost.empty(), "short of heap: the probe ran");
  refused(gateRun(40000, TLS_LARGEST_BLOCK - 1, url));
  CHECK(g_server.probeHost.empty(), "short of a block: the probe ran");

  GateRun g = gateRun(floor, TLS_LARGEST_BLOCK, url);
  CHECK(g.success && !g.refused && g_server.rx == 512 && g_server.tx == 512, "MFLN: rx %u tx %u", g_server.rx, g_server.tx);
  CHECK(g_server.probeHost == "gate.example.invalid" && g_server.probePort == 443 && g_server.probeSize == 512,
        "the probe missed the data host");
  refused(gateRun(floor, 8000, "https://cost.example/", true, 1));   // even a yes may have used heap
  CHECK(!g_server.probeHost.empty(), "expected a probe");
  refused(gateRun(30000, 20000, "https://user:pass@other.example:8443/path:456", false));
  CHECK(g_server.probeHost == "other.example" && g_server.probePort == 8443, "the probe missed the explicit port");
  refused(gateRun(60000, 8000, "https://full.example/", false));
  g = gateRun(60000, 20000, "https://full.example/", false);
  CHECK(g.success && !g.refused && g_server.rx == 16384, "full records with room: rx %u", g_server.rx);
  g = gateRun(30000, 8000, "https://slow.example/", true, 0, smalltv::DataTimeoutMs);
  CHECK(g.last == 3 && !g.refused && !g_server.clients, "the probe used up the deadline");
}
static void testMflnCache() {
  const std::string url = "https://one.example/a";
  auto fetch = [](const std::string& u, bool probe) {
    const GateRun g = gateRun(30000, 8000, u);
    CHECK(g.success && g.connects == 1 && g_server.rx == 512, "fetch failed: %s", u.c_str());
    CHECK(!g_server.probeHost.empty() == probe, "%s: expected probe %d", u.c_str(), probe);
  };
  fetch(url, true);
  fetch("https://ONE.example:443/b", false);
  fetch("https://one.example:8443/a", true);
  fetch("https://two.example/a", true);
  fetch("https://three.example/a", true);
  fetch(url, false);
  fetch("https://four.example/a", true);
  fetch(url, true);   // oldest of four replaced
  CHECK(gateRun(18000, 8000, url).refused == 1 && !g_server.clients, "cached yes bypassed heap check");
  CHECK(gateRun(30000, 6000, url).refused == 1 && !g_server.clients, "cached yes bypassed block check");
  fetch(url, false);
  g_server.reset();
  g_server.segments = {{0, "HTTP/1.0 404 Not Found\r\n\r\n"}};
  CHECK(!runFetch(url).ok, "HTTP error passed");
  fetch(url, false);
  // A dropped connection says nothing about MFLN (#254). Count consecutive
  // failures for this host and port only. A successful connect starts over.
  auto drop = [&]() {
    g_server.reset();
    g_server.accept = false;
    CHECK(!runFetch(url).ok && g_server.probeHost.empty() && g_server.connects == 1, "expected cached connect failure");
  };
  drop();
  fetch(url, false);
  drop();
  drop();
  fetch("https://one.example:8443/a", true);
  drop();
  fetch(url, true);
  fetch("https://one.example:8443/a", false);

  g_server.reset();
  g_server.segments = {{0, headers(4) + "oops"}};
  g_server.closeAt = 5;
  CHECK(!runFetch(url).ok, "invalid JSON passed");
  fetch(url, false);
  g_server.reset();
  g_server.segments = {{0, headers(550) + "{"}};
  g_server.closeAt = 5;
  CHECK(!runFetch(url).ok, "short body passed");
  fetch(url, true);
  g_server.reset();
  g_server.closeAt = 1;
  CHECK(!runFetch(url).ok, "lost headers passed");
  fetch(url, true);

  const std::string prefix = "https://" + std::string(47, 'a');
  fetch(prefix + "/", true);
  fetch(prefix + "b/", true);
  fetch(prefix + "b/", true);
  fetch(prefix + "/", false);

  // The full buffer will not fit the standard image. A temporary outage
  // must not lock a source out once the network is back.
  const std::string full = "https://no.example/";
  for (int i = 0; i < 4; ++i) {
    CHECK(gateRun(30000, 8000, full, false).refused == 1 && !g_server.probeHost.empty() && !g_server.clients, "miss %d", i);
  }
  fetch(full, true);
  fetch(full, false);
}
static void testTheFloorIsTheReservePlusTheMeasuredCost() {
  // The floor is built from the reserve, so a change of the reserve moves it. The numbers are pinned here:
  // 5,120 B of reserve (WifiReserve.h) and 3,120 B of cost make 8,240 B. A source with a "location" URL
  // asks for UrlFillRoom (217 B) more, so it needs 8,457 B (9,729 B before).
  CHECK(WifiReserveFreeHeap == 5120, "the reserve is %u B", unsigned(WifiReserveFreeHeap));
  CHECK(smalltv::FetchFreeHeap == WifiReserveFreeHeap + kMeasuredFetchCost, "FetchFreeHeap is %u B, the reserve and the measured cost make %u B",
        unsigned(smalltv::FetchFreeHeap), unsigned(WifiReserveFreeHeap + kMeasuredFetchCost));
  CHECK(smalltv::FetchFreeHeap == kFloor, "FetchFreeHeap is %u B, expected %u B", unsigned(smalltv::FetchFreeHeap), unsigned(kFloor));
  CHECK(smalltv::UrlFillRoom == 217, "UrlFillRoom is %u B, expected 217 B", unsigned(smalltv::UrlFillRoom));
  CHECK(smalltv::FetchFreeHeap + smalltv::UrlFillRoom == 8457, "a source with a location URL needs %u B, expected 8457 B",
        unsigned(smalltv::FetchFreeHeap + smalltv::UrlFillRoom));
  // The block limit and the parse limit are not changed by the measurement (see the report).
  CHECK(smalltv::FetchLargestBlock == 1536 && smalltv::FetchParseHeap == 2048, "block %u B, parse %u B", unsigned(smalltv::FetchLargestBlock),
        unsigned(smalltv::FetchParseHeap));
}
static void testOneByteUnderTheFloorIsRefused() {
  const GateRun g = gateRun(kFloor - 1, 8000);
  std::printf("[floor-1] free %u B: started=%d refused=%u last=%s connects=%u request-bytes=%u\n", unsigned(kFloor - 1), g.started, g.refused,
              lastName(g.last), g.connects, unsigned(g.requestBytes));
  CHECK(!g.started, "a fetch with %u B free started", unsigned(kFloor - 1));
  CHECK(g.refused == 1 && g.last == 2, "refused count %u, last %s", g.refused, lastName(g.last));
  CHECK(g.connects == 0 && g.requestBytes == 0, "nothing is sent: %u connects, %u bytes", g.connects, unsigned(g.requestBytes));
  CHECK(g.value.empty(), "a refused fetch has a value '%s'", g.value.c_str());
  // The mode ends the request as a failed one (ThemeMode.cpp: request->finish(false)): the old values stay and the
  // source is tried again after 1 minute, then 2, 4 and 8, then at its interval.
  g.request->finish(false);
  std::vector<smalltv::ThemeValue> all = {{"w.t", "19.0"}};
  smalltv::DataAges ages;
  ages.reset(1);
  CHECK(!smalltv::collectFetch(*g.request, ages, all) && all.size() == 1 && all[0].value == "19.0", "the old value stays");
  uint8_t tries = 0;
  CHECK(smalltv::fetchWaitMs(900, false, tries) == 60000, "a refused fetch is tried again after one minute");
}
static void testTheFloorItselfRuns() {
  const GateRun g = gateRun(kFloor, 8000);
  std::printf("[floor] free %u B: started=%d success=%d refused=%u last=%s value=%s\n", unsigned(kFloor), g.started, g.success, g.refused,
              lastName(g.last), g.value.c_str());
  CHECK(g.started && g.finished && g.success, "a fetch with %u B free did not run", unsigned(kFloor));
  CHECK(g.refused == 0 && g.last == 1, "refused count %u, last %s", g.refused, lastName(g.last));
  CHECK(g.value == "21.5", "value '%s'", g.value.c_str());
  CHECK(g.connects == 1 && g.requestBytes == sizeof kModelRequest - 1, "%u connects, %u request bytes", g.connects, unsigned(g.requestBytes));
}
static void testTheBlockLimitStaysWhereItWas() {
  const GateRun small = gateRun(30000, smalltv::FetchLargestBlock - 1);
  CHECK(!small.started && small.refused == 1 && small.connects == 0 && small.requestBytes == 0, "a block of %u B is refused",
        unsigned(smalltv::FetchLargestBlock - 1));
  const GateRun fits = gateRun(30000, smalltv::FetchLargestBlock);
  CHECK(fits.started && fits.success && fits.refused == 0, "a block of %u B runs", unsigned(smalltv::FetchLargestBlock));
  // Plenty of heap and a block, but the heap short of the floor: the heap decides.
  const GateRun shortHeap = gateRun(kFloor - 1, 30000);
  CHECK(!shortHeap.started && shortHeap.refused == 1, "started=%d refused=%u", shortHeap.started, shortHeap.refused);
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

  std::printf("== The heap gate: the floor of a fetch ==\n");
  testTheFloorIsTheReservePlusTheMeasuredCost();
  testOneByteUnderTheFloorIsRefused();
  testTheFloorItselfRuns();
  testTheBlockLimitStaysWhereItWas();
  testHttpsGate();
  testMflnCache();

  std::printf("RESULT: %d checks, %d failed\n", g_checks, g_failed);
  return g_failed ? 1 : 0;
}
