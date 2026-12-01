#include "RadarMode.h"
#include <Arduino_GFX_Library.h>
#include <math.h>
#include "Gfx.h"
#include "RadarClient.h"
#include "config.h"
#if !defined(WITH_RAIN) || WITH_RAIN
#include "RainMap.h"
#define RADAR_HAS_MAP RAIN_MAP_SUPPORTED
#else
#define RADAR_HAS_MAP 0
#endif

RadarMode g_radarMode;

#define C_MAGENTA gfxTint(0x00F81F)   // speed vector (not in the shared palette)

static uint16_t tintRadarColor(uint32_t rgb) {
  return gfxTint(RGB565(rgb >> 16, rgb >> 8, rgb & 0xFF));
}

// Radar geometry (square 240x240 panel; the circle leaves the corners empty).
static const int CX = TFT_WIDTH / 2;
static const int CY = TFT_HEIGHT / 2;
static const int RR = 112;                 // outer ring radius, px

// dist/bearing polar -> screen xy (bearing 0 = N = up, cw).
static void polar(float distPx, float brgDeg, int& x, int& y) {
  float a = brgDeg * (float)PI / 180.0f;
  x = CX + (int)lroundf(distPx * sinf(a));
  y = CY - (int)lroundf(distPx * cosf(a));
}

// Flat-earth home-relative dist/bearing (mirrors RadarClient, for airports).
static void geo(float homeLat, float homeLon, float lat, float lon,
                float& distKm, float& brg) {
  float dLat = (lat - homeLat) * 111.0f;
  float dLon = (lon - homeLon) * 111.0f * cosf(homeLat * (float)PI / 180.0f);
  distKm = sqrtf(dLat * dLat + dLon * dLon);
  brg = atan2f(dLon, dLat) * 180.0f / (float)PI;
  if (brg < 0) brg += 360.0f;
}

// The background: black, or the map (land, sea, coast, borders) from the
// map file uploaded in the Rain tab, drawn a band of rows at a time.
static void drawBackground(Arduino_GFX* gfx, const Settings& s) {
#if RADAR_HAS_MAP
  if (radarMapReady(s)) {
    static const int BAND = 8;
    uint8_t*  cls = (uint8_t*)malloc(TFT_WIDTH / 4 * BAND);
    uint16_t* row = (uint16_t*)malloc(sizeof(uint16_t) * TFT_WIDTH);
    bool ok = cls && row;
    if (ok) {
      const uint16_t col[4] = {
        gfxTint(RGB565(4, 12, 30)),      // sea
        gfxTint(RGB565(30, 34, 26)),     // land
        gfxTint(RGB565(70, 85, 105)),    // coast: dimmer than on the rain screen, under the rings
        gfxTint(RGB565(120, 100, 50)),   // border
      };
      for (int y0 = 0; ok && y0 < TFT_HEIGHT; y0 += BAND) {
        const int n = TFT_HEIGHT - y0 < BAND ? TFT_HEIGHT - y0 : BAND;
        ok = rainMapRows(radarMapPath(), y0, n, cls);
        for (int r = 0; ok && r < n; r++) {
          const uint8_t* c = cls + r * (TFT_WIDTH / 4);
          for (int x = 0; x < TFT_WIDTH; x++) row[x] = col[(c[x >> 2] >> ((x & 3) * 2)) & 3];
          gfx->draw16bitRGBBitmap(0, y0 + r, row, TFT_WIDTH, 1);
        }
      }
    }
    free(cls);
    free(row);
    if (ok) return;
  }
#else
  (void)s;
#endif
  gfx->fillScreen(C_BLACK);
}

// Marker radius scaled by the UI-size factor (min 2 px so it stays visible).
static int scaleR(float base, float k) {
  int v = (int)lroundf(base * k);
  return v < 2 ? 2 : v;
}

