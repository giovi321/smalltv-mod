// The rain map: the map file check (RainMapPack.h), its install, and the
// raster RainMap.cpp builds from it, against the in-memory LittleFS.
// Built by tests/rain/run.sh with -DRAIN_MAP_SUPPORTED=1.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>
#include "LittleFS.h"
#include "ESP8266HTTPClient.h"
#include "Settings.h"
#include "RainMap.h"
#include "RainPng.h"
#include "alloc_fail.h"

using namespace smalltv;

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

static int g_checks = 0, g_fail = 0;
#define CHECK(c, msg) do { g_checks++; if (!(c)) { g_fail++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, msg); } } while (0)

static const double HLAT = 48.39, HLON = -4.49;   // Brest, the docs' example

struct Ring { uint8_t kind; std::vector<std::pair<double, double>> pts; };

static void put16(std::vector<uint8_t>& b, uint16_t v) { b.push_back(v & 255); b.push_back(v >> 8); }
static void put32(std::vector<uint8_t>& b, uint32_t v) { for (int i = 0; i < 4; i++) b.push_back((v >> (8 * i)) & 255); }

// A map file as the page packs it: box lat0, lon0, lat1, lon1 in degrees.
static std::vector<uint8_t> pack(double la0, double lo0, double la1, double lo1, const std::vector<Ring>& rings, uint32_t id = 7) {
  std::vector<uint8_t> b;
  const int32_t o[4] = {(int32_t)lround(la0 * 1e4), (int32_t)lround(lo0 * 1e4), (int32_t)lround(la1 * 1e4), (int32_t)lround(lo1 * 1e4)};
  size_t np = 0;
  for (auto& r : rings) np += r.pts.size();
  put32(b, RAIN_PACK_MAGIC);
  for (int i = 0; i < 4; i++) put32(b, (uint32_t)o[i]);
  put16(b, (uint16_t)np);
  put16(b, (uint16_t)rings.size());
  put32(b, id);
  uint16_t first = 0;
  for (auto& r : rings) { put16(b, first); put16(b, (uint16_t)r.pts.size()); b.push_back(r.kind); b.push_back(0); first += r.pts.size(); }
  for (auto& r : rings)
    for (auto& p : r.pts) { put16(b, (uint16_t)(lround(p.first * 1e4) - o[0])); put16(b, (uint16_t)(lround(p.second * 1e4) - o[1])); }
  return b;
}

static Ring square(uint8_t kind, double clat, double clon, double h) {
  return {kind, {{clat - h, clon - h}, {clat - h, clon + h}, {clat + h, clon + h}, {clat + h, clon - h}}};
}

static void stage(const std::vector<uint8_t>& b) {
  File f = LittleFS.open(rainMapStagingPath(), "w");
  f.write(b.data(), b.size());
  f.close();
}

static std::vector<uint8_t> readFile(const char* path) {
  std::vector<uint8_t> out;
  File f = LittleFS.open(path, "r");
  if (!f) return out;
  out.resize(f.size());
  f.read(out.data(), out.size());
  f.close();
  return out;
}

static int cls(const std::vector<uint8_t>& raster, int x, int y) {
  const size_t head = raster.size() - (size_t)(TFT_WIDTH / 4) * TFT_HEIGHT;
  return (raster[head + y * (TFT_WIDTH / 4) + (x >> 2)] >> ((x & 3) * 2)) & 3;
}

