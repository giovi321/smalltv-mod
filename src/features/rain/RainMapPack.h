// RainMapPack.h - the map file the web page uploads for the radars.
//
// Pure logic: no Arduino headers, so the native tests and the fuzzer
// (tests/fuzz/fuzz_map.cpp) can run it. The page (webui.html, rmBuild)
// downloads Natural Earth land, lakes and land borders in the browser, clips
// them to a box around the radars' locations, and uploads this file;
// RainMap.cpp draws it under the rain and the plane radar.
//
// Layout, little-endian:
//   0   "RMP2"
//   4   int32 lat0, lon0, lat1, lon1   box, 1e-4 degree (lat0 < lat1, lon0 < lon1)
//   20  uint16 points, uint16 rings
//   24  uint32 id                      set by the page (its build time): a new file, a new raster
//   28  rings x { uint16 first, uint16 count, uint8 kind, uint8 0 }
//   ..  points x { uint16 dlat, uint16 dlon }   offsets from lat0/lon0, 1e-4 degree
// kind: 0 land and 1 lake are closed rings (filled even-odd together, so a
// lake inside land is water), 2 border is an open line.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace smalltv {

static const uint32_t RAIN_PACK_MAGIC = 0x32504D52;   // "RMP2"
static const size_t   RAIN_PACK_HEAD = 28;
static const size_t   RAIN_PACK_RING = 6;
static const uint16_t RAIN_PACK_MAX_POINTS = 8000;
static const uint16_t RAIN_PACK_MAX_RINGS = 1500;
static const size_t   RAIN_PACK_MAX_BYTES = RAIN_PACK_HEAD + RAIN_PACK_MAX_RINGS * RAIN_PACK_RING + RAIN_PACK_MAX_POINTS * 4;
enum RainPackKind : uint8_t { RAIN_PACK_LAND = 0, RAIN_PACK_LAKE = 1, RAIN_PACK_BORDER = 2 };

struct RainPackInfo {
  int32_t  lat0, lon0, lat1, lon1;
  uint16_t points, rings;
  uint32_t id;
};

inline uint16_t rainPackU16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
inline uint32_t rainPackU32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

// The header alone (the first RAIN_PACK_HEAD bytes): sizes and box. `total`
// is the file size. Returns nullptr when it is a usable map file, else why not.
inline const char* rainPackHead(const uint8_t* p, size_t total, RainPackInfo& o) {
  if (total < RAIN_PACK_HEAD) return "Map file too short";
  if (rainPackU32(p) != RAIN_PACK_MAGIC) return "Not a map file";
  o.lat0 = (int32_t)rainPackU32(p + 4);
  o.lon0 = (int32_t)rainPackU32(p + 8);
  o.lat1 = (int32_t)rainPackU32(p + 12);
  o.lon1 = (int32_t)rainPackU32(p + 16);
  o.points = rainPackU16(p + 20);
  o.rings = rainPackU16(p + 22);
  o.id = rainPackU32(p + 24);
  if (o.lat0 < -850000 || o.lat1 > 850000 || o.lon0 < -1800000 || o.lon1 > 1800000 ||
      o.lat0 >= o.lat1 || o.lon0 >= o.lon1)
    return "Map box out of range";
  if (o.lat1 - o.lat0 > 65535 || o.lon1 - o.lon0 > 65535) return "Map box too large";
  if (o.points > RAIN_PACK_MAX_POINTS || o.rings > RAIN_PACK_MAX_RINGS) return "Map too detailed";
  if (total != RAIN_PACK_HEAD + (size_t)o.rings * RAIN_PACK_RING + (size_t)o.points * 4)
    return "Map file size does not match its header";
  return nullptr;
}

// The whole file in memory: header, every ring inside the point list, every
// point inside the box. Returns nullptr when it is valid, else why not.
inline const char* rainPackCheck(const uint8_t* p, size_t total, RainPackInfo& o) {
  const char* why = rainPackHead(p, total, o);
  if (why) return why;
  const uint8_t* r = p + RAIN_PACK_HEAD;
  for (uint16_t i = 0; i < o.rings; i++, r += RAIN_PACK_RING) {
    const uint16_t first = rainPackU16(r), count = rainPackU16(r + 2);
    const uint8_t kind = r[4];
    if (kind > RAIN_PACK_BORDER) return "Unknown ring kind";
    if (count < (kind == RAIN_PACK_BORDER ? 2 : 3)) return "Ring too short";
    if ((uint32_t)first + count > o.points) return "Ring outside the point list";
  }
  const uint8_t* q = r;
  const uint32_t spanLat = (uint32_t)(o.lat1 - o.lat0), spanLon = (uint32_t)(o.lon1 - o.lon0);
  for (uint16_t i = 0; i < o.points; i++, q += 4)
    if (rainPackU16(q) > spanLat || rainPackU16(q + 2) > spanLon) return "Point outside the map box";
  return nullptr;
}

}  // namespace smalltv
