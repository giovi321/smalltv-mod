#include "RainMap.h"
#include <LittleFS.h>
#include <math.h>
#include "config.h"
#if !defined(WITH_RAIN) || WITH_RAIN   // compiled out with -D WITH_RAIN=0
#include "RainClient.h"

using smalltv::RainPackInfo;

uint8_t cropFor(float lat, uint16_t rangeKm);   // RainClient.cpp

static const int W = TFT_WIDTH, H = TFT_HEIGHT;
static const int ROW_BYTES = TFT_WIDTH / 4;              // 2 bits per pixel

const char* rainMapPath()        { return RAIN_MAP_LAYER_PATH; }
const char* rainMapPackPath()    { return RAIN_MAP_PACK_PATH; }
const char* rainMapStagingPath() { return RAIN_MAP_STAGE_PATH; }
const char* radarMapPath()       { return RADAR_MAP_LAYER_PATH; }

static float merc(float latDeg) {
  const float r = latDeg * (float)PI / 180.0f;
  return logf(tanf((float)PI / 4.0f + r / 2.0f));
}

static float roundedCoord(float v) {   // as the tile URL carries it (RAIN_COORD_DECIMALS = 2)
  return lroundf(v * 100.0f) / 100.0f;
}

void rainProjInit(RainProj& p, const Settings& s) {
  const float lat = roundedCoord(rainLat(s));
  p.cLon = roundedCoord(rainLon(s));
  p.cMerc = merc(lat);
  const int K = cropFor(rainLat(s), s.rain.rangeKm);
  p.cx0 = (float)((RAIN_TILE_SIZE - K) / 2);
  p.k = (float)(W - 1) / (float)(K > 1 ? K - 1 : 1);
}

// The decoder maps screen pixel x to tile pixel cx0 + x * (K-1) / 239, and
// the tile is centred on the home position (tile coordinate 128.0).
void rainProject(const RainProj& p, float lat, float lon, float& x, float& y) {
  const float world = (float)(RAIN_TILE_SIZE << RAIN_ZOOM);   // world size in px at the radar zoom
  const float tx = RAIN_TILE_SIZE / 2 + (lon - p.cLon) * world / 360.0f;
  const float ty = RAIN_TILE_SIZE / 2 - (merc(lat) - p.cMerc) * world / (2.0f * (float)PI);
  x = (tx - 0.5f - p.cx0) * p.k;   // pixel centres at integer screen coordinates
  y = (ty - 0.5f - p.cx0) * p.k;
}

void radarProjInit(RadarProj& p, const Settings& s) {
  p.lat = radarLat(s);
  p.lon = radarLon(s);
  const float range = s.radar.rangeKm ? (float)s.radar.rangeKm : 1.0f;
  p.ky = 111.0f * RADAR_MAP_RING_PX / range;
  p.kx = p.ky * cosf(p.lat * (float)PI / 180.0f);
}

void radarProject(const RadarProj& p, float lat, float lon, float& x, float& y) {
  x = W / 2 + (lon - p.lon) * p.kx;
  y = H / 2 - (lat - p.lat) * p.ky;
}

bool radarMapCovers(const Settings& s, const RainPackInfo& info) {
  RadarProj p;
  radarProjInit(p, s);
  // The whole screen, corners included: a pixel outside the box would show sea.
  const float dLat = (H / 2 + 1) / p.ky, dLon = (W / 2 + 1) / p.kx;
  return (p.lat - dLat) * 10000.0f >= info.lat0 && (p.lat + dLat) * 10000.0f <= info.lat1 &&
         (p.lon - dLon) * 10000.0f >= info.lon0 && (p.lon + dLon) * 10000.0f <= info.lon1;
}

#if RAIN_MAP_SUPPORTED

// Identifies a layer: what its projection depends on, and the map file.
struct MapKey {
  uint32_t magic;            // which screen: KEY_RAIN or KEY_RADAR
  int32_t  a, b;             // rain: the rounded home (1e-2 deg); radar: home (1e-4 deg)
  uint16_t c;                // rain: the crop size; radar: the range (km)
  uint16_t points;
  uint32_t id;               // the map file's id
};
static const uint32_t KEY_RAIN  = 0x34504D52;   // "RMP4"
static const uint32_t KEY_RADAR = 0x35504D52;   // "RMP5"
static const size_t   LAYER_BYTES = sizeof(MapKey) + (size_t)ROW_BYTES * TFT_HEIGHT;