static void testCheck() {
  RainPackInfo info;
  const auto good = pack(HLAT - 1.5, HLON - 2, HLAT + 1.5, HLON + 2, {square(RAIN_PACK_LAND, HLAT, HLON, 0.1)});
  CHECK(rainPackCheck(good.data(), good.size(), info) == nullptr, "a valid file passes");
  CHECK(info.points == 4 && info.rings == 1 && info.id == 7, "header fields read back");

  auto bad = good; bad[0] ^= 1;
  CHECK(rainPackCheck(bad.data(), bad.size(), info) != nullptr, "wrong magic is refused");
  bad = good; bad.pop_back();
  CHECK(rainPackCheck(bad.data(), bad.size(), info) != nullptr, "a short file is refused");
  bad = good; bad[RAIN_PACK_HEAD + 2] = 9;   // ring count past the point list
  CHECK(rainPackCheck(bad.data(), bad.size(), info) != nullptr, "a ring past the points is refused");
  bad = good; bad[RAIN_PACK_HEAD + 4] = 5;   // unknown kind
  CHECK(rainPackCheck(bad.data(), bad.size(), info) != nullptr, "an unknown kind is refused");
  bad = good; bad[bad.size() - 1] = 0xFF; bad[bad.size() - 2] = 0xFF;   // lon offset past the box
  CHECK(rainPackCheck(bad.data(), bad.size(), info) != nullptr, "a point past the box is refused");
  const auto wide = pack(HLAT - 1, HLON - 4, HLAT + 1, HLON + 4, {square(RAIN_PACK_LAND, HLAT, HLON, 0.1)});
  CHECK(rainPackCheck(wide.data(), wide.size(), info) != nullptr, "a box over 6.5 degrees is refused");
  const auto line1 = pack(HLAT - 1, HLON - 1, HLAT + 1, HLON + 1, {{RAIN_PACK_BORDER, {{HLAT, HLON}}}});
  CHECK(rainPackCheck(line1.data(), line1.size(), info) != nullptr, "a one-point border is refused");
}

static void testInstallAndRaster(Settings& s) {
  // Not installed: nothing.
  CHECK(!rainMapReady(s), "no map file, no map");

  // An invalid upload leaves no map.
  std::vector<uint8_t> junk(40, 0x55);
  stage(junk);
  CHECK(rainMapInstall() != nullptr, "an invalid upload is refused");
  CHECK(!LittleFS.exists(rainMapPackPath()) && !LittleFS.exists(rainMapStagingPath()), "nothing kept after a refusal");

  // An island around home, a lake in its north half, a border line south of home.
  const auto file = pack(HLAT - 1.5, HLON - 2, HLAT + 1.5, HLON + 2, {
      square(RAIN_PACK_LAND, HLAT, HLON, 0.15),
      square(RAIN_PACK_LAKE, HLAT + 0.08, HLON, 0.03),
      {RAIN_PACK_BORDER, {{HLAT - 0.08, HLON - 0.4}, {HLAT - 0.08, HLON + 0.4}}}});
  stage(file);
  CHECK(rainMapInstall() == nullptr, "a valid upload installs");
  RainPackInfo info;
  size_t bytes = 0;
  CHECK(rainMapInfo(info, bytes) && bytes == file.size() && info.rings == 3, "the installed map reads back");

  CHECK(rainMapReady(s), "the raster builds");
  const auto raster = readFile(rainMapPath());
  CHECK(raster.size() > (size_t)(TFT_WIDTH / 4) * TFT_HEIGHT, "raster on file");
  if (raster.size() <= (size_t)(TFT_WIDTH / 4) * TFT_HEIGHT) return;

  RainProj p;
  rainProjInit(p, s);
  float hx, hy;
  rainProject(p, (float)HLAT, (float)HLON, hx, hy);
  CHECK(fabsf(hx - 119.5f) < 3 && fabsf(hy - 119.5f) < 3, "home lands at the screen centre");

  CHECK(cls(raster, (int)hx, (int)hy) == RMAP_LAND, "home is on land");
  CHECK(cls(raster, 3, 3) == RMAP_SEA && cls(raster, 236, 236) == RMAP_SEA, "far corners are sea");
  float lx, ly;
  rainProject(p, (float)(HLAT + 0.08), (float)HLON, lx, ly);
  CHECK(cls(raster, (int)lroundf(lx), (int)lroundf(ly)) == RMAP_SEA, "the lake is water");
  CHECK(ly < hy, "north is up");

  // The island's west coast: a coast pixel on home's row near its edge.
  float ex, ey;
  rainProject(p, (float)HLAT, (float)(HLON - 0.15), ex, ey);
  bool coast = false;
  for (int dx = -1; dx <= 1; dx++) coast |= cls(raster, (int)lroundf(ex) + dx, (int)lroundf(hy)) == RMAP_COAST;
  CHECK(coast, "the coastline is drawn at the island's edge");

  // The border: dashed, on its row, over land and sea alike.
  float bx, by;
  rainProject(p, (float)(HLAT - 0.08), (float)HLON, bx, by);
  int on = 0, off = 0;
  for (int x = 20; x < 220; x++) (cls(raster, x, (int)lroundf(by)) == RMAP_BORDER ? on : off)++;
  CHECK(on > 60 && off > 60, "the border is a dashed line");

  // The raster is kept: a second call does not rebuild (same key).
  const auto again = readFile(rainMapPath());
  CHECK(rainMapReady(s) && again == raster, "the raster is reused");

  // Map off, or home outside the file's box: no map.
  s.rain.showMap = false;
  CHECK(!rainMapReady(s), "map off");
  s.rain.showMap = true;
  s.clock.lat = (float)(HLAT + 2);
  CHECK(!rainMapReady(s), "home outside the map file");
  s.clock.lat = (float)HLAT;

  rainMapRemove();
  CHECK(!rainMapReady(s) && !LittleFS.exists(rainMapPackPath()), "removed");
}

