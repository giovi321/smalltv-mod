// RainMap.h - a base map under the rain radar and the plane radar (land,
// sea, coast, borders).
//
// The web page builds a map file for the radars' locations (RainMapPack.h)
// from Natural Earth and uploads it (/api/rain/map, RainMapWeb.h). For a
// screen the file covers, the map is drawn once per location/range into a
// 2-bit layer of the screen (14.4 KB: sea, land, coast, border), which the
// rain blit blends under the echoes and the plane radar draws as its
// background. Without a file, or outside its box, the screens look as
// before. The SmallTV Pro (8 MB) only: the ESP8266 has no heap for the
// build, and the 4 MB ESP32 boards' OTA slots have no flash to spare for it.
//
// The rain layer uses the frame's own projection (rainProject): a frame is
// a Mercator crop of a zoom-7 tile centred on the rounded home position, so
// the map lands on the same pixels as the rain. The plane radar's uses the
// scope's flat-earth projection (radarProject).
#pragma once
#include <Arduino.h>
#include "Settings.h"
#include "RainMapPack.h"

#ifndef RAIN_MAP_SUPPORTED   // the host tests and the simulator set it to 1
#if defined(SMALLTV_ESP32_PRO)
#define RAIN_MAP_SUPPORTED 1
#else
#define RAIN_MAP_SUPPORTED 0
#endif
#endif

enum RainMapClass : uint8_t { RMAP_SEA = 0, RMAP_LAND = 1, RMAP_COAST = 2, RMAP_BORDER = 3 };

// Screen position (pixels, fractional) of lat/lon on the frames for this home and range.
struct RainProj {
  float cLon, cMerc;     // tile centre: the rounded home position
  float cx0;             // first tile pixel of the crop
  float k;               // screen px per tile px
};
void rainProjInit(RainProj& p, const Settings& s);
void rainProject(const RainProj& p, float lat, float lon, float& x, float& y);

// The plane radar's flat-earth projection (RadarMode): the radar home at the
// screen centre, the range ring RADAR_MAP_RING_PX from it.
#define RADAR_MAP_RING_PX 112
struct RadarProj { float lat, lon, kx, ky; };   // home, px per degree
void radarProjInit(RadarProj& p, const Settings& s);
void radarProject(const RadarProj& p, float lat, float lon, float& x, float& y);
// The map file covers the plane radar's whole screen.
bool radarMapCovers(const Settings& s, const smalltv::RainPackInfo& info);

// Map layer for the current settings: built (or rebuilt) when missing or
// stale. False when the map is off or not supported, there is no map file, the
// home is outside it, or there was no heap: the caller blits without a map.
bool rainMapReady(const Settings& s);
// The same map for the plane radar (radar.showMap), from the same map file.
bool radarMapReady(const Settings& s);
const char* radarMapPath();       // its raster layer
uint32_t radarMapBuildMs();
// `rows` rows of a raster layer from row y0 (TFT_WIDTH / 4 bytes each, 2 bits
// per pixel, RainMapClass), for a screen that draws without a frame buffer.
bool rainMapRows(const char* path, int y0, int rows, uint8_t* out);
const char* rainMapPath();        // the raster layer
const char* rainMapPackPath();    // the uploaded map file
const char* rainMapStagingPath(); // an upload in progress
// Room for an upload of the largest map file, both layers and
// RAIN_FS_KEEP_FREE; the rain frames (a cache) go when they hold it.
bool rainMapUploadRoom();
// The uploaded file at the staging path: checked whole, then renamed over the
// map (the layers are rebuilt from it). Returns nullptr, or why not.
const char* rainMapInstall();
void rainMapRemove();
// The installed map, if any (false: none, or unreadable).
bool rainMapInfo(smalltv::RainPackInfo& info, size_t& bytes);
uint32_t rainMapBuildMs();        // last raster build time
// Why the last build of a layer failed (no heap, no room on LittleFS, a map
// file it cannot read), or nullptr when it did not. Reset when a map is installed or removed.
const char* rainMapBuildError();
const char* radarMapBuildError();