// One layer on file, what it was built for, and the last failed build.
struct Layer {
  const char* path;
  MapKey   key;
  bool     ok;               // key checked against the file
  uint32_t buildMs;
  bool     failed;           // the build for failKey failed at failAt
  MapKey   failKey;
  uint32_t failAt;
};
static Layer g_rainLayer  = {RAIN_MAP_LAYER_PATH, {}, false, 0, false, {}, 0};
static Layer g_radarLayer = {RADAR_MAP_LAYER_PATH, {}, false, 0, false, {}, 0};
uint32_t rainMapBuildMs()  { return g_rainLayer.buildMs; }
uint32_t radarMapBuildMs() { return g_radarLayer.buildMs; }

typedef void (*ProjFn)(const void* ctx, float lat, float lon, float& x, float& y);
static void rainProjFn(const void* c, float lat, float lon, float& x, float& y) { rainProject(*(const RainProj*)c, lat, lon, x, y); }
static void radarProjFn(const void* c, float lat, float lon, float& x, float& y) { radarProject(*(const RadarProj*)c, lat, lon, x, y); }

static void forget(Layer& L) { L.ok = false; L.failed = false; }

static void dropLayers() {
  LittleFS.remove(RAIN_MAP_LAYER_PATH);
  LittleFS.remove(RADAR_MAP_LAYER_PATH);
  forget(g_rainLayer);
  forget(g_radarLayer);
}

// Free bytes on LittleFS (as RainClient's fsFreeBytes).
static size_t fsFree() {
#if defined(SMALLTV_ESP8266)
  FSInfo info;
  if (!LittleFS.info(info)) return 0;
  return info.totalBytes > info.usedBytes ? info.totalBytes - info.usedBytes : 0;
#else
  size_t t = LittleFS.totalBytes(), u = LittleFS.usedBytes();
  return t > u ? t - u : 0;
#endif
}

static size_t fileSize(const char* path) {
  File f = LittleFS.open(path, "r");
  if (!f) return 0;
  const size_t n = f.size();
  f.close();
  return n;
}

static bool readHead(File& f, RainPackInfo& o) {
  uint8_t h[smalltv::RAIN_PACK_HEAD];
  if (f.read(h, sizeof h) != sizeof h) return false;
  return smalltv::rainPackHead(h, f.size(), o) == nullptr;
}

bool rainMapInfo(RainPackInfo& info, size_t& bytes) {
  File f = LittleFS.open(RAIN_MAP_PACK_PATH, "r");
  if (!f) return false;
  bytes = f.size();
  const bool ok = readHead(f, info);
  f.close();
  return ok;
}

// Room for a map of `bytes`: the file, both layers and RAIN_FS_KEEP_FREE
// for the rest of the firmware, counting what the old map and layers free.
// The rain frames are a cache: when they hold the room, they go (the next
// refresh fetches them again, as after a theme install).
static bool makeRoom(size_t bytes, size_t freed) {
  const size_t need = bytes + 2 * LAYER_BYTES + RAIN_FS_KEEP_FREE;
  if (fsFree() + freed >= need) return true;
  rainRemoveAll();
  return fsFree() + freed >= need;
}

bool rainMapUploadRoom() {
  return makeRoom(smalltv::RAIN_PACK_MAX_BYTES, fileSize(RAIN_MAP_PACK_PATH) +
                  fileSize(RAIN_MAP_LAYER_PATH) + fileSize(RADAR_MAP_LAYER_PATH));
}

const char* rainMapInstall() {
  File f = LittleFS.open(RAIN_MAP_STAGE_PATH, "r");
  if (!f) return "No map file in the request";
  const size_t n = f.size();
  if (n > smalltv::RAIN_PACK_MAX_BYTES) { f.close(); LittleFS.remove(RAIN_MAP_STAGE_PATH); return "Map file too large"; }
  uint8_t* buf = (uint8_t*)malloc(n ? n : 1);
  if (!buf) { f.close(); LittleFS.remove(RAIN_MAP_STAGE_PATH); return "Not enough memory to check the map"; }
  const bool read = f.read(buf, n) == n;
  f.close();
  RainPackInfo info;
  const char* why = read ? smalltv::rainPackCheck(buf, n, info) : "Cannot read the upload";
  free(buf);
  // The staged file already holds its own room: the layers and the reserve.
  if (!why && !makeRoom(0, fileSize(RAIN_MAP_PACK_PATH) + fileSize(RAIN_MAP_LAYER_PATH) + fileSize(RADAR_MAP_LAYER_PATH)))
    why = "Not enough storage for the map";
  if (why) { LittleFS.remove(RAIN_MAP_STAGE_PATH); return why; }
  // Renamed over the old map (lfs_rename replaces its target), so a power
  // cut leaves one map or the other, never none.
  if (!LittleFS.rename(RAIN_MAP_STAGE_PATH, RAIN_MAP_PACK_PATH)) { LittleFS.remove(RAIN_MAP_STAGE_PATH); return "Cannot store the map"; }
  dropLayers();   // rebuilt from the new file
  return nullptr;
}