// The plane radar: its own raster from the same file, in its own projection.
static void testRadar(Settings& s) {
  const auto file = pack(HLAT - 1.5, HLON - 2, HLAT + 1.5, HLON + 2, {
      square(RAIN_PACK_LAND, HLAT, HLON, 0.3),
      {RAIN_PACK_BORDER, {{HLAT - 0.08, HLON - 0.4}, {HLAT - 0.08, HLON + 0.4}}}});
  stage(file);
  CHECK(rainMapInstall() == nullptr, "installed for the radar");
  s.radar.useDevice = true;
  s.radar.rangeKm = 15;
  s.radar.showMap = true;

  RainPackInfo info;
  size_t bytes;
  rainMapInfo(info, bytes);
  CHECK(radarMapCovers(s, info), "a 15 km radar is inside the file");
  CHECK(radarMapReady(s), "the radar raster builds");
  const auto raster = readFile(radarMapPath());
  CHECK(raster.size() > (size_t)(TFT_WIDTH / 4) * TFT_HEIGHT, "radar raster on file");
  if (raster.size() <= (size_t)(TFT_WIDTH / 4) * TFT_HEIGHT) return;
  CHECK(LittleFS.exists(rainMapPath()) == false || readFile(rainMapPath()) != raster, "a raster of its own");

  // The projection matches RadarMode's polar(): 15 km north is the ring top.
  RadarProj p;
  radarProjInit(p, s);
  float x, y;
  radarProject(p, (float)(HLAT + 15.0 / 111.0), (float)HLON, x, y);
  CHECK(fabsf(x - 120) < 0.5f && fabsf(y - (120 - RADAR_MAP_RING_PX)) < 0.5f, "15 km north is on the ring");
  const double e = 15.0 / (111.0 * cos(HLAT * M_PI / 180.0));
  radarProject(p, (float)HLAT, (float)(HLON + e), x, y);
  CHECK(fabsf(x - (120 + RADAR_MAP_RING_PX)) < 0.5f && fabsf(y - 120) < 0.5f, "15 km east is on the ring");

  // 0.3 degree each way is past the 15 km screen: all land, but the border
  // (8.9 km south) crosses it.
  CHECK(cls(raster, 120, 120) == RMAP_LAND && cls(raster, 2, 2) == RMAP_LAND, "home and the corners are land");
  radarProject(p, (float)(HLAT - 0.08), (float)HLON, x, y);
  int on = 0;
  for (int xx = 0; xx < 240; xx++) on += cls(raster, xx, (int)lroundf(y)) == RMAP_BORDER;
  CHECK(on > 60, "the border crosses the radar");
  CHECK(radarMapReady(s) && readFile(radarMapPath()) == raster, "the radar raster is reused");

  s.radar.rangeKm = 25;
  CHECK(radarMapReady(s) && readFile(radarMapPath()) != raster, "a new range rebuilds it");
  s.radar.rangeKm = 300;
  CHECK(!radarMapCovers(s, info) && !radarMapReady(s), "a 300 km radar is past the file: no map");
  s.radar.rangeKm = 15;
  s.radar.showMap = false;
  CHECK(!radarMapReady(s), "radar map off");
  s.radar.showMap = true;

  // The rows reader, as RadarMode draws them (the 15 km raster again).
  CHECK(radarMapReady(s) && readFile(radarMapPath()) == raster, "back to 15 km: the same raster");
  uint8_t rows[2 * TFT_WIDTH / 4];
  CHECK(rainMapRows(radarMapPath(), 119, 2, rows) &&
        memcmp(rows, raster.data() + raster.size() - (size_t)(TFT_WIDTH / 4) * (TFT_HEIGHT - 119), sizeof rows) == 0,
        "rows read back from the end of the file");
  CHECK(!rainMapRows(radarMapPath(), TFT_HEIGHT - 1, 2, rows), "no rows past the bottom");

  rainMapRemove();
  CHECK(!LittleFS.exists(radarMapPath()) && !radarMapReady(s), "removing the map removes the radar raster");
}

