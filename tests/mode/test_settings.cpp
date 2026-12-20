// The "mode" key of a save or an import. A save that does not name a mode the
// build knows must leave the stored mode alone. Before, an empty or unknown
// text turned the mode into the stock ticker. Built with the stand-in core
// headers of the fuzz target (see tests/mode/run.sh).
#include <ESP8266WiFi.h>
#include <LittleFS.h>
#include "Settings.h"
#include <ArduinoJson.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

FSClass LittleFS;
EspClass ESP;

static int g_failed = 0, g_checks = 0;
#define CHECK(cond, ...)                                                   \
  do {                                                                     \
    g_checks++;                                                            \
    if (!(cond)) {                                                         \
      g_failed++;                                                          \
      printf("FAIL %s:%d: %s  ", __FILE__, __LINE__, #cond);               \
      printf(__VA_ARGS__);                                                 \
      printf("\n");                                                        \
    }                                                                      \
  } while (0)

static void apply(Settings& s, const char* json) {
  JsonDocument doc;
  if (deserializeJson(doc, json)) { printf("bad test json: %s\n", json); g_failed++; return; }
  settingsApplyJson(s, doc.as<JsonObjectConst>());
}

// Start from a device that stored `mode`, then apply a save.
static uint8_t after(uint8_t stored, const char* json) {
  Settings s;
  s.setDefaults();
  s.mode = stored;
  apply(s, json);
  return s.mode;
}

static void testNamesSetTheMode() {
  CHECK(after(MODE_STOCKS, "{\"mode\":\"theme\"}") == MODE_THEME, "theme");
  CHECK(after(MODE_STOCKS, "{\"mode\":\"radar\"}") == MODE_RADAR, "radar");
  CHECK(after(MODE_STOCKS, "{\"mode\":\"rain\"}") == MODE_RAIN, "rain");
  CHECK(after(MODE_STOCKS, "{\"mode\":\"usage\"}") == MODE_USAGE, "usage");
  CHECK(after(MODE_STOCKS, "{\"mode\":\"ha\"}") == MODE_HA, "ha");
  CHECK(after(MODE_STOCKS, "{\"mode\":\"carousel\"}") == MODE_CAROUSEL, "carousel");
  CHECK(after(MODE_RADAR, "{\"mode\":\"stocks\"}") == MODE_STOCKS, "stocks");
  CHECK(after(MODE_RADAR, "{\"mode\":\"Theme\"}") == MODE_THEME, "case is ignored");
  CHECK(after(MODE_STOCKS, "{\"mode\":\"R A I N\"}") == MODE_STOCKS, "rain with spaces ignored");
}

static void testEmptyMode() {
  // The page sends "" when its mode list lacks the stored mode (a build
  // without that feature). The stored mode stays.
  CHECK(after(MODE_RADAR, "{\"mode\":\"\"}") == MODE_RADAR, "radar kept");
  CHECK(after(MODE_THEME, "{\"mode\":\"\"}") == MODE_THEME, "theme kept");
  CHECK(after(MODE_HA, "{\"mode\":\"\"}") == MODE_HA, "ha kept");
  CHECK(after(MODE_CAROUSEL, "{\"mode\":\"\"}") == MODE_CAROUSEL, "carousel kept");
}

static void testUnknownMode() {
  CHECK(after(MODE_USAGE, "{\"mode\":\"nonsense\"}") == MODE_USAGE, "unknown text kept");
  CHECK(after(MODE_USAGE, "{\"mode\":\"theme2\"}") == MODE_USAGE, "near miss kept");
}

static void testNoModeOrOtherType() {
  CHECK(after(MODE_HA, "{\"brightness\":40}") == MODE_HA, "no mode key");
  CHECK(after(MODE_HA, "{\"mode\":7}") == MODE_HA, "number");
  CHECK(after(MODE_HA, "{\"mode\":null}") == MODE_HA, "null");
}

static void testImport() {
  // An import goes through the same parser, onto the stored settings: an
  // export from a lean build with an empty mode does not move the mode.
  Settings s;
  s.setDefaults();
  apply(s, "{\"mode\":\"radar\",\"hostname\":\"smalltv-test\"}");
  CHECK(s.mode == MODE_RADAR, "stored radar");
  apply(s, "{\"mode\":\"\",\"hostname\":\"smalltv-test-2\"}");
  CHECK(s.mode == MODE_RADAR, "import with empty mode keeps radar");
  CHECK(s.hostname == "smalltv-test-2", "the rest of the import applies");
}

static void testRainSlice() {
  // Defaults, then a partial save: range only, the coordinates stay stored.
  Settings s;
  s.setDefaults();
  CHECK(s.rain.useDevice, "rain follows the device location by default");
  CHECK(s.rain.rangeKm == DEFAULT_RAIN_RANGE_KM, "default range");
  CHECK(s.rain.pollSec == DEFAULT_RAIN_POLL_SEC, "default poll");
  CHECK(s.rain.animSec == DEFAULT_RAIN_ANIM_SEC, "default animation");
  CHECK(!s.carouselRain, "rain is opt-in: off in the carousel by default");
  apply(s, "{\"carouselTicker\":true}");
  CHECK(!s.carouselRain, "a save without the key keeps rain out of the carousel");

  apply(s, "{\"rain\":{\"lat\":52.3676,\"lon\":4.9041,\"rangeKm\":20}}");
  CHECK(!s.rain.useDevice, "own coordinates unticks the device location");
  CHECK(s.rain.rangeKm == 20, "range applied");
  CHECK(s.rain.pollSec == DEFAULT_RAIN_POLL_SEC, "poll untouched by a partial save");

  apply(s, "{\"rain\":{\"rangeKm\":500}}");
  CHECK(s.rain.rangeKm == 100, "range clamped to 100");

  apply(s, "{\"rain\":{\"pollSec\":1}}");
  CHECK(s.rain.pollSec == 600, "poll clamped to 600 (a full fetch takes ~5-6 min)");

  // Animation: 1 to 30 s a frame. A frame is drawn from the decoded set, so
  // 1 s costs only the draw (~130 ms on the Pro), not a tile decode.
  apply(s, "{\"rain\":{\"animSec\":1}}");
  CHECK(s.rain.animSec == 1, "animation of 1 s a frame kept");
  apply(s, "{\"rain\":{\"animSec\":0}}");
  CHECK(s.rain.animSec == 1, "animation clamped to 1 s");
  apply(s, "{\"rain\":{\"animSec\":99}}");
  CHECK(s.rain.animSec == 30, "animation clamped to 30 s");

  // lat/lon survive a save that does not carry them.
  CHECK(fabsf(s.rain.lat - 52.3676f) < 0.0001f, "lat kept");
  CHECK(fabsf(s.rain.lon - 4.9041f) < 0.0001f, "lon kept");

  // The wind arrow: opt in, three levels, clamped, kept by a partial save,
  // and in the export (toJson) so an import brings it back.
  CHECK(s.rain.wind == 0, "wind arrow off by default");
  apply(s, "{\"rain\":{\"wind\":1}}");
  CHECK(s.rain.wind == 1, "wind at cloud level");
  apply(s, "{\"rain\":{\"rangeKm\":30}}");
  CHECK(s.rain.wind == 1, "wind kept by a save without it");
  apply(s, "{\"rain\":{\"wind\":9}}");
  CHECK(s.rain.wind == 2, "wind clamped to the ground level");
  apply(s, "{\"rain\":{\"wind\":-3}}");
  CHECK(s.rain.wind == 0, "wind clamped to off");
  apply(s, "{\"rain\":{\"wind\":true}}");
  CHECK(s.rain.wind == 0, "a non-number leaves it alone");
  s.rain.wind = 2;
  JsonDocument out;
  s.rain.toJson(out.to<JsonObject>());
  Settings t;
  t.setDefaults();
  t.rain.fromJson(out.as<JsonObjectConst>());
  CHECK(t.rain.wind == 2, "wind round-trips through export and import");

  // The wind speed unit: follows the distances by default, clamped, round-trips.
  CHECK(s.rain.windUnit == 0, "wind unit follows the distances by default");
  apply(s, "{\"rain\":{\"windUnit\":2}}");
  CHECK(s.rain.windUnit == 2, "wind unit mph");
  apply(s, "{\"rain\":{\"wind\":1}}");
  CHECK(s.rain.windUnit == 2, "wind unit kept by a save without it");
  apply(s, "{\"rain\":{\"windUnit\":7}}");
  CHECK(s.rain.windUnit == 4, "wind unit clamped to m/s");
  s.rain.windUnit = 3;
  JsonDocument out2;
  s.rain.toJson(out2.to<JsonObject>());
  Settings u;
  u.setDefaults();
  u.rain.fromJson(out2.as<JsonObjectConst>());
  CHECK(u.rain.windUnit == 3, "wind unit round-trips through export and import");
}

int main() {
  testNamesSetTheMode();
  testEmptyMode();
  testUnknownMode();
  testNoModeOrOtherType();
  testImport();
  testRainSlice();
  printf("%d checks, %d failed\n", g_checks, g_failed);
  return g_failed ? 1 : 0;
}