void rainMapRemove() {
  LittleFS.remove(RAIN_MAP_PACK_PATH);
  LittleFS.remove(RAIN_MAP_STAGE_PATH);
  dropLayers();
}

static inline void plot(uint8_t* buf, int x, int y, uint8_t cls) {
  if (x < 0 || x >= W || y < 0 || y >= H) return;
  uint8_t& b = buf[y * ROW_BYTES + (x >> 2)];
  const int sh = (x & 3) * 2;
  b = (uint8_t)((b & ~(3 << sh)) | (cls << sh));
}

// Bresenham. A border is dashed (3 on, 3 off) so it never reads as a coast.
static void line(uint8_t* buf, float fx0, float fy0, float fx1, float fy1, uint8_t cls) {
  if ((fx0 < 0 && fx1 < 0) || (fy0 < 0 && fy1 < 0) || (fx0 >= W && fx1 >= W) || (fy0 >= H && fy1 >= H)) return;
  int x0 = (int)lroundf(fx0), y0 = (int)lroundf(fy0), x1 = (int)lroundf(fx1), y1 = (int)lroundf(fy1);
  const int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
  const int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
  int err = dx + dy, step = 0;
  for (;;) {
    if (cls != RMAP_BORDER || (step / 3) % 2 == 0) plot(buf, x0, y0, cls);
    step++;
    if (x0 == x1 && y0 == y1) break;
    const int e2 = 2 * err;
    if (e2 >= dy) { err += dy; x0 += sx; }
    if (e2 <= dx) { err += dx; y0 += sy; }
  }
}

// The file in memory (checked when it was installed; the whole of it again here).
struct Pack {
  RainPackInfo info;
  uint8_t* buf = nullptr;
  const uint8_t* ring(uint16_t i) const { return buf + smalltv::RAIN_PACK_HEAD + (size_t)i * smalltv::RAIN_PACK_RING; }
  const uint8_t* point(uint16_t i) const {
    return buf + smalltv::RAIN_PACK_HEAD + (size_t)info.rings * smalltv::RAIN_PACK_RING + (size_t)i * 4;
  }
};

static bool loadPack(Pack& p) {
  File f = LittleFS.open(RAIN_MAP_PACK_PATH, "r");
  if (!f) return false;
  const size_t n = f.size();
  p.buf = n <= smalltv::RAIN_PACK_MAX_BYTES ? (uint8_t*)malloc(n ? n : 1) : nullptr;
  const bool ok = p.buf && f.read(p.buf, n) == n && smalltv::rainPackCheck(p.buf, n, p.info) == nullptr;
  f.close();
  if (!ok) { free(p.buf); p.buf = nullptr; }
  return ok;
}

// An edge the clip to the map box made (along a side of the box): no coast there.
static bool boxEdge(const Pack& p, uint16_t a, uint16_t b) {
  const uint8_t* pa = p.point(a);
  const uint8_t* pb = p.point(b);
  const uint16_t la = smalltv::rainPackU16(pa), oa = smalltv::rainPackU16(pa + 2);
  const uint16_t lb = smalltv::rainPackU16(pb), ob = smalltv::rainPackU16(pb + 2);
  const uint16_t latMax = (uint16_t)(p.info.lat1 - p.info.lat0), lonMax = (uint16_t)(p.info.lon1 - p.info.lon0);
  if (la == lb && (la == 0 || la == latMax)) return true;
  if (oa == ob && (oa == 0 || oa == lonMax)) return true;
  return false;
}

// The crossings a row keeps: only those on the screen. One left of it only
// flips the parity the row starts with; one right of it changes nothing
// that is drawn. So a row across a long archipelago, with many crossings
// over the whole box, still fills right.
static const int MAX_XS = W;