// A row across a long archipelago: many crossings left and right of the
// screen. Only the on-screen ones are kept; the ones left of it set the
// parity the row starts with. (Kept in a fixed array of 128 over the whole
// box, the land and sea of this row would come out swapped.)
static void testArchipelago(Settings& s) {
  std::vector<Ring> rings = {square(RAIN_PACK_LAND, HLAT, HLON, 0.15)};
  for (int i = 0; i < 80; i++) {
    rings.push_back(square(RAIN_PACK_LAND, HLAT, HLON - 0.85 - 0.0135 * i, 0.004));   // west, off screen
    rings.push_back(square(RAIN_PACK_LAND, HLAT, HLON + 0.85 + 0.0135 * i, 0.004));   // east, off screen
  }
  stage(pack(HLAT - 1.5, HLON - 2, HLAT + 1.5, HLON + 2, rings));
  CHECK(rainMapInstall() == nullptr, "archipelago installed");
  CHECK(rainMapReady(s), "archipelago drawn");
  const auto raster = readFile(rainMapPath());
  if (raster.size() <= (size_t)(TFT_WIDTH / 4) * TFT_HEIGHT) return;
  RainProj p;
  rainProjInit(p, s);
  float x, y, wx, ex;
  rainProject(p, (float)HLAT, (float)HLON, x, y);
  rainProject(p, (float)HLAT, (float)(HLON - 0.4), wx, y);
  rainProject(p, (float)HLAT, (float)(HLON + 0.4), ex, y);
  const int row = (int)lroundf(y);
  CHECK(cls(raster, (int)lroundf(x), row) == RMAP_LAND, "home stays land across the archipelago");
  CHECK(cls(raster, (int)lroundf(wx), row) == RMAP_SEA && cls(raster, (int)lroundf(ex), row) == RMAP_SEA,
        "the sea either side stays sea");
  CHECK(cls(raster, 0, row) == RMAP_SEA && cls(raster, TFT_WIDTH - 1, row) == RMAP_SEA, "the screen edges are sea");
  rainMapRemove();
}