// Filled heading triangle centred at (x,y), nose pointing along track (deg, cw N).
// `k` scales the triangle with the UI-size setting.
static void planeTri(Arduino_GFX* gfx, int x, int y, float trackDeg, float k, uint16_t color) {
  const float L = 12.0f * k, W = 8.0f * k, B = 7.0f * k;  // nose, half-width, tail setback
  float th = trackDeg * (float)PI / 180.0f;
  float ct = cosf(th), st = sinf(th);
  // local (lx=right, ly=nose) -> screen: sx = x + lx*ct + ly*st; sy = y + lx*st - ly*ct
  int nx = x + (int)lroundf(0 * ct + L * st);
  int ny = y + (int)lroundf(0 * st - L * ct);
  int lx = x + (int)lroundf(-W * ct + (-B) * st);
  int ly = y + (int)lroundf(-W * st - (-B) * ct);
  int rx = x + (int)lroundf(W * ct + (-B) * st);
  int ry = y + (int)lroundf(W * st - (-B) * ct);
  gfx->fillTriangle(nx, ny, lx, ly, rx, ry, color);
}

// Label bounding box + AABB overlap test, used to declutter callsigns: labels
// are placed nearest-first and any that would collide with one already drawn are
// dropped (the plane's triangle still shows).
struct LblBox { int16_t x, y, w, h; };
static bool boxHit(const LblBox& a, const LblBox& b) {
  return !(a.x + a.w <= b.x || b.x + b.w <= a.x ||
           a.y + a.h <= b.y || b.y + b.h <= a.y);
}

