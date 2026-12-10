#include "RainMapWeb.h"
#include "config.h"
#if !defined(WITH_RAIN) || WITH_RAIN   // compiled out with -D WITH_RAIN=0
#include "RainMap.h"
#endif
// Only a board with the map has these routes; the others answer GET
// /api/rain/map with {"supported":false} from WebPortal, and carry nothing
// else of the map.
#if (!defined(WITH_RAIN) || WITH_RAIN) && RAIN_MAP_SUPPORTED
#include <LittleFS.h>
#include "UploadLatch.h"
#include "rainmap_js.h"   // generated from src/rainmap.js by tools/gzip_webui.py

static const Settings* S = nullptr;
static RainMapWebHooks H = {nullptr, nullptr, nullptr, nullptr};

// One upload at a time (the web server runs one request at a time).
static UploadLatch g_latch;          // the login, checked at the start
static File        g_file;           // the staging file
static size_t      g_got = 0;        // bytes staged
static const char* g_why = nullptr;  // why the staged upload cannot be used
static bool        g_hadFile = false;

// A multipart request around the file: the boundaries and the part's headers.
static const size_t FORM_SLACK = 2048;

// Before every handleClient() (WebPortal): a latch never outlives its request.
void rainMapWebCloseLatch() { g_latch.abort(); }
void rainMapWebBegin(const Settings& s, const RainMapWebHooks& hooks) {
  S = &s;
  H = hooks;
}

// The upload stops being staged; the final handler answers `why`.
static void stageFail(const char* why) {
  if (!g_why) g_why = why;
  if (g_file) g_file.close();
  LittleFS.remove(rainMapStagingPath());
}

void rainMapWebUpload(const RainMapUploadPart& part) {
  switch (part.status) {
    case RainMapUploadPart::START:
      g_hadFile = true;
      g_got = 0;
      g_why = nullptr;
      if (g_file) g_file.close();
      g_latch.start(H.uploadAllowed());
      if (!g_latch.allows()) return;   // the final handler asks for the login
      LittleFS.remove(rainMapStagingPath());
      // The request's own length first, so a file too large for the map is
      // refused before the room check below can delete the rain frames.
      if (part.declared > smalltv::RAIN_PACK_MAX_BYTES + FORM_SLACK) { stageFail("Map file larger than the limit"); return; }
      // Room for the largest file, both layers and the reserve, before a byte
      // is written: the rain frames make way if they hold it. A file of an
      // allowed size that then fails the check has still cost them; they are
      // a cache, fetched again at the next refresh.
      if (!rainMapUploadRoom()) { stageFail("Not enough storage for the map"); return; }
      g_file = LittleFS.open(rainMapStagingPath(), "w");
      if (!g_file) stageFail("Cannot store the map");
      return;
    case RainMapUploadPart::WRITE:
      if (!g_latch.allows() || g_why) return;
      if (g_got + part.size > smalltv::RAIN_PACK_MAX_BYTES) { stageFail("Map file larger than the limit"); return; }
      if (g_file.write(part.buf, part.size) != part.size) { stageFail("Not enough storage for the map"); return; }
      g_got += part.size;
      return;
    case RainMapUploadPart::END:
      if (!g_latch.allows() || g_why) return;
      g_file.close();
      if (g_got != part.total) stageFail("Map upload incomplete");
      return;
    case RainMapUploadPart::ABORTED:
      // Nothing of this request is left for the next one.
      if (g_file) g_file.close();
      LittleFS.remove(rainMapStagingPath());
      g_latch.abort();
      g_hadFile = false;
      g_why = nullptr;
      return;
  }
}

// What an upload's builds came to: a layer that could not be drawn (no
// heap, no room) leaves its screen without the map until a later build,
// RAIN_MAP_RETRY_MS on, succeeds. The page tells the user so.
struct Built { bool rain, radar; };

static void sendInfo(int code, const Built* built = nullptr) {
  JsonDocument doc;
  doc["supported"] = true;
  smalltv::RainPackInfo info;
  size_t bytes = 0;
  const bool have = rainMapInfo(info, bytes);
  doc["present"] = have;
  if (have) {
    doc["bytes"] = bytes;
    doc["points"] = info.points;
    doc["rings"] = info.rings;
    doc["id"] = info.id;
    JsonArray box = doc["box"].to<JsonArray>();
    box.add(info.lat0 / 10000.0f); box.add(info.lon0 / 10000.0f);
    box.add(info.lat1 / 10000.0f); box.add(info.lon1 / 10000.0f);
    const long la = lroundf(rainLat(*S) * 10000.0f), lo = lroundf(rainLon(*S) * 10000.0f);
    doc["homeInside"] = la > info.lat0 && la < info.lat1 && lo > info.lon0 && lo < info.lon1;
    doc["radarInside"] = radarMapCovers(*S, info);   // the plane radar's whole screen
  }
  doc["buildMs"] = rainMapBuildMs();
  doc["radarBuildMs"] = radarMapBuildMs();
  if (built) {
    doc["rainBuilt"] = built->rain;
    doc["radarBuilt"] = built->radar;
    if (const char* e = rainMapBuildError()) doc["rainError"] = e;
    if (const char* e = radarMapBuildError()) doc["radarError"] = e;
  }
  H.sendJson(doc, code);
}

static void sendError(const char* why) {
  JsonDocument doc;
  doc["error"] = why;
  H.sendJson(doc, 400);
}

void rainMapWebPost() {
  const bool hadFile = g_hadFile;
  const char* why = g_why;
  g_hadFile = false;
  g_why = nullptr;
  if (g_file) g_file.close();
  // The upload's own check at its start stands for the request; a request
  // with no upload of its own logs in here.
  if (!g_latch.finish() && !H.requireAuth()) { LittleFS.remove(rainMapStagingPath()); return; }
  if (!hadFile) why = "No map file in the request";
  if (!why) why = rainMapInstall();
  if (why) {
    LittleFS.remove(rainMapStagingPath());
    sendError(why);
    return;
  }
  // Both layers now, while install made room for them (the rain frames
  // fill the rest later). A screen the map does not cover builds nothing
  // (not built, no error). The map stays installed when a build fails.
  Built built;
  built.rain = rainMapReady(*S);
  built.radar = radarMapReady(*S);
  sendInfo(200, &built);
}

void rainMapWebGet() {
  if (!H.requireAuth()) return;
  sendInfo(200);
}

void rainMapWebDelete() {
  if (!H.requireAuth()) return;
  rainMapRemove();
  sendInfo(200);
}

void rainMapWebScript() {
  if (!H.requireAuth()) return;
  H.sendGzip("text/javascript", RAINMAP_JS_GZ, RAINMAP_JS_GZ_LEN);
}

#endif  // WITH_RAIN && RAIN_MAP_SUPPORTED