static bool build(const Pack& pk, ProjFn proj, const void* ctx, Layer& L, const MapKey& key) {
  const uint32_t t0 = millis();
  const uint16_t np = pk.info.points, nr = pk.info.rings;
  uint8_t* buf = (uint8_t*)calloc(ROW_BYTES * H, 1);   // all sea
  float* xy = (float*)malloc(sizeof(float) * 2 * (np ? np : 1));
  float* xs = (float*)malloc(sizeof(float) * MAX_XS);
  if (!buf || !xy || !xs) { free(buf); free(xy); free(xs); return false; }
  for (uint16_t i = 0; i < np; i++) {
    const uint8_t* q = pk.point(i);
    proj(ctx, (pk.info.lat0 + smalltv::rainPackU16(q)) / 10000.0f,
         (pk.info.lon0 + smalltv::rainPackU16(q + 2)) / 10000.0f, xy[2 * i], xy[2 * i + 1]);
  }

  // Land: even-odd scanline fill over the land and lake rings together, so a
  // lake (a ring inside the land) comes out as water. A pixel x is inside
  // when an odd number of crossings lie at or left of it.
  for (int y = 0; y < H; y++) {
    int n = 0;
    bool insideAt0 = false;   // parity of the crossings left of the screen
    for (uint16_t r = 0; r < nr; r++) {
      const uint8_t* rg = pk.ring(r);
      if (rg[4] == smalltv::RAIN_PACK_BORDER) continue;
      const uint16_t first = smalltv::rainPackU16(rg), count = smalltv::rainPackU16(rg + 2);
      for (uint16_t j = 0; j < count; j++) {
        const uint16_t a = first + j, b = first + (j + 1) % count;
        const float y1 = xy[2 * a + 1], y2 = xy[2 * b + 1];
        if ((y1 <= y) == (y2 <= y)) continue;
        const float x1 = xy[2 * a], x2 = xy[2 * b];
        const float x = x1 + (y - y1) * (x2 - x1) / (y2 - y1);
        if (x <= 0) insideAt0 = !insideAt0;          // fills from pixel 0 on
        else if (x < W && n < MAX_XS) xs[n++] = x;    // at most one per pixel column matters
      }
    }
    for (int i = 1; i < n; i++) {   // insertion sort: a few crossings per row
      float v = xs[i];
      int j = i - 1;
      while (j >= 0 && xs[j] > v) { xs[j + 1] = xs[j]; j--; }
      xs[j + 1] = v;
    }
    bool inside = insideAt0;
    int from = 0;
    for (int i = 0; i <= n; i++) {
      const int to = i < n ? (int)ceilf(xs[i]) : W;   // pixels from..to-1 share one parity
      if (inside) for (int x = from; x < to && x < W; x++) plot(buf, x, y, RMAP_LAND);
      from = to;
      inside = !inside;
    }
    if ((y & 15) == 15) yield();
  }
  free(xs);

  // Coast and lake shores, then the borders over them.
  for (int pass = 0; pass < 2; pass++) {
    for (uint16_t r = 0; r < nr; r++) {
      const uint8_t* rg = pk.ring(r);
      const bool border = rg[4] == smalltv::RAIN_PACK_BORDER;
      if (border != (pass == 1)) continue;
      const uint16_t first = smalltv::rainPackU16(rg), count = smalltv::rainPackU16(rg + 2);
      const uint16_t edges = border ? count - 1 : count;
      for (uint16_t j = 0; j < edges; j++) {
        const uint16_t a = first + j, b = first + (j + 1) % count;
        if (!border && boxEdge(pk, a, b)) continue;
        line(buf, xy[2 * a], xy[2 * a + 1], xy[2 * b], xy[2 * b + 1], border ? RMAP_BORDER : RMAP_COAST);
      }
    }
  }
  free(xy);

  bool ok = false;
  File f = LittleFS.open(L.path, "w");
  if (f) {
    ok = f.write((const uint8_t*)&key, sizeof key) == sizeof key &&
         f.write(buf, ROW_BYTES * H) == (size_t)(ROW_BYTES * H);
    f.close();
  }
  free(buf);
  if (!ok) LittleFS.remove(L.path);
  L.buildMs = millis() - t0;
  return ok;
}