// More crossings on the screen in one row than it has pixel columns: 200
// small lakes (400 crossings) in the home row, stored before the land
// around them. Every crossing counts, whatever the ring order, so the land
// right of the lakes stays land.
static void testManyLakes(Settings& s) {
  std::vector<Ring> rings;
  for (int i = 0; i < 200; i++) {   // tall and thin: several pixel rows high, a sliver wide
    const double lo = HLON - 0.3 + 0.0015 * i;
    rings.push_back({RAIN_PACK_LAKE, {{HLAT - 0.03, lo}, {HLAT - 0.03, lo + 0.0005}, {HLAT + 0.03, lo + 0.0005}, {HLAT + 0.03, lo}}});
  }
  rings.push_back(square(RAIN_PACK_LAND, HLAT, HLON, 0.35));
  stage(pack(HLAT - 1.5, HLON - 2, HLAT + 1.5, HLON + 2, rings));
  CHECK(rainMapInstall() == nullptr, "many lakes installed");
  CHECK(rainMapReady(s), "many lakes drawn");
  const auto raster = readFile(rainMapPath());
  if (raster.size() <= (size_t)(TFT_WIDTH / 4) * TFT_HEIGHT) return;
  RainProj p;
  rainProjInit(p, s);
  float wx, ex, ex2, sx, y;
  rainProject(p, (float)HLAT, (float)(HLON - 0.33), wx, y);
  rainProject(p, (float)HLAT, (float)(HLON + 0.1), ex, y);
  rainProject(p, (float)HLAT, (float)(HLON + 0.25), ex2, y);
  rainProject(p, (float)HLAT, (float)(HLON + 0.38), sx, y);
  const int row = (int)lroundf(y);
  CHECK(wx > 0 && sx < TFT_WIDTH - 1, "the land's edges are on the screen");
  CHECK(cls(raster, (int)lroundf(wx), row) == RMAP_LAND, "land west of the lakes");
  CHECK(cls(raster, (int)lroundf(ex), row) == RMAP_LAND && cls(raster, (int)lroundf(ex2), row) == RMAP_LAND,
        "land east of the lakes, past the 240th crossing");
  CHECK(cls(raster, (int)lroundf(sx), row) == RMAP_SEA && cls(raster, TFT_WIDTH - 1, row) == RMAP_SEA,
        "sea east of the land");
  rainMapRemove();
}

// A failed build (here: no room for the layer) is not retried on every
// frame: only after RAIN_MAP_RETRY_MS, or at once for a new key.
static void testBuildBackoff(Settings& s) {
  stage(pack(HLAT - 1.5, HLON - 2, HLAT + 1.5, HLON + 2, {square(RAIN_PACK_LAND, HLAT, HLON, 0.15)}));
  CHECK(rainMapInstall() == nullptr, "installed for the backoff");
  g_fs.capacity = g_fs.used() + 1000;   // the 14.4 KB layer cannot be written
  CHECK(!rainMapReady(s) && !LittleFS.exists(rainMapPath()), "a build with no room fails and leaves nothing");
  CHECK(rainMapBuildError() && strstr(rainMapBuildError(), "storage"), "no room: said so");
  g_fs.capacity = 0;
  CHECK(!rainMapReady(s) && !LittleFS.exists(rainMapPath()), "not tried again right away");
  g_fakeMillis += RAIN_MAP_RETRY_MS / 2;
  CHECK(!rainMapReady(s), "nor halfway through the wait");
  g_fakeMillis += RAIN_MAP_RETRY_MS / 2 + 1;
  CHECK(rainMapReady(s), "tried again after the wait");

  LittleFS.remove(rainMapPath());      // its rewrite would free the old layer's room first
  g_fs.capacity = g_fs.used() + 1000;
  s.rain.rangeKm = 60;                  // a new key: built (and failing) at once
  CHECK(!rainMapReady(s), "a new range fails too");
  g_fs.capacity = 0;
  s.rain.rangeKm = 70;
  CHECK(rainMapReady(s), "another key is tried at once");
  s.rain.rangeKm = 50;
  rainMapRemove();
}

