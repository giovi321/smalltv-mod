// The /api/rain/map routes (RainMapWeb.cpp), driven as WebPortal drives them:
// the upload callback piece by piece, then the final handler, with the login
// and the reply lent by the test. Against the in-memory LittleFS.
// Built by tests/rain/run.sh with -DRAIN_MAP_SUPPORTED=1.
//
// WebPortal's own part, the raw-body check (#176), is one line before
// rainMapWebUpload(): a body that is not a multipart form never calls it. Here
// that is a POST whose final handler runs with no upload at all.
#include <ArduinoJson.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "LittleFS.h"
#include "ESP8266HTTPClient.h"
#include "Settings.h"
#include "RainMap.h"
#include "RainMapWeb.h"
#include "RainPng.h"
#include "alloc_fail.h"

// The shims' globals (tests/rain/shim), as test_frameset.cpp has them.
uint32_t g_fakeMillis = 1000;
FakeFs   g_fs;
FSClass  LittleFS;
FakeHttp g_net;
WiFiClass WiFi;
MDNSClass MDNS;
UpdateClass Update;
EspClass ESP;
// RainClient.cpp links against the decoder; this test never downloads.
bool rainDecodeToFs(File&, File&, int, int, uint8_t*, RainHistory*) { return false; }
bool rainDecodeNoMem() { return false; }
bool rainDecodeLowHeap() { return false; }
bool rainDecodeTimedOut() { return false; }
bool rainDecodeWriteFail() { return false; }

using namespace smalltv;

static int g_checks = 0, g_fail = 0;
#define CHECK(c, msg) do { g_checks++; if (!(c)) { g_fail++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, msg); } } while (0)

static const double HLAT = 48.39, HLON = -4.49;   // Brest, the docs' example

// ---- the server around the handlers -------------------------------------
static bool g_login = true;    // the request carries a valid login
static int  g_code = 0;        // the last answer
static std::string g_body;
static int  g_answers = 0;

static bool uploadAllowed() { return g_login; }
static bool requireAuth() {
  if (g_login) return true;
  g_code = 401; g_body.clear(); g_answers++;
  return false;
}
static void sendJson(JsonDocument& doc, int code) {
  g_code = code; g_body.clear(); g_answers++;
  serializeJson(doc, g_body);
}
static std::string g_type;     // sendGzip: the content type and body
static const uint8_t* g_gz = nullptr;
static size_t g_gzLen = 0;
static void sendGzip(const char* type, const uint8_t* data, size_t len) {
  g_code = 200; g_body.clear(); g_answers++;
  g_type = type; g_gz = data; g_gzLen = len;
}
static void resetAnswer() { g_code = 0; g_body.clear(); g_answers = 0; g_type.clear(); g_gz = nullptr; g_gzLen = 0; }

static bool has(const char* needle) { return g_body.find(needle) != std::string::npos; }

// A POST: the file in pieces of `chunk` bytes (none at all: a raw body or a
// form without the file), then the final handler. `abortAfter` >= 0: the
// client goes away after that many pieces and the final handler never runs.
static size_t g_declared = 0;   // the request's Content-Length at START (0: unknown)
static void post(const std::vector<uint8_t>* file, size_t chunk = 1436, long abortAfter = -1, long lie = 0) {
  resetAnswer();
  if (file) {
    rainMapWebUpload({RainMapUploadPart::START, nullptr, 0, 0, g_declared});
    long pieces = 0;
    for (size_t o = 0; o < file->size(); o += chunk, pieces++) {
      if (abortAfter >= 0 && pieces == abortAfter) { rainMapWebUpload({RainMapUploadPart::ABORTED, nullptr, 0, 0}); return; }
      const size_t n = file->size() - o < chunk ? file->size() - o : chunk;
      rainMapWebUpload({RainMapUploadPart::WRITE, file->data() + o, n, 0});
    }
    rainMapWebUpload({RainMapUploadPart::END, nullptr, 0, (size_t)((long)file->size() + lie)});
  }
  rainMapWebPost();
}

// ---- map files ------------------------------------------------------------
static void put16(std::vector<uint8_t>& b, uint16_t v) { b.push_back(v & 255); b.push_back(v >> 8); }
static void put32(std::vector<uint8_t>& b, uint32_t v) { for (int i = 0; i < 4; i++) b.push_back((v >> (8 * i)) & 255); }