// The layer for `want`: the one on file when its key matches, else built.
// A build that failed (no heap, no room on LittleFS) is not tried again for
// the same key until RAIN_MAP_RETRY_MS has passed: the screens are redrawn
// often, and each try reads the map and writes flash.
static bool layerReady(Layer& L, const MapKey& want, ProjFn proj, const void* ctx) {
  if (L.ok && memcmp(&L.key, &want, sizeof want) == 0) return true;
  L.ok = false;
  if (L.failed && memcmp(&L.failKey, &want, sizeof want) == 0 && millis() - L.failAt < RAIN_MAP_RETRY_MS) return false;
  File f = LittleFS.open(L.path, "r");
  if (f) {
    MapKey have;
    const bool same = f.read((uint8_t*)&have, sizeof have) == sizeof have &&
                      memcmp(&have, &want, sizeof want) == 0 &&
                      f.size() == LAYER_BYTES;
    f.close();
    if (same) { L.key = want; L.ok = true; L.failed = false; return true; }
  }
  Pack pk;
  const bool built = loadPack(pk) && build(pk, proj, ctx, L, want);
  free(pk.buf);
  if (!built) {
    L.failed = true;
    L.failKey = want;
    L.failAt = millis();
    return false;
  }
  L.key = want;
  L.ok = true;
  L.failed = false;
  return true;
}

bool rainMapReady(const Settings& s) {
  if (!s.rain.showMap) return false;
  RainPackInfo info;
  size_t bytes;
  if (!rainMapInfo(info, bytes)) return false;
  const long la = lroundf(rainLat(s) * 10000.0f), lo = lroundf(rainLon(s) * 10000.0f);
  if (la <= info.lat0 || la >= info.lat1 || lo <= info.lon0 || lo >= info.lon1) return false;   // home outside the map

  MapKey want;
  memset(&want, 0, sizeof want);
  want.magic = KEY_RAIN;
  want.a = lroundf(rainLat(s) * 100.0f);
  want.b = lroundf(rainLon(s) * 100.0f);
  want.c = cropFor(rainLat(s), s.rain.rangeKm);
  want.points = info.points;
  want.id = info.id;
  RainProj p;
  rainProjInit(p, s);
  return layerReady(g_rainLayer, want, rainProjFn, &p);
}

bool radarMapReady(const Settings& s) {
  if (!s.radar.showMap) return false;
  if (radarLat(s) == 0.0f && radarLon(s) == 0.0f) return false;
  RainPackInfo info;
  size_t bytes;
  if (!rainMapInfo(info, bytes) || !radarMapCovers(s, info)) return false;
  MapKey want;
  memset(&want, 0, sizeof want);
  want.magic = KEY_RADAR;
  want.a = lroundf(radarLat(s) * 10000.0f);
  want.b = lroundf(radarLon(s) * 10000.0f);
  want.c = s.radar.rangeKm;
  want.points = info.points;
  want.id = info.id;
  RadarProj p;
  radarProjInit(p, s);
  return layerReady(g_radarLayer, want, radarProjFn, &p);
}

bool rainMapRows(const char* path, int y0, int rows, uint8_t* out) {
  File f = LittleFS.open(path, "r");
  if (!f) return false;
  const size_t raster = (size_t)(ROW_BYTES * H);
  const bool ok = f.size() >= raster && y0 >= 0 && rows >= 0 && y0 + rows <= H &&
                  f.seek(f.size() - raster + (size_t)y0 * ROW_BYTES) &&
                  f.read(out, (size_t)rows * ROW_BYTES) == (size_t)rows * ROW_BYTES;
  f.close();
  return ok;
}

#else   // ESP8266: no map

bool rainMapReady(const Settings&) { return false; }
bool radarMapReady(const Settings&) { return false; }
bool rainMapRows(const char*, int, int, uint8_t*) { return false; }
bool rainMapUploadRoom() { return false; }
uint32_t rainMapBuildMs() { return 0; }
uint32_t radarMapBuildMs() { return 0; }
const char* rainMapInstall() { LittleFS.remove(RAIN_MAP_STAGE_PATH); return "The map needs an ESP32 board"; }
void rainMapRemove() {
  LittleFS.remove(RAIN_MAP_PACK_PATH);
  LittleFS.remove(RAIN_MAP_STAGE_PATH);
  LittleFS.remove(RAIN_MAP_LAYER_PATH);
  LittleFS.remove(RADAR_MAP_LAYER_PATH);
}
bool rainMapInfo(RainPackInfo&, size_t&) { return false; }

#endif  // RAIN_MAP_SUPPORTED
#endif  // WITH_RAIN