// The build's heap: the points take 4 bytes each (int16_t in 1/16 pixel,
// not two floats), and a block it cannot have fails the build, says why,
// and leaves no layer.
static void testBuildHeap(Settings& s) {
  // An island with 1000 points: a block of 4000 bytes, not 8000.
  Ring isl = square(RAIN_PACK_LAND, HLAT, HLON, 0.15);
  for (int i = 0; i < 996; i++) isl.pts.push_back({HLAT + 0.15 - 0.3 * (i + 1) / 997.0, HLON - 0.15});
  const auto file = pack(HLAT - 1.5, HLON - 2, HLAT + 1.5, HLON + 2, {isl});
  stage(file);
  CHECK(rainMapInstall() == nullptr, "1000-point island installed");
  std::vector<size_t> sizes;
  g_allocLog = &sizes;
  CHECK(rainMapReady(s) && rainMapBuildError() == nullptr, "built, no error");
  g_allocLog = nullptr;
  bool four = false, eight = false;
  for (size_t n : sizes) { four |= n == 4000; eight |= n == 8000; }
  CHECK(four && !eight, "the points block is 4 bytes a point");
  const auto raster = readFile(rainMapPath());
  RainProj p;
  rainProjInit(p, s);
  float hx, hy;
  rainProject(p, (float)HLAT, (float)HLON, hx, hy);
  CHECK(raster.size() > 0 && cls(raster, (int)hx, (int)hy) == RMAP_LAND, "the island is land");

  // No heap for the points: no layer, and the reason.
  rainMapRemove();
  stage(file);
  CHECK(rainMapInstall() == nullptr, "installed again");
  g_allocFailSize = 4000;
  CHECK(!rainMapReady(s) && !LittleFS.exists(rainMapPath()), "no heap for the points: no layer");
  const char* why = rainMapBuildError();
  CHECK(why && strstr(why, "memory"), "no heap for the points: said so");
  g_allocFailSize = 0;
  g_fakeMillis += RAIN_MAP_RETRY_MS + 1;
  CHECK(rainMapReady(s) && rainMapBuildError() == nullptr, "built on the retry; the error is gone");

  // No heap for the map file itself.
  rainMapRemove();
  stage(file);
  CHECK(rainMapInstall() == nullptr, "installed a third time");
  g_allocFailSize = file.size();
  CHECK(!rainMapReady(s), "no heap for the map file: no layer");
  why = rainMapBuildError();
  CHECK(why && strstr(why, "read the map"), "no heap for the map file: said so");
  g_allocFailSize = 0;
  rainMapRemove();
  CHECK(rainMapBuildError() == nullptr, "removing the map clears the error");
}

// Points far past the screen (past the 2048 pixels an int16_t holds in
// 1/16 pixel): a 1 km plane radar under a land triangle whose corners are
// ~3700 pixels above and below it. Its long edge crosses the screen through
// the centre, two pixels down for one right; the land is left of it. (Those
// corners clamped to what an int16_t holds would bend that edge.)
static void testFarPoints(Settings& s0) {
  Settings s = s0;
  s.radar.useDevice = true;
  s.radar.rangeKm = 1;
  s.radar.showMap = true;
  const double k = 1.0 / cos(HLAT * M_PI / 180.0);   // the same pixels per degree east as north
  stage(pack(HLAT - 1.5, HLON - 2, HLAT + 1.5, HLON + 2, {
      {RAIN_PACK_LAND, {{HLAT + 0.3, HLON - 0.15 * k}, {HLAT - 0.3, HLON + 0.15 * k}, {HLAT - 0.3, HLON - 0.15 * k}}}}));
  CHECK(rainMapInstall() == nullptr, "far triangle installed");
  RadarProj p;
  radarProjInit(p, s);
  float fx, fy;
  radarProject(p, (float)(HLAT + 0.3), (float)(HLON - 0.15 * k), fx, fy);
  CHECK(fy < -2100, "its corners are past what an int16_t holds");
  CHECK(radarMapReady(s), "far triangle drawn");
  const auto raster = readFile(radarMapPath());
  CHECK(raster.size() > (size_t)(TFT_WIDTH / 4) * TFT_HEIGHT, "far triangle: raster on file");
  if (raster.size() <= (size_t)(TFT_WIDTH / 4) * TFT_HEIGHT) { rainMapRemove(); return; }
  int wrong = 0, coast = 0;
  for (int y = 0; y < TFT_HEIGHT; y++)
    for (int x = 0; x < TFT_WIDTH; x++) {
      const int c = cls(raster, x, y);
      const int d = (y - TFT_HEIGHT / 2) - 2 * (x - TFT_WIDTH / 2);   // > 0: left of the edge
      if (c == RMAP_COAST) { coast += abs(d) <= 3; continue; }
      if (d > 3 && c != RMAP_LAND) wrong++;
      if (d < -3 && c != RMAP_SEA) wrong++;
    }
  CHECK(wrong == 0, "land left of the edge, sea right of it");
  CHECK(coast >= TFT_HEIGHT - 2, "the coast is drawn along the edge");
  rainMapRemove();
}