// An island around home, in a box 1.5 degrees each way, `pad` extra points on its ring.
static std::vector<uint8_t> island(uint32_t id, int pad = 0) {
  const int32_t o[4] = {(int32_t)lround((HLAT - 1.5) * 1e4), (int32_t)lround((HLON - 1.5) * 1e4),
                        (int32_t)lround((HLAT + 1.5) * 1e4), (int32_t)lround((HLON + 1.5) * 1e4)};
  std::vector<std::pair<double, double>> pts = {{HLAT - 0.3, HLON - 0.3}, {HLAT - 0.3, HLON + 0.3},
                                                {HLAT + 0.3, HLON + 0.3}, {HLAT + 0.3, HLON - 0.3}};
  for (int i = 0; i < pad; i++) pts.push_back({HLAT + 0.3 - 0.6 * i / (pad + 1), HLON - 0.3});
  std::vector<uint8_t> b;
  put32(b, RAIN_PACK_MAGIC);
  for (int i = 0; i < 4; i++) put32(b, (uint32_t)o[i]);
  put16(b, (uint16_t)pts.size());
  put16(b, 1);
  put32(b, id);
  put16(b, 0); put16(b, (uint16_t)pts.size()); b.push_back(RAIN_PACK_LAND); b.push_back(0);
  for (auto& p : pts) { put16(b, (uint16_t)(lround(p.first * 1e4) - o[0])); put16(b, (uint16_t)(lround(p.second * 1e4) - o[1])); }
  return b;
}

static uint32_t installedId() {
  RainPackInfo info;
  size_t bytes;
  return rainMapInfo(info, bytes) ? info.id : 0;
}