// ---- the radar view --------------------------------------------------------
static void drawRadar(const Settings& s) {
  Arduino_GFX* gfx = gfxDev();
  if (!gfx) return;
  const float range = (float)s.radar.rangeKm;
  const uint8_t sc = s.radar.uiScale;                             // 0=small,1=med,2=large
  const uint8_t txt = (sc == 0) ? 1 : 2;                          // built-in font scale
  const float   k = (sc == 0) ? 0.65f : (sc == 2 ? 1.5f : 1.0f);  // marker geometry scale
  const int lblDX = scaleR(9, k);
  drawBackground(gfx, s);

  // Independent radar colors; the grid remains one pixel wide.
  const uint16_t markerColor = tintRadarColor(s.radar.markerColor);
  const uint16_t gridColor = tintRadarColor(s.radar.lineColor);
  const uint16_t textColor = tintRadarColor(s.radar.textColor);
  const uint16_t airportColor = tintRadarColor(s.radar.airportColor);
  gfx->drawCircle(CX, CY, RR, gridColor);
  gfx->drawCircle(CX, CY, RR / 2, gridColor);
  gfx->drawFastVLine(CX, CY - RR, 2 * RR, gridColor);
  gfx->drawFastHLine(CX - RR, CY, 2 * RR, gridColor);
  gfxDrawCentered("N", CY - RR + 2, txt, textColor);   // just inside the top of the ring

  // Home-area airports (projected like aircraft).
  int ad = scaleR(5, k);
  for (uint8_t i = 0; i < s.radar.airportCount; i++) {
    float d, b;
    geo(radarLat(s), radarLon(s), s.radar.airports[i].lat, s.radar.airports[i].lon, d, b);
    if (d > range) continue;
    int x, y;
    polar(d / range * RR, b, x, y);
    // Airport diamonds and names share one color.
    gfx->drawLine(x, y - ad, x + ad, y, airportColor);
    gfx->drawLine(x + ad, y, x, y + ad, airportColor);
    gfx->drawLine(x, y + ad, x - ad, y, airportColor);
    gfx->drawLine(x - ad, y, x, y - ad, airportColor);
    if (s.radar.airports[i].icao[0]) {
      gfx->setTextSize(txt);
      gfx->setTextColor(airportColor);
      gfx->setCursor(x + ad + 3, y - ad - 1);
      gfx->print(s.radar.airports[i].icao);
    }
  }

  // Aircraft, nearest first.
  uint8_t n = radarCount();
  LblBox  lbl[MAX_AIRCRAFT];    // labels already placed (for declutter)
  uint8_t nLbl = 0;
  for (uint8_t i = 0; i < n; i++) {
    const Aircraft& a = aircraftAt(i);

    if (a.distKm > range) {                 // beyond the ring -> bearing dot on rim
      if (!s.radar.showRimDots) continue;
      int x, y;
      polar(RR, a.bearingDeg, x, y);
      gfx->fillCircle(x, y, scaleR(3, k), markerColor);
      continue;
    }

    int x, y;
    polar(a.distKm / range * RR, a.bearingDeg, x, y);

    if (s.radar.showVectors && !isnan(a.gs) && !isnan(a.track)) {
      float th = a.track * (float)PI / 180.0f;
      float len = constrain(a.gs * 0.08f, 6.0f, 24.0f) * k;
      int ex = x + (int)lroundf(sinf(th) * len);
      int ey = y - (int)lroundf(cosf(th) * len);
      gfx->drawLine(x, y, ex, ey, C_MAGENTA);
    }

    if (!isnan(a.track)) planeTri(gfx, x, y, a.track, k, markerColor);
    else                 gfx->fillCircle(x, y, scaleR(4, k), markerColor);

    if (s.radar.showLabels && a.callsign[0]) {
      int lw = (int)strlen(a.callsign) * 6 * txt;
      int lh = 8 * txt + (a.altFt > 0 ? 8 : 0);
      // Right of the marker by default; flip to its left when the label would
      // run off the panel, and clamp as a last resort so it never clips.
      int lx = x + lblDX;
      if (lx + lw > TFT_WIDTH - 2) lx = x - lblDX - lw;
      if (lx < 2) lx = 2;
      if (lx + lw > TFT_WIDTH - 2) lx = TFT_WIDTH - 2 - lw;
      LblBox box = {(int16_t)lx, (int16_t)(y - (txt == 1 ? 4 : 8)),
                    (int16_t)lw, (int16_t)lh};
      bool clash = false;
      for (uint8_t j = 0; j < nLbl; j++) if (boxHit(box, lbl[j])) { clash = true; break; }
      if (!clash) {                          // skip labels that would collide
        if (nLbl < MAX_AIRCRAFT) lbl[nLbl++] = box;
        gfx->setTextSize(txt);
        gfx->setTextColor(textColor);
        gfx->setCursor(box.x, box.y);
        gfx->print(a.callsign);
        if (a.altFt > 0) {
          char fl[11];
          snprintf(fl, sizeof(fl), "FL%03d", (int)(a.altFt / 100));
          gfx->setTextSize(1);
          gfx->setCursor(box.x, y + (txt == 1 ? 6 : 10));
          gfx->print(fl);
        }
      }
    }
  }

  // Home marker on top.
  gfx->fillCircle(CX, CY, scaleR(4, k), C_GREEN);

  // Overlays: range (top-left), aircraft count (top-right), error dot.
  char hdr[16];
  if (s.radar.unitsMi) snprintf(hdr, sizeof(hdr), "%d mi", (int)lroundf(s.radar.rangeKm * 0.621371f));
  else                 snprintf(hdr, sizeof(hdr), "%d km", s.radar.rangeKm);
  gfx->setTextSize(txt);
  gfx->setTextColor(textColor);
  gfx->setCursor(3, 3);
  gfx->print(hdr);

  char cnt[10];
  snprintf(cnt, sizeof(cnt), "%d ac", n);
  gfx->setTextSize(txt);
  gfx->setTextColor(textColor);
  gfx->setCursor(TFT_WIDTH - gfxTextW(cnt, txt) - 3, 3);
  gfx->print(cnt);

  if (radarError()) gfx->fillCircle(6, TFT_HEIGHT - 7, 4, C_RED);
}

// ---- DisplayMode ----------------------------------------------------------
void RadarMode::begin(const Settings& s) {
  radarInit(s);
  renderedOk_ = 0xFFFFFFFF;
  renderedError_ = false;
  needRender_ = true;
}

void RadarMode::invalidate(const Settings& s) {
  radarInit(s);
  radarForceRefresh();
  renderedOk_ = 0xFFFFFFFF;
  needRender_ = true;
}

void RadarMode::render(const Settings& s) {
  if (radarLat(s) == 0.0f && radarLon(s) == 0.0f) {
    gfxMessage("Plane radar", "Set home location", C_YELLOW);
    return;
  }
  drawRadar(s);
}

void RadarMode::service(const Settings& s) {
  radarService(s);

  uint32_t ok = radarLastOkMs();
  bool err = radarError();
  if (ok != renderedOk_ || err != renderedError_) {
    renderedOk_ = ok;
    renderedError_ = err;
    needRender_ = true;
  }

  if (needRender_) {
    render(s);
    needRender_ = false;
  }
}