#ifdef RAIN_MAP_FILL_ONLY
// Near-flat edges (built with RAIN_MAP_FILL_ONLY: no coast over the fill).
// Bands of land across a 25 km plane radar and the 50 km rain radar, their
// top and bottom edges rising 0.05 to 1.5 pixels over 360: from the 1/16
// pixel the points are held in, such an edge would cross a row tens of
// pixels away from where it does. Every pixel of both layers must be what
// the crossings of the exact positions give: a crossing at x starts or ends
// the land at pixel ceil(x).
static void testNearFlat(Settings& s0) {
  Settings s = s0;
  s.radar.useDevice = true;
  s.radar.rangeKm = 25;
  s.radar.showMap = true;
  s.rain.rangeKm = 50;
  RadarProj p;
  radarProjInit(p, s);
  RainProj q;
  rainProjInit(q, s);
  const double la0 = HLAT - 1.5, lo0 = HLON - 2;
  std::mt19937 g(5);
  std::uniform_int_distribution<int> rise(1, 30), lift(-4500, 4000);
  std::vector<Ring> rings;
  for (int i = 0; i < 12; i++) {
    const double top = HLAT + lift(g) * 1e-4, bot = top - 0.0003 - rise(g) * 1e-4;
    const double l = HLON - 0.55 - rise(g) * 1e-4, r = HLON + 0.55 + rise(g) * 1e-4;
    rings.push_back({RAIN_PACK_LAND, {{bot, l}, {bot - rise(g) * 1e-4, r}, {top + rise(g) * 1e-4, r}, {top, l}}});
  }
  const auto b = pack(la0, lo0, HLAT + 1.5, HLON + 2, rings);
  stage(b);
  CHECK(rainMapInstall() == nullptr, "near-flat bands installed");
  CHECK(radarMapReady(s), "near-flat bands drawn on the plane radar");
  CHECK(rainMapReady(s), "near-flat bands drawn on the rain radar");
  for (int layer = 0; layer < 2; layer++) {
    const bool rain = layer == 1;
    const auto raster = readFile(rain ? rainMapPath() : radarMapPath());
    CHECK(raster.size() > (size_t)(TFT_WIDTH / 4) * TFT_HEIGHT, "near-flat bands: raster on file");
    if (raster.size() <= (size_t)(TFT_WIDTH / 4) * TFT_HEIGHT) continue;

    // The points as RainMap.cpp reads them from the file, projected exactly.
    std::vector<std::pair<float, float>> xy;
    for (auto& rg : rings)
      for (auto& pt : rg.pts) {
        const int32_t dl = (int32_t)(lround(pt.first * 1e4) - lround(la0 * 1e4));
        const int32_t dn = (int32_t)(lround(pt.second * 1e4) - lround(lo0 * 1e4));
        const float lat = (lround(la0 * 1e4) + dl) / 10000.0f, lon = (lround(lo0 * 1e4) + dn) / 10000.0f;
        float x, y;
        if (rain) rainProject(q, lat, lon, x, y);
        else radarProject(p, lat, lon, x, y);
        xy.push_back({x, y});
      }
    int wrong = 0, flat = 0;
    for (int y = 0; y < TFT_HEIGHT; y++) {
      std::vector<int> flip(TFT_WIDTH + 1, 0);
      for (size_t r = 0; r < rings.size(); r++)
        for (int j = 0; j < 4; j++) {
          const auto& a = xy[4 * r + j];
          const auto& c = xy[4 * r + (j + 1) % 4];
          if ((a.second <= y) == (c.second <= y)) continue;
          const float x = a.first + (y - a.second) * (c.first - a.first) / (c.second - a.second);
          if (fabsf(c.second - a.second) < 2) flat++;
          if (x >= TFT_WIDTH) continue;
          flip[x <= 0 ? 0 : (int)ceilf(x)] ^= 1;
        }
      bool inside = false;
      for (int x = 0; x < TFT_WIDTH; x++) {
        inside ^= flip[x];
        if (cls(raster, x, y) != (inside ? RMAP_LAND : RMAP_SEA)) wrong++;
      }
    }
    CHECK(flat >= 12, rain ? "near-flat bands, rain radar: near-flat edges cross rows"
                           : "near-flat bands, plane radar: near-flat edges cross rows");
    CHECK(wrong == 0, rain ? "near-flat bands, rain radar: the land is where the exact edges put it"
                           : "near-flat bands, plane radar: the land is where the exact edges put it");
    if (wrong) printf("  %s: %d pixels differ\n", rain ? "rain" : "plane", wrong);
  }
  rainMapRemove();
}
#endif