int main() {
  Settings s;
  s.setDefaults();
  s.clock.lat = (float)HLAT;
  s.clock.lon = (float)HLON;
  s.rain.useDevice = true;
  s.rain.rangeKm = 50;
  s.rain.showMap = true;
  s.radar.useDevice = true;
  s.radar.rangeKm = 25;
  s.radar.showMap = true;
  rainMapWebBegin(s, {uploadAllowed, requireAuth, sendJson, sendGzip});

  // No login: GET, DELETE and an upload all ask for it; nothing is written.
  g_login = false;
  resetAnswer(); rainMapWebGet();
  CHECK(g_code == 401 && g_answers == 1, "GET without a login: 401");
  resetAnswer(); rainMapWebDelete();
  CHECK(g_code == 401, "DELETE without a login: 401");
  const auto good = island(21);
  post(&good);
  CHECK(g_code == 401 && g_answers == 1, "an upload without a login: 401");
  CHECK(!LittleFS.exists(rainMapStagingPath()) && !LittleFS.exists(rainMapPackPath()), "nothing staged or installed without a login");
  g_login = true;

  // Logged in, no map yet.
  resetAnswer(); rainMapWebGet();
  CHECK(g_code == 200 && has("\"supported\":true") && has("\"present\":false"), "GET: no map");

  // A raw body (not a multipart form): WebPortal never calls the upload
  // callback, so the final handler finds no file.
  post(nullptr);
  CHECK(g_code == 400 && has("No map file in the request"), "a raw body: no map file");

  // A good upload, in pieces: installed, both layers drawn at once.
  post(&good, 7);
  CHECK(g_code == 200 && has("\"present\":true") && has("\"points\":4") && has("\"homeInside\":true"), "a good upload installs");
  CHECK(has("\"radarInside\":true"), "it covers the plane radar");
  CHECK(installedId() == 21 && !LittleFS.exists(rainMapStagingPath()), "the map is in place, the staging file gone");
  CHECK(LittleFS.exists(rainMapPath()) && LittleFS.exists(radarMapPath()), "both layers drawn right after the install");
  CHECK(has("\"rainBuilt\":true") && has("\"radarBuilt\":true") && !has("Error\""), "the reply says both were drawn");

  // A layer that cannot be drawn: the map is installed (200) and kept, and
  // the reply says which layer failed and why, rather than a plain success.
  const size_t layerBytes = (size_t)(TFT_WIDTH / 4) * TFT_HEIGHT;
  const auto noHeap = island(31);
  g_allocFailSize = layerBytes;   // no heap for either layer
  post(&noHeap);
  g_allocFailSize = 0;
  CHECK(g_code == 200 && installedId() == 31, "no heap for the layers: the map is still installed");
  CHECK(has("\"rainBuilt\":false") && has("\"radarBuilt\":false"), "no heap: the reply says neither was drawn");
  CHECK(has("\"rainError\":\"Not enough memory to draw the map\"") &&
        has("\"radarError\":\"Not enough memory to draw the map\""), "no heap: and why");
  CHECK(!LittleFS.exists(rainMapPath()) && !LittleFS.exists(radarMapPath()), "no heap: no layers");

  // Out of room for the plane radar's layer only.
  const auto noRoom = island(32);
  g_fs.shortAfter = 10;
  g_fs.shortName = "radarmap.bin";
  post(&noRoom);
  g_fs.shortAfter = -1;
  CHECK(g_code == 200 && installedId() == 32 && has("\"rainBuilt\":true") && !has("rainError"),
        "no room for the radar layer: the rain layer is drawn");
  CHECK(has("\"radarBuilt\":false") && has("\"radarError\":\"Not enough storage to draw the map\""),
        "no room for the radar layer: said so");

  // A screen the map does not cover is not an error: nothing to draw.
  s.radar.rangeKm = 400;
  const auto wide = island(33);
  post(&wide);
  CHECK(g_code == 200 && has("\"rainBuilt\":true") && has("\"radarBuilt\":false") && !has("Error\""),
        "a radar outside the map: not drawn, and no error");
  s.radar.rangeKm = 25;
  post(&good);
  CHECK(g_code == 200 && installedId() == 21 && has("\"radarBuilt\":true"), "back to the first map");

  // Too large: refused while it streams in; the old map stays.
  auto huge = island(22);
  huge.resize(RAIN_PACK_MAX_BYTES + 100, 0);   // one piece past the cap
  CHECK(huge.size() > RAIN_PACK_MAX_BYTES, "the test file is over the cap");
  post(&huge);
  CHECK(g_code == 400 && has("larger than the limit"), "too large: 400");
  CHECK(installedId() == 21 && !LittleFS.exists(rainMapStagingPath()), "too large: the old map stays, nothing staged");

  // A file that fails the check: 400 with the reason; the old map stays.
  std::vector<uint8_t> junk(200, 0x5A);
  post(&junk);
  CHECK(g_code == 400 && has("\"error\""), "an invalid file: 400");
  CHECK(installedId() == 21, "an invalid file keeps the old map");

  // A file shorter than the form said: incomplete.
  post(&good, 1436, -1, 5);
  CHECK(g_code == 400 && has("incomplete"), "a short upload: incomplete");

  // An upload that breaks off: the next request without a file is told so,
  // not "incomplete" (nothing of the aborted one carries over).
  post(&good, 10, 2);
  CHECK(g_answers == 0, "an aborted upload gets no answer");
  post(nullptr);
  CHECK(g_code == 400 && has("No map file in the request"), "after an abort, a request without a file: no map file");
  CHECK(!LittleFS.exists(rainMapStagingPath()), "an abort leaves no staging file");

  // The login is checked once, at the start (UploadLatch): it running out
  // while the file streams in does not fail the upload.
  resetAnswer();
  const auto next = island(23);
  rainMapWebUpload({RainMapUploadPart::START, nullptr, 0, 0});
  g_login = false;
  rainMapWebUpload({RainMapUploadPart::WRITE, next.data(), next.size(), 0});
  rainMapWebUpload({RainMapUploadPart::END, nullptr, 0, next.size()});
  rainMapWebPost();
  CHECK(g_code == 200 && installedId() == 23, "a login good at the start covers the request");
  g_login = true;

  // No room: the rain frames (a cache) make way; with nothing to free, a
  // full filesystem refuses the upload before it is written.
  g_fs.dirs["/rain"] = true;
  g_fs.files["/rain/f0.raw"] = std::vector<uint8_t>(400000, 1);
  g_fs.capacity = g_fs.used() + 60000;
  const auto other = island(24);
  post(&other);
  CHECK(g_code == 200 && installedId() == 24 && !LittleFS.exists("/rain/f0.raw"), "short of room: the rain frames make way");
  g_fs.capacity = g_fs.used() + 20000;
  post(&good);
  CHECK(g_code == 400 && has("Not enough storage") && installedId() == 24, "no room at all: refused, the old map stays");
  g_fs.capacity = 0;

  // A request longer than any map is refused at its start, before the room
  // check can delete the rain frames.
  g_fs.files["/rain/f0.raw"] = std::vector<uint8_t>(400000, 1);
  g_fs.capacity = g_fs.used() + 60000;
  g_declared = RAIN_PACK_MAX_BYTES + 5000;
  post(&other);
  g_declared = 0;
  CHECK(g_code == 400 && has("larger than the limit") && LittleFS.exists("/rain/f0.raw"),
        "declared too large: refused, the rain frames kept");
  g_fs.capacity = 0;
  LittleFS.remove("/rain/f0.raw");

  // A write that comes up short is reported as storage, not as size.
  g_fs.shortAfter = 10;
  g_fs.shortName = "rainmap.tmp";
  post(&good, 7);
  CHECK(g_code == 400 && has("Not enough storage"), "a short write: storage");
  g_fs.shortAfter = -1;

  // DELETE removes the map and both layers.
  resetAnswer(); rainMapWebDelete();
  CHECK(g_code == 200 && has("\"present\":false"), "DELETE: no map");
  CHECK(!LittleFS.exists(rainMapPackPath()) && !LittleFS.exists(rainMapPath()) && !LittleFS.exists(radarMapPath()),
        "DELETE removes the file and the layers");

  // The page's map builder: behind the login, gzipped JavaScript.
  g_login = false;
  resetAnswer(); rainMapWebScript();
  CHECK(g_code == 401 && !g_gz, "builder without a login: 401");
  g_login = true;
  resetAnswer(); rainMapWebScript();
  CHECK(g_code == 200 && g_answers == 1 && g_type == "text/javascript", "builder: served as JavaScript");
  CHECK(g_gz && g_gzLen > 1000 && g_gz[0] == 0x1f && g_gz[1] == 0x8b, "builder: a gzip body");

  printf("%d checks, %d failed\n", g_checks, g_fail);
  return g_fail ? 1 : 0;
}