// Installing over a map: a bad file, or a failed rename, keeps the old one.
static void testReplace(Settings& s) {
  stage(pack(HLAT - 1.5, HLON - 2, HLAT + 1.5, HLON + 2, {square(RAIN_PACK_LAND, HLAT, HLON, 0.15)}, 11));
  CHECK(rainMapInstall() == nullptr, "first map");
  RainPackInfo info;
  size_t bytes;
  std::vector<uint8_t> junk(64, 0x33);
  stage(junk);
  CHECK(rainMapInstall() != nullptr && rainMapInfo(info, bytes) && info.id == 11, "a bad file keeps the old map");
  stage(pack(HLAT - 1.5, HLON - 2, HLAT + 1.5, HLON + 2, {square(RAIN_PACK_LAND, HLAT, HLON, 0.2)}, 12));
  g_fs.failRenameTo = 1;
  g_fs.failRenameName = "rainmap.dat";
  CHECK(rainMapInstall() != nullptr && rainMapInfo(info, bytes) && info.id == 11, "a failed rename keeps the old map");
  g_fs.failRenameTo = 0;
  stage(pack(HLAT - 1.5, HLON - 2, HLAT + 1.5, HLON + 2, {square(RAIN_PACK_LAND, HLAT, HLON, 0.2)}, 13));
  CHECK(rainMapInstall() == nullptr && rainMapInfo(info, bytes) && info.id == 13 &&
        !LittleFS.exists(rainMapStagingPath()), "a good file replaces it");
  (void)s;
  rainMapRemove();
}

// A factory reset removes the map and both layers: the map's box would give
// away the old location.
static void testFactoryReset(const Settings& s0) {
  Settings s = s0;
  s.radar.useDevice = true;
  s.radar.rangeKm = 15;
  stage(pack(HLAT - 1.5, HLON - 2, HLAT + 1.5, HLON + 2, {square(RAIN_PACK_LAND, HLAT, HLON, 0.3)}));
  CHECK(rainMapInstall() == nullptr && rainMapReady(s) && radarMapReady(s), "map and both layers");
  stage(std::vector<uint8_t>(10, 1));   // an upload left half way
  factoryReset(s);
  CHECK(!LittleFS.exists(rainMapPackPath()) && !LittleFS.exists(rainMapPath()) &&
        !LittleFS.exists(radarMapPath()) && !LittleFS.exists(rainMapStagingPath()), "factory reset removes the map");
}

int main() {
  Settings s;
  s.setDefaults();
  s.clock.lat = (float)HLAT;
  s.clock.lon = (float)HLON;
  s.rain.useDevice = true;
  s.rain.rangeKm = 50;
  s.rain.showMap = true;
#ifdef RAIN_MAP_FILL_ONLY
  testNearFlat(s);
  printf("%d checks, %d failed (fill only)\n", g_checks, g_fail);
  return g_fail ? 1 : 0;
#endif
  testCheck();
  testInstallAndRaster(s);
  testRadar(s);
  testArchipelago(s);
  testManyLakes(s);
  testBuildBackoff(s);
  testBuildHeap(s);
  testFarPoints(s);
  testReplace(s);
  testFactoryReset(s);
  printf("%d checks, %d failed\n", g_checks, g_fail);
  return g_fail ? 1 : 0;
}
