// The real ThemeMode (src/features/theme/ThemeMode.cpp) on the host, for the
// states a refusal and a reload go through (issue #132, review of #147).
//
// ThemeMode, the engine and the package parser are the firmware's own code.
// What is made up is what they stand on: the clock (g_millis), the heap
// (ESP.freeHeap and ESP.maxBlock), the file system (packages in memory), the
// screen (a list of the messages drawn and a count of the rows drawn) and the
// app's two hooks. The hooks below do what src/main.cpp's do (the settings are
// put right, saved and the modes invalidated); test_margin.cpp checks that the
// text of main.cpp still has those steps.
//
// Build (run.sh has the same line):
// c++ -std=c++11 -Wall -Wextra -Werror -Wno-unused-parameter -g -DSMALLTV_ESP8266 -DARDUINOJSON_USE_DOUBLE=0
//   -DARDUINOJSON_ENABLE_ARDUINO_STRING=1 -include tests/fuzz/shim/progmem.h -Itests/theme/modeshim
//   -Itests/fuzz/shim -Isrc -Isrc/features/theme -I<ArduinoJson> tests/theme/test_mode_flow.cpp
//   src/features/theme/ThemeMode.cpp src/features/theme/ThemePackage.cpp src/features/theme/ThemeEngine.cpp
#include "ThemeMode.h"
#include "Clock.h"
#include "Gfx.h"
#include "Platform.h"
#include "ThemeCatalog.h"
#include "ThemeDataClient.h"
#include "ThemeFootprint.h"
#include "WifiReserve.h"
#include <Arduino_GFX_Library.h>
#include <cstdio>
#include <new>
#include <string>
#include <vector>

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

// ---- what the firmware code stands on --------------------------------------

uint32_t g_millis = 1000;
WiFiClass WiFi;
MDNSClass MDNS;
UpdateClass Update;
EspClass ESP;
FSClass LittleFS;

static Arduino_GFX g_gfx;
uint16_t gfxTint(uint16_t rgb565) { return rgb565; }
Arduino_GFX* gfxDev() { return &g_gfx; }
struct Message {
  std::string title, text;
};
static std::vector<Message> screen;   // every gfxMessage() call, oldest first
void gfxMessage(const char* title, const char* msg, uint16_t) { screen.push_back({title, msg}); }
// clockNow() runs once per frame while a theme is loaded, after the load and
// before the margin is read: the test can let the heap fall there, as a
// fetched value or a request would, so that the check after the load (and not
// the one before the build) is what refuses.
static bool heapFallsInTheFrame = false;
bool clockNow(struct tm&) {
  if (heapFallsInTheFrame) {
    ESP.freeHeap = 3000;
    ESP.maxBlock = 2000;
  }
  return false;
}
bool startThemeDataFetch(const std::shared_ptr<smalltv::DataFetch>&) { return false; }

static Settings cfg;       // the live settings (g_settings in main.cpp)
static int saves = 0;      // how many times they were written to flash

// main.cpp: appInvalidate(), appThemeRefused() and appThemeAccepted().
static void appInvalidate() { g_themeMode.invalidate(cfg); }
void appThemeRefused(smalltv::PassedTheme& history, bool hasPrev, uint8_t prevMode, const String& prevId, const String& refusedId) {
  smalltv::Selection sel{cfg.themeId.c_str(), cfg.mode, cfg.carouselTheme};
  if (!history.refused(sel, hasPrev, prevMode, prevId.c_str(), refusedId.c_str(), MODE_THEME)) return;
  cfg.themeId = sel.themeId.c_str();
  cfg.mode = sel.mode;
  cfg.carouselTheme = sel.carouselTheme;
  ++saves;
  appInvalidate();
}
static bool saveWorks = true;
void appThemeAccepted() {
  ++saves;
  if (!saveWorks) g_themeMode.saveFailed();
}

// ---- packages and the device ---------------------------------------------

static void put16(std::string& s, unsigned v) { s += char(v & 255); s += char(v >> 8 & 255); }
static void put32(std::string& s, unsigned v) { put16(s, v & 0xffff); put16(s, v >> 16); }

// A package of `layers` text layers of `chars` characters (the shape of tools/make_oom_theme.py).
static std::string makePackage(const std::string& id, int layers, int chars) {
  std::string m = "{\"spec\":1,\"theme\":{\"id\":\"" + id + "\",\"name\":\"Test\",\"author\":\"test\",\"version\":\"1\"},"
                  "\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"},\"layers\":[";
  for (int i = 0; i < layers; ++i) {
    char layer[400];
    std::snprintf(layer, sizeof layer,
                  "%s{\"id\":\"t%02d\",\"type\":\"text\",\"x\":8,\"y\":%d,\"anchor\":\"top-left\",\"value\":\"%s\",\"size\":16,\"color\":\"#101010\"}",
                  i ? "," : "", i, (i * 7) % 220, std::string(size_t(chars), 'x').c_str());
    m += layer;
  }
  m += "]}";
  std::string out = "STH1";
  put16(out, 1);
  put16(out, 0);
  const std::string path = "theme.json";
  put16(out, unsigned(path.size()));
  put32(out, unsigned(m.size()));
  return out + path + m;
}
static void install(const char* id, int layers, int chars) { LittleFS.files[std::string("/themes/") + id + ".stheme"] = makePackage(id, layers, chars); }

// What the engine adds for the stored package (the number the check before the build uses).
static uint32_t bytesFor(const char* id) {
  ThemeFile file;
  smalltv::Theme theme;
  std::string error;
  file.open(String("/themes/") + id + ".stheme");
  smalltv::Package package(file);
  if (!package.load(theme, error)) return 0;
  return uint32_t(smalltv::engineBytes(theme));
}

static const char* Heavy = "heavy";
static const char* Light = "light";
static const char* Other = "other";
static const char* Refused = "not enough memory to run this theme";
static const char* Waiting = "Waiting for free memory";

static void roomFor(const char* id) { ESP.freeHeap = bytesFor(id) + WifiReserveFreeHeap + 2000; ESP.maxBlock = 20000; }
// Free heap that lets a load start (ParseFreeHeap) but leaves the theme one byte under the reserve.
static void noRoomFor(const char* id) { ESP.freeHeap = bytesFor(id) + WifiReserveFreeHeap - 1; ESP.maxBlock = 20000; }
static void plenty() { ESP.freeHeap = 60000; ESP.maxBlock = 30000; }

// A new device: no theme, ample heap, nothing saved.
static void reset(uint8_t mode, const char* themeId) {
  g_themeMode.~ThemeMode();   // a device that has just booted
  new (&g_themeMode) ThemeMode();
  screen.clear();
  g_gfx.rows = 0;
  saves = 0;
  g_millis += 1000000;   // far from the last test's retry times
  cfg = Settings();
  cfg.mode = mode;
  cfg.themeId = themeId;
  plenty();
  g_themeMode.begin(cfg);   // main.cpp's setup(): the settings held at boot
}
static void frames(unsigned ms) {
  for (unsigned t = 0; t < ms; t += 100) {
    g_millis += 100;
    g_themeMode.applyRefusal(cfg);   // main.cpp's loop(): the settings fix of a refusal, at the loop top
    g_themeMode.applyAccepted(cfg);  // and the save of a picked theme that passed
    g_themeMode.service(cfg);
  }
}
// service() alone, with no loop top: what the frames do between two loop tops.
static void serviceOnly(unsigned ms) {
  for (unsigned t = 0; t < ms; t += 100) {
    g_millis += 100;
    g_themeMode.service(cfg);
  }
}
static const std::string lastText() { return screen.empty() ? std::string("<nothing drawn>") : screen.back().text; }

// What ThemeWeb.cpp does for a request: select, install, delete.
static void selectTheme(const char* id) {
  g_themeMode.release();
  g_themeMode.rememberPrevious(cfg.mode, cfg.themeId);
  cfg.themeId = id;
  cfg.mode = MODE_THEME;
  g_themeMode.saveAfterLoad(id);
  g_themeMode.clearRefusal(id);
  appInvalidate();
}
static void installPackage(const char* id) {
  g_themeMode.release(UINT32_MAX);
  g_themeMode.forgetRefusal(id);
}
static void deletePackage(const char* id) { g_themeMode.forgetRefusal(id); }
// POST /api/themes/select as ThemeWeb.cpp makes it: the check first (selectVerdict(), which runs
// Package::validate()), the pick only if it passes. Returns the verdict; 200 is Ok.
static smalltv::SelectVerdict selectWithCheck(const char* id) {
  g_themeMode.release();
  std::string error;
  ThemeFile file;
  file.open(String("/themes/") + id + ".stheme");
  const smalltv::SelectVerdict verdict = smalltv::selectVerdict(file, id, error);
  if (verdict == smalltv::SelectVerdict::Ok) selectTheme(id);
  return verdict;
}

// ---- the tests -------------------------------------------------------------

static void testALightThemeRuns() {
  reset(MODE_THEME, Light);
  frames(500);
  CHECK(g_gfx.rows > 0);
  CHECK(g_themeMode.error().length() == 0);
  CHECK(cfg.themeId == Light && saves == 0);
}

// ThemeMode::runs() is what the delete asks (UP26): true for the loaded theme
// only, false for another id, false after the package is freed, and false
// before anything is loaded.
static void testRunsIsTrueOnlyForTheLoadedTheme() {
  reset(MODE_THEME, Light);
  CHECK(!g_themeMode.runs(Light));   // nothing loaded yet
  frames(500);
  CHECK(g_themeMode.error().length() == 0);
  CHECK(g_themeMode.runs(Light));
  CHECK(!g_themeMode.runs(Heavy));
  CHECK(!g_themeMode.runs(""));
  g_themeMode.release(UINT32_MAX);
  CHECK(!g_themeMode.runs(Light));   // freed
}

static void testAFirstLoadRefusalClearsTheSetting() {
  reset(MODE_THEME, Heavy);
  noRoomFor(Heavy);
  frames(500);
  CHECK(cfg.themeId == "");
  CHECK(saves == 1);
  CHECK(g_themeMode.refusal() == Refused);
  CHECK(g_gfx.rows == 0);
}

// Review point 3: MODE_THEME, no previous selection, a heavy theme stored at boot.
// The refusal clears the setting inside service(), and the screen must then
// say why, not stay on the title with no text.
static void testRefusalBeforeBuildDrawsTheReason() {
  reset(MODE_THEME, Heavy);
  noRoomFor(Heavy);
  frames(500);
  CHECK(lastText() == Refused);
  for (size_t i = 0; i < screen.size(); ++i) CHECK(screen[i].text != "");   // never the title alone
}

// Review point 1: a theme that passed and is released for a request is loaded
// again at the next frame; if the heap of that moment is short it is a wait,
// not a refusal, and the theme comes back when there is room.
static void testARefusedReloadWaitsAndIsTriedAgain() {
  reset(MODE_THEME, Heavy);
  frames(9000);                                   // passes (8 s)
  CHECK(g_gfx.rows > 0 && g_themeMode.error().length() == 0);
  g_themeMode.release(UINT32_MAX);                // a request drops it
  noRoomFor(Heavy);
  frames(2000);
  CHECK(cfg.themeId == Heavy);                    // no refusal, no change of the settings
  CHECK(saves == 0);
  CHECK(g_themeMode.refusal() == "");
  CHECK(lastText() == Waiting);
  const unsigned rows = g_gfx.rows;
  roomFor(Heavy);                                 // the heap is back
  frames(300);
  CHECK(g_gfx.rows == rows);                      // but it waits for the delay, it does not retry at once
  frames(10000);
  CHECK(g_gfx.rows > rows);                       // and then the theme runs again
  CHECK(g_themeMode.error().length() == 0);
  CHECK(cfg.themeId == Heavy && saves == 0);
}

// Review point 2: installing or deleting another theme must not make the
// running theme's reload a first load.
static void testInstallingAnotherThemeKeepsThePass() {
  install(Other, 1, 5);
  reset(MODE_THEME, Heavy);
  cfg.carouselTheme = true;
  frames(9000);
  installPackage(Other);                          // releases the running theme, as an upload does
  noRoomFor(Heavy);                               // the heap right after an upload is the lowest
  frames(2000);
  CHECK(cfg.themeId == Heavy && cfg.carouselTheme);
  CHECK(saves == 0);
  CHECK(g_themeMode.refusal() == "");
}
static void testDeletingAnotherThemeKeepsThePass() {
  reset(MODE_THEME, Heavy);
  cfg.carouselTheme = true;
  frames(9000);
  g_themeMode.release(UINT32_MAX);
  deletePackage(Other);
  noRoomFor(Heavy);
  frames(2000);
  CHECK(cfg.themeId == Heavy && cfg.carouselTheme);
  CHECK(saves == 0);
}
// The refusal of one theme stays when another theme is installed or deleted.
static void testAnotherInstallKeepsAnEarlierRefusal() {
  reset(MODE_THEME, Heavy);
  noRoomFor(Heavy);
  frames(500);
  CHECK(g_themeMode.refusal() == Refused);
  installPackage(Other);
  CHECK(g_themeMode.refusal() == Refused);
}
// Installing the refused theme again is a new try.
static void testReinstallingTheRefusedThemeClearsTheRefusal() {
  reset(MODE_THEME, Heavy);
  noRoomFor(Heavy);
  frames(500);
  CHECK(g_themeMode.refusal() == Refused);
  installPackage(Heavy);
  CHECK(g_themeMode.refusal() == "");
}
// A theme installed again under the ID that passed is a first load.
static void testReinstallingTheRunningThemeIsAFirstLoad() {
  reset(MODE_THEME, Heavy);
  frames(9000);
  installPackage(Heavy);
  noRoomFor(Heavy);
  frames(500);
  CHECK(cfg.themeId == "");
  CHECK(saves == 1);
}

// Review point 4: a carousel dwell of 5 s is shorter than the 8 s watch. The
// page change frees the theme (the heap is short), so the watch must go on
// where it stopped, or the theme never passes.
static void carouselCycle() {
  plenty();
  frames(5000);                                   // the theme's page is on screen
  ESP.freeHeap = 6000;                            // the next page needs the heap
  ESP.maxBlock = 2000;
  g_themeMode.freeForRequest();                   // main.cpp's carouselNext() on the outgoing page
}
static void testAShortCarouselDwellStillPasses() {
  reset(MODE_CAROUSEL, Heavy);
  cfg.carouselTheme = true;
  carouselCycle();
  carouselCycle();
  carouselCycle();                                // 15 s on screen, in three visits
  noRoomFor(Heavy);                               // a request leaves the reload short
  frames(2000);
  CHECK(cfg.themeId == Heavy && cfg.carouselTheme);   // it passed: the reload does not clear the setting
  CHECK(saves == 0);
}
static void testOneShortVisitIsNotAPass() {
  reset(MODE_CAROUSEL, Heavy);
  cfg.carouselTheme = true;
  carouselCycle();                                // 5 s: not enough
  noRoomFor(Heavy);
  frames(2000);
  CHECK(cfg.themeId == "" && !cfg.carouselTheme); // a first load, refused
  CHECK(saves == 1);
}

// Review, smaller points: a settings change by another path ends what the
// select request remembered.
static void testAnotherPathForgetsThePreviousMode() {
  reset(MODE_STOCKS, "");
  selectTheme(Heavy);
  frames(2000);                                   // loaded, still in its watch
  cfg.mode = MODE_USAGE;                          // the user saves another mode
  appInvalidate();
  cfg.mode = MODE_THEME;                          // and later comes back to the theme
  appInvalidate();
  noRoomFor(Heavy);
  frames(1000);
  CHECK(cfg.mode == MODE_THEME);                  // not put back to the stocks page over the newer choice
  CHECK(cfg.themeId == "");
}
static void testAnotherPathDropsThePendingPick() {
  reset(MODE_STOCKS, "");
  selectTheme(Light);
  frames(2000);
  cfg.mode = MODE_USAGE;
  appInvalidate();
  cfg.mode = MODE_THEME;
  appInvalidate();
  frames(9000);                                   // it passes
  CHECK(saves == 0);                              // the pick is not saved: another save already wrote the live settings
}
static void testASelectStillSavesAfterThePass() {
  reset(MODE_STOCKS, "");
  selectTheme(Light);
  frames(1000);
  CHECK(saves == 0);                              // not yet
  frames(9000);
  CHECK(saves == 1);                              // once
  frames(2000);
  CHECK(saves == 1);
}
// A new pick clears the refusal of an earlier one, whatever theme that was.
static void testASelectClearsAnEarlierRefusal() {
  install(Other, 1, 5);
  reset(MODE_THEME, Heavy);
  noRoomFor(Heavy);
  frames(500);
  CHECK(g_themeMode.refusal() == Refused);
  plenty();
  selectTheme(Other);
  CHECK(g_themeMode.refusal() == "");
  frames(500);
  CHECK(g_themeMode.error().length() == 0);
}
// What changed for the user with Package::validate() in the select (the second pull request of #220's
// first step): the check needs less heap than the load, so the select can answer 200 for a package
// that the loop then cannot run for lack of memory, where it used to answer 503 because its own load
// ran short. That ends in the refusal that exists (ThemeMargin.h), the same one a theme gets at boot:
//   - the check passes, the pick is made, and the running theme is dropped for the load;
//   - the load parses, and the estimate of what the engine adds is over what the heap leaves above the
//     Wi-Fi reserve: the theme is dropped before it is built, with the reason "not enough memory to run
//     this theme";
//   - the settings go back to the previous selection and are saved (the pick was never saved), the
//     previous theme loads again, and GET /api/themes (error()) and GET /api/status (refusal()) carry
//     the reason until the next select, install or removal of that theme.
static void testASelectTheSmallerCheckAcceptsEndsInTheRefusal() {
  reset(MODE_THEME, Light);
  frames(9000);                                   // the light theme runs, and has passed
  CHECK(g_gfx.rows > 0 && g_themeMode.error().length() == 0);
  noRoomFor(Heavy);                               // the heap the select and the load find: enough to read a package, not to run Heavy
  CHECK(selectWithCheck(Heavy) == smalltv::SelectVerdict::Ok);   // the answer is 200
  CHECK(cfg.themeId == Heavy && cfg.mode == MODE_THEME && saves == 0);   // picked, not saved
  CHECK(g_themeMode.refusal() == "");
  const unsigned rows = g_gfx.rows;
  frames(500);                                    // the loop: unload, parse, estimate, refuse
  CHECK(g_themeMode.refusal() == Refused);        // the reason, for /api/status
  CHECK(g_themeMode.error() == Refused);          // and for /api/themes
  CHECK(cfg.themeId == Light && cfg.mode == MODE_THEME);   // the way back: the previous selection
  CHECK(saves == 1);                              // saved once (the pick was not)
  CHECK(g_gfx.rows > rows);                       // the previous theme runs again
  frames(2000);
  CHECK(g_themeMode.refusal() == Refused && saves == 1);
  // A new pick of the same theme may try again: the refusal goes, and with room the theme runs.
  plenty();
  CHECK(selectWithCheck(Heavy) == smalltv::SelectVerdict::Ok);
  CHECK(g_themeMode.refusal() == "");
  frames(9000);
  CHECK(cfg.themeId == Heavy && g_themeMode.error().length() == 0);
  CHECK(saves == 2);                              // the pick that passed is saved
}
// The other way it can end: the check passes with a heap that is under what a load starts with
// (ThemeMode::ParseFreeHeap). The loop does not parse then; it says it waits, and loads at once when
// the heap is back. Nothing is refused, nothing changes in the settings, nothing crashes.
static void testASelectTheSmallerCheckAcceptsWaitsForTheHeap() {
  reset(MODE_THEME, Light);
  frames(9000);
  ESP.freeHeap = ThemeMode::ParseFreeHeap - 1;   // short of a parse
  ESP.maxBlock = 20000;
  CHECK(selectWithCheck(Heavy) == smalltv::SelectVerdict::Ok);
  frames(1000);
  CHECK(lastText() == Waiting);
  CHECK(g_themeMode.refusal() == "" && cfg.themeId == Heavy && saves == 0);
  const unsigned rows = g_gfx.rows;
  plenty();
  frames(9000);                                   // heap back: loads, passes, is saved
  CHECK(g_gfx.rows > rows && g_themeMode.error().length() == 0);
  CHECK(cfg.themeId == Heavy && saves == 1);
}
// A failed save of the picked theme is said, not silent.
static void testAFailedSaveOfThePickIsSaid() {
  reset(MODE_STOCKS, "");
  saveWorks = false;
  selectTheme(Light);
  frames(10000);
  saveWorks = true;
  CHECK(g_themeMode.refusal() != "");
  CHECK(g_themeMode.error() == g_themeMode.refusal());
  CHECK(cfg.themeId == Light);                    // the theme keeps running
  CHECK(g_gfx.rows > 0);
}
// The wait ends at a settings change (the retry delay is for a heap that has
// not moved).
static void testASettingsChangeEndsTheWait() {
  reset(MODE_THEME, Heavy);
  frames(9000);
  g_themeMode.release(UINT32_MAX);
  noRoomFor(Heavy);
  frames(500);                                    // a wait begins
  CHECK(lastText() == Waiting);
  const unsigned rows = g_gfx.rows;
  roomFor(Heavy);
  appInvalidate();                                // a config save
  frames(200);
  CHECK(g_gfx.rows > rows);                       // loaded at once, no delay
}
// Follow-up of #147 (note 2 of the review): "Waiting for free memory" is drawn
// when its text comes up, not again at every retry while nothing else was drawn.
static unsigned waitingDraws() {
  unsigned n = 0;
  for (const Message& m : screen) if (m.text == Waiting) ++n;
  return n;
}
static void testTheWaitMessageIsDrawnOnceWhileTheTextStays() {
  reset(MODE_THEME, Heavy);
  frames(9000);                                   // passes (8 s)
  CHECK(g_gfx.rows > 0 && g_themeMode.error().length() == 0);
  g_themeMode.release(UINT32_MAX);                // a request drops it
  noRoomFor(Heavy);                               // every retry (5 s apart) is refused before the build
  frames(2000);
  CHECK(lastText() == Waiting);
  CHECK(waitingDraws() == 1);
  frames(30000);                                  // 6 more retries, the same text
  CHECK(waitingDraws() == 1);
  CHECK(lastText() == Waiting);
  CHECK(cfg.themeId == Heavy && saves == 0);
}
// A settings change or a mode switch (invalidate) may have changed the screen:
// the message is drawn again after it.
static void testTheWaitMessageIsDrawnAgainAfterAnInvalidate() {
  reset(MODE_THEME, Heavy);
  frames(9000);
  g_themeMode.release(UINT32_MAX);
  noRoomFor(Heavy);
  frames(2000);
  CHECK(waitingDraws() == 1);
  appInvalidate();
  frames(2000);
  CHECK(waitingDraws() == 2);
}
// What the theme drew over the message is covered by the message again.
static void testTheWaitMessageIsDrawnAgainAfterTheThemeDrewOverIt() {
  reset(MODE_THEME, Heavy);
  frames(9000);
  g_themeMode.release(UINT32_MAX);
  noRoomFor(Heavy);
  frames(2000);
  CHECK(waitingDraws() == 1);
  roomFor(Heavy);                                 // the retry loads and draws the theme
  const unsigned rows = g_gfx.rows;
  frames(9000);
  CHECK(g_gfx.rows > rows);
  g_themeMode.release(UINT32_MAX);                // dropped again, and short again
  noRoomFor(Heavy);
  frames(2000);
  CHECK(waitingDraws() == 2);
  CHECK(lastText() == Waiting);
}
// A text that is new is drawn even when another one was on the screen.
static void testANewErrorIsDrawnAfterAWait() {
  reset(MODE_THEME, "ghost");                     // no such package
  ESP.freeHeap = 3000;                            // a load cannot start yet
  ESP.maxBlock = 2000;
  frames(300);
  CHECK(lastText() == Waiting);
  plenty();
  frames(300);
  CHECK(lastText() == "Theme file not found");
}
// The time a theme was on screen belongs to that theme: another one picked
// after a release starts its own watch.
static void testAnotherThemeStartsItsOwnWatch() {
  reset(MODE_THEME, Heavy);
  frames(5000);                                   // 5 s of the first theme's watch
  ESP.freeHeap = 6000;
  ESP.maxBlock = 2000;
  g_themeMode.freeForRequest();                   // released
  plenty();
  saves = 0;
  selectTheme(Light);
  frames(5000);                                   // the picked theme has been on screen 5 s
  CHECK(saves == 0);                              // not the 8 s it needs (3 s would do with the other's carry)
  frames(4000);
  CHECK(saves == 1);
}
// A new pick of the running theme makes its next load a first load.
static void testAPickOfTheRunningThemeIsAFirstLoad() {
  reset(MODE_THEME, Heavy);
  frames(9000);
  selectTheme(Heavy);
  g_themeMode.release(UINT32_MAX);
  noRoomFor(Heavy);
  frames(500);
  CHECK(cfg.themeId == "");                       // refused as a first load
  CHECK(g_themeMode.refusal() == Refused);
}
// The check after the load, for a reload (a wait) and for a first load (a
// refusal that takes the theme out of the settings).
static void testTheNetRefusesAReloadAsAWait() {
  reset(MODE_THEME, Heavy);
  cfg.carouselTheme = true;
  frames(9000);
  g_themeMode.release(UINT32_MAX);
  roomFor(Heavy);
  heapFallsInTheFrame = true;
  frames(1000);                                   // loads, then the heap falls: 3 short readings
  heapFallsInTheFrame = false;
  CHECK(cfg.themeId == Heavy && cfg.carouselTheme);
  CHECK(saves == 0);
  CHECK(g_themeMode.refusal() == "");
  CHECK(lastText() == Waiting);
  roomFor(Heavy);
  const unsigned rows = g_gfx.rows;
  frames(10000);
  CHECK(g_gfx.rows > rows);                       // and it runs again
}
// A first load in this boot (a select) can be refused by the check after the
// load, and the previous mode comes back.
static void testTheNetRefusesAFirstLoad() {
  reset(MODE_STOCKS, "");
  selectTheme(Heavy);
  roomFor(Heavy);
  heapFallsInTheFrame = true;
  frames(1000);
  heapFallsInTheFrame = false;
  CHECK(cfg.themeId == "");
  CHECK(cfg.mode == MODE_STOCKS);
  CHECK(saves == 1);
  CHECK(g_themeMode.refusal() == Refused);
}
// Review of #147, round 3: a theme the settings held at boot (it passed and
// was saved in an earlier boot) is treated like a reload.
// - Refused by the check before the build: the settings are put right.
static void testASavedThemeRefusedBeforeTheBuildAtBootIsCleared() {
  reset(MODE_THEME, Heavy);
  noRoomFor(Heavy);
  frames(1000);
  CHECK(cfg.themeId == "");
  CHECK(saves == 1);
  CHECK(g_themeMode.refusal() == Refused);
  CHECK(lastText() == Refused);
  frames(10000);                                  // and it does not come back
  CHECK(g_gfx.rows == 0);
  CHECK(cfg.themeId == "");
}
// - Refused by the watch in the first seconds: a wait, and it comes back.
static void testASavedThemeRefusedByTheWatchAtBootWaitsAndComesBack() {
  reset(MODE_THEME, Heavy);
  cfg.carouselTheme = true;
  roomFor(Heavy);
  heapFallsInTheFrame = true;
  frames(1000);                                   // loads, then the heap falls: 3 short readings
  heapFallsInTheFrame = false;
  CHECK(cfg.themeId == Heavy && cfg.carouselTheme);
  CHECK(saves == 0);
  CHECK(g_themeMode.refusal() == "");
  CHECK(lastText() == Waiting);
  roomFor(Heavy);
  const unsigned rows = g_gfx.rows;
  frames(300);
  CHECK(g_gfx.rows == rows);                      // the delay first
  frames(10000);
  CHECK(g_gfx.rows > rows);                       // then the theme runs
  CHECK(g_themeMode.error().length() == 0);
  CHECK(cfg.themeId == Heavy && saves == 0);
}
// The case of the 1-of-8 run: the dip comes about 6 s after the boot.
static void testADipSixSecondsAfterBootIsAWait() {
  reset(MODE_THEME, Heavy);
  roomFor(Heavy);
  frames(6000);
  CHECK(g_gfx.rows > 0 && g_themeMode.error().length() == 0);
  heapFallsInTheFrame = true;
  frames(500);
  heapFallsInTheFrame = false;
  CHECK(cfg.themeId == Heavy);
  CHECK(saves == 0);
  CHECK(g_themeMode.refusal() == "");
  roomFor(Heavy);
  const unsigned rows = g_gfx.rows;
  frames(10000);
  CHECK(g_gfx.rows > rows);
  CHECK(cfg.themeId == Heavy && saves == 0);
}
// The retry of a theme the watch refused at boot is a reload: a short heap
// before the build is a wait again, not a refusal.
static void testTheRetryAfterABootWaitIsAReload() {
  reset(MODE_THEME, Heavy);
  roomFor(Heavy);
  heapFallsInTheFrame = true;
  frames(1000);
  heapFallsInTheFrame = false;
  noRoomFor(Heavy);                               // the delay is over, and the heap is still short
  frames(7000);
  CHECK(cfg.themeId == Heavy);
  CHECK(saves == 0);
  CHECK(g_themeMode.refusal() == "");
  roomFor(Heavy);
  const unsigned rows = g_gfx.rows;
  frames(10000);
  CHECK(g_gfx.rows > rows);
}
// Follow-up of #147 (note 1 of the review): the boot theme that only the watch
// refuses waits a limited number of times. The heap is given back before every
// frame and falls again in it (heapFallsInTheFrame), so every retry is refused.
// The waits seen so far in dipsFor(): the times the mode came to "waiting" from
// something else. Counted here, so the tests do not depend on how often the
// message is drawn.
static unsigned waitEdges = 0;
static unsigned waitsSeen() { return waitEdges; }
static void dipsFor(unsigned ms) {
  heapFallsInTheFrame = true;
  bool waiting = g_themeMode.error() == Waiting;
  for (unsigned t = 0; t < ms; t += 100) {
    roomFor(Heavy);
    frames(100);
    const bool now = g_themeMode.error() == Waiting;
    if (now && !waiting) ++waitEdges;
    waiting = now;
  }
  heapFallsInTheFrame = false;
}
static void testABootThemeTheWatchKeepsRefusingIsClearedAfterTheCap() {
  reset(MODE_THEME, Heavy);
  cfg.carouselTheme = true;
  dipsFor(20000);                                 // 3 or 4 retries so far
  CHECK(cfg.themeId == Heavy && cfg.carouselTheme);
  CHECK(saves == 0);
  CHECK(g_themeMode.refusal() == "");
  dipsFor(60000);                                 // far past 6 waits of 5 s
  CHECK(cfg.themeId == "");                       // taken out of the settings, as a theme that never fits
  CHECK(!cfg.carouselTheme);
  CHECK(cfg.mode == MODE_THEME);                  // at boot nothing is remembered: the mode stays
  CHECK(saves == 1);
  CHECK(g_themeMode.refusal() == Refused);
  CHECK(lastText() == Refused);
  roomFor(Heavy);
  const unsigned rows = g_gfx.rows;
  frames(20000);                                  // and it does not come back
  CHECK(g_gfx.rows == rows);
  CHECK(saves == 1);
  CHECK(cfg.themeId == "");
}
// The retry before the build counts too: a theme that the watch refused once
// and that the check before the build refuses afterwards is cleared at the cap.
static void testABootWaitThatTheCheckBeforeTheBuildKeepsRefusingIsClearedAfterTheCap() {
  reset(MODE_THEME, Heavy);
  roomFor(Heavy);
  heapFallsInTheFrame = true;
  frames(1000);                                   // the watch refuses: the first wait
  heapFallsInTheFrame = false;
  CHECK(cfg.themeId == Heavy && saves == 0);
  noRoomFor(Heavy);                               // from now on the check before the build refuses
  frames(20000);
  CHECK(cfg.themeId == Heavy && saves == 0);      // 3 or 4 waits are not enough
  frames(60000);
  CHECK(cfg.themeId == "");
  CHECK(saves == 1);
  CHECK(g_themeMode.refusal() == Refused);
}
// The reload rule is unchanged: a boot theme that has run through its watch
// waits for as long as the heap is short, however many times.
static void testABootThemeThatRanWaitsWithoutACap() {
  reset(MODE_THEME, Heavy);
  waitEdges = 0;
  roomFor(Heavy);
  frames(10000);                                  // loads and passes the watch
  CHECK(g_gfx.rows > 0 && g_themeMode.error().length() == 0);
  g_themeMode.release(UINT32_MAX);                // a request drops it: its load is a reload now
  dipsFor(120000);                                // 20 retries or so
  CHECK(waitsSeen() >= 7);                        // the test sees more waits than the cap lets a boot theme have
  CHECK(cfg.themeId == Heavy);
  CHECK(saves == 0);
  CHECK(g_themeMode.refusal() == "");
  roomFor(Heavy);
  frames(10000);
  CHECK(g_themeMode.error().length() == 0);       // and it runs again (a loaded theme draws nothing more)
  CHECK(cfg.themeId == Heavy && saves == 0);
}
// A theme picked in this boot has no cap either (it is no boot theme).
static void testAPickedThemeThatRanWaitsWithoutACap() {
  reset(MODE_STOCKS, "");
  waitEdges = 0;
  selectTheme(Heavy);
  roomFor(Heavy);
  frames(10000);
  CHECK(g_gfx.rows > 0 && g_themeMode.error().length() == 0);
  g_themeMode.release(UINT32_MAX);
  dipsFor(120000);
  CHECK(waitsSeen() >= 7);
  CHECK(cfg.themeId == Heavy);
  CHECK(saves == 1);                              // the save of the pick, not a refusal
  CHECK(g_themeMode.refusal() == "");
}
// Choosing the boot theme again (a select) is a first load of this boot.
static void testAPickOfTheBootThemeIsAFirstLoad() {
  reset(MODE_THEME, Heavy);
  selectTheme(Heavy);
  roomFor(Heavy);
  heapFallsInTheFrame = true;
  frames(1000);
  heapFallsInTheFrame = false;
  CHECK(cfg.themeId == "");
  CHECK(saves == 1);
  CHECK(g_themeMode.refusal() == Refused);
}
// A theme picked in this boot is not the boot theme, also when the settings
// held another one.
static void testAnotherThemeThanTheBootThemeIsAFirstLoad() {
  reset(MODE_THEME, Light);
  selectTheme(Heavy);
  roomFor(Heavy);
  heapFallsInTheFrame = true;
  frames(1000);
  heapFallsInTheFrame = false;
  CHECK(cfg.themeId == Light);                    // the previous theme came back
  CHECK(saves == 1);
  CHECK(g_themeMode.refusal() == Refused);
}
// unload() ends a pending accept: a config save that clears the theme (the
// settings then name "", and so does the unloaded mode) must not turn the
// pending save into one for the empty selection.
static void testUnloadEndsAPendingAccept() {
  reset(MODE_STOCKS, "");
  selectTheme(Light);
  serviceOnly(12000);                             // accepted: the save is due at the next loop top
  cfg.themeId = "";
  cfg.mode = MODE_STOCKS;
  appInvalidate();                                // unloads
  g_themeMode.applyAccepted(cfg);
  CHECK(saves == 0);
}
// Review of #147, point 5: the settings save is deep (about 2.2 KB of stack
// through LittleFS), so a refusal does not run it inside service(): service()
// only drops the theme, and the fix is applied from the loop top.
static void testAServiceCallDoesNotSaveTheSettings() {
  reset(MODE_THEME, Heavy);
  noRoomFor(Heavy);
  g_millis += 100;
  g_themeMode.service(cfg);                       // one frame: the refusal
  CHECK(saves == 0);
  CHECK(cfg.themeId == Heavy);                    // nothing changed yet
  CHECK(screen.empty());                          // and nothing drawn in this frame
}
// A select that comes between a refusal and its fix: the fix has nothing to
// do, and what the select remembered (the previous selection) stays for the
// new pick, whose own refusal then puts it back.
static void testASelectBetweenARefusalAndItsFixKeepsThePrevious() {
  install("heavy2", 32, 128);
  reset(MODE_THEME, Heavy);
  noRoomFor(Heavy);
  g_millis += 100;
  g_themeMode.service(cfg);                       // the refusal, fix not applied yet
  selectTheme("heavy2");                          // remembers THEME + "heavy"
  frames(200);                                    // frame 1: the fix finds the selection moved on, heavy2 is refused; frame 2: its fix
  plenty();                                       // the previous theme may load now
  CHECK(saves == 1);                           // one fix: for heavy2, not two
  CHECK(cfg.themeId == Heavy);                    // the previous selection of the new pick came back
}
// The fix of a refusal runs once. A user who sets the same theme again by a
// config save (not a select, so the refusal text is still there) gets a load,
// not a second fix that takes it out of the settings again.
static void testTheFixRunsOnce() {
  reset(MODE_THEME, Heavy);
  noRoomFor(Heavy);
  frames(500);
  CHECK(cfg.themeId == "" && saves == 1);
  plenty();
  cfg.themeId = Heavy;                            // a config save names it again
  cfg.mode = MODE_THEME;
  appInvalidate();
  frames(1000);
  CHECK(cfg.themeId == Heavy);
  CHECK(saves == 1);
  CHECK(g_gfx.rows > 0);
}
// Review of #147, round 2, point 1: the retry fired long ago. 2^31 ms (24.8
// days) later the delay's comparison would turn negative again; a later release
// (a carousel page change, a request) must still let the theme load.
static void testALaterReloadStillLoadsAfter24Days() {
  reset(MODE_THEME, Heavy);
  frames(9000);                                   // passes
  g_themeMode.release(UINT32_MAX);
  noRoomFor(Heavy);
  frames(500);                                    // a wait begins
  CHECK(lastText() == Waiting);
  roomFor(Heavy);
  frames(6000);                                   // the retry fired: the theme runs again
  CHECK(g_themeMode.error().length() == 0);
  g_millis += 0x80000000u;                        // 24.8 days later
  g_themeMode.release(UINT32_MAX);                // a carousel page change frees it
  const unsigned rows = g_gfx.rows;
  frames(1000);
  CHECK(g_gfx.rows > rows);                       // it is loaded and drawn again
  CHECK(g_themeMode.error().length() == 0);
  CHECK(lastText() != "");                        // not a blank THEMES screen
  CHECK(cfg.themeId == Heavy && saves == 0);
}
// A theme change that reaches service() by the settings (no invalidate()) goes
// through unload(): the wait of the old theme is not the new theme's.
static void testAThemeChangeEndsTheWaitOfTheOldTheme() {
  install(Other, 1, 5);
  reset(MODE_THEME, Heavy);
  frames(9000);
  g_themeMode.release(UINT32_MAX);
  noRoomFor(Heavy);
  frames(500);                                    // Heavy waits
  CHECK(lastText() == Waiting);
  plenty();
  cfg.themeId = Other;                            // the settings name another theme
  const unsigned rows = g_gfx.rows;
  frames(300);                                    // far inside the 5 s delay
  CHECK(g_gfx.rows > rows);                       // the other theme loads at once
}
// Review of #147, round 2, point 2: the save of a picked theme is not made
// under service(); service() only asks for it.
static void testAServiceCallDoesNotSaveTheAcceptedPick() {
  reset(MODE_STOCKS, "");
  selectTheme(Light);
  for (unsigned t = 0; t < 12000; t += 100) {     // service() alone, as many frames as it takes to pass
    g_millis += 100;
    g_themeMode.service(cfg);
  }
  CHECK(saves == 0);
  CHECK(g_gfx.rows > 0 && g_themeMode.error().length() == 0);   // the theme runs
}
// ... and the save happens once, at the next loop top.
static void testTheAcceptedPickIsSavedAtTheNextLoopTop() {
  reset(MODE_STOCKS, "");
  selectTheme(Light);
  serviceOnly(12000);                             // the pick passed inside service(): only a request was made
  CHECK(saves == 0);
  g_themeMode.applyAccepted(cfg);                 // the loop top
  CHECK(saves == 1);
  g_themeMode.applyAccepted(cfg);                 // asked again: nothing is left to save
  frames(2000);
  CHECK(saves == 1);
  CHECK(cfg.themeId == Light && cfg.mode == MODE_THEME);
  CHECK(g_themeMode.refusal() == "");
}
// A loop top with nothing picked does nothing.
static void testNoPickMeansNoSave() {
  reset(MODE_THEME, Light);
  frames(12000);
  g_themeMode.applyAccepted(cfg);
  CHECK(saves == 0);
}
// A device with no theme set (the settings name none) makes no save at boot:
// the loop top has nothing to save when nothing was picked. (A flag that
// started set would save at the first loop, as "" is the loaded theme too.)
static void testNoThemeMeansNoSaveAtBoot() {
  reset(MODE_STOCKS, "");
  frames(1000);
  CHECK(saves == 0);
  g_themeMode.applyAccepted(cfg);
  CHECK(saves == 0);
}
// The save of the accept is the last thing the theme's frame makes possible:
// the failure is still said, from the loop top.
static void testAFailedAcceptSaveIsSaidFromTheLoopTop() {
  reset(MODE_STOCKS, "");
  saveWorks = false;
  selectTheme(Light);
  serviceOnly(12000);
  CHECK(g_themeMode.refusal() == "");             // nothing tried yet
  g_themeMode.applyAccepted(cfg);
  saveWorks = true;
  CHECK(saves == 1);
  CHECK(g_themeMode.refusal() != "");
  CHECK(g_themeMode.error() == g_themeMode.refusal());
  CHECK(cfg.themeId == Light);
}
// The save builds the settings as JSON and needs heap: when the heap is short
// at that moment the theme is freed first, as for a web request, and loads
// again when there is room.
static void testTheSaveOfAPickFreesTheThemeWhenTheHeapIsShort() {
  reset(MODE_STOCKS, "");
  selectTheme(Light);
  serviceOnly(12000);
  ESP.freeHeap = 5000;                            // under ParseFreeHeap: a request would free the theme
  ESP.maxBlock = 2000;
  g_themeMode.applyAccepted(cfg);
  CHECK(saves == 1);
  const unsigned rows = g_gfx.rows;
  serviceOnly(300);
  CHECK(g_gfx.rows == rows);                      // freed: nothing drawn from the theme
  CHECK(lastText() == Waiting);                   // and it says so
  plenty();
  serviceOnly(300);
  CHECK(g_gfx.rows > rows);                       // loaded again, no delay (a release is not a refusal)
}
// The ordering caveat: a web request runs between the accept (end of the
// frame) and the loop top. A select of another theme there must not have the
// fix save the new, unloaded pick.
static void testASelectBetweenTheAcceptAndTheFixIsNotSaved() {
  install(Other, 1, 5);
  reset(MODE_STOCKS, "");
  selectTheme(Light);
  serviceOnly(12000);                             // Light accepted, the fix is due at the next loop top
  selectTheme(Other);                             // a request comes first
  g_themeMode.applyAccepted(cfg);
  CHECK(saves == 0);                              // the live settings now name Other, which has not loaded
  frames(12000);
  CHECK(saves == 1);                              // Other passes and is saved on its own
  CHECK(cfg.themeId == Other);
}
// The same theme selected again in that gap is a new pick with its own pass.
static void testTheSameThemeSelectedAgainWaitsForItsOwnPass() {
  reset(MODE_STOCKS, "");
  selectTheme(Light);
  serviceOnly(12000);
  selectTheme(Light);
  g_themeMode.applyAccepted(cfg);
  CHECK(saves == 0);
  frames(12000);
  CHECK(saves == 1);
}
// A config save in that gap that takes the theme off the screen: that save
// wrote the settings, and the fix has nothing to add.
static void testAConfigChangeBetweenTheAcceptAndTheFixEndsIt() {
  reset(MODE_STOCKS, "");
  selectTheme(Light);
  serviceOnly(12000);
  cfg.mode = MODE_USAGE;                          // the user saved another mode
  appInvalidate();
  g_themeMode.applyAccepted(cfg);
  CHECK(saves == 0);
  frames(12000);
  CHECK(saves == 0);
}
// The guard of applyAccepted on its own: a settings change that the modes were
// not told about (no invalidate, so no unload) must not be saved as the pick.
// The real paths all invalidate; this guard is the second line of defence.
static void testASelectionThatMovedOnWithoutInvalidateIsNotSaved() {
  reset(MODE_STOCKS, "");
  selectTheme(Light);
  serviceOnly(12000);                             // accepted, the save is due
  cfg.themeId = Other;                            // moved on, the mode is not told
  g_themeMode.applyAccepted(cfg);
  CHECK(saves == 0);
}
static void testASelectRefusalPutsThePreviousModeBack() {
  reset(MODE_STOCKS, "");
  selectTheme(Heavy);
  noRoomFor(Heavy);
  frames(500);
  CHECK(cfg.mode == MODE_STOCKS && cfg.themeId == "");
  CHECK(saves == 1);
}

int main() {
  install(Heavy, 32, 128);
  install(Light, 1, 5);
  CHECK(bytesFor(Heavy) + WifiReserveFreeHeap - 1 >= ThemeMode::ParseFreeHeap);   // a load starts, then is refused
  CHECK(bytesFor(Light) + WifiReserveFreeHeap < 60000);
  testALightThemeRuns();
  testRunsIsTrueOnlyForTheLoadedTheme();
  testAFirstLoadRefusalClearsTheSetting();
  testRefusalBeforeBuildDrawsTheReason();
  testARefusedReloadWaitsAndIsTriedAgain();
  testInstallingAnotherThemeKeepsThePass();
  testDeletingAnotherThemeKeepsThePass();
  testAnotherInstallKeepsAnEarlierRefusal();
  testReinstallingTheRefusedThemeClearsTheRefusal();
  testReinstallingTheRunningThemeIsAFirstLoad();
  testAShortCarouselDwellStillPasses();
  testOneShortVisitIsNotAPass();
  testAnotherPathForgetsThePreviousMode();
  testAnotherPathDropsThePendingPick();
  testASelectStillSavesAfterThePass();
  testASelectClearsAnEarlierRefusal();
  testASelectTheSmallerCheckAcceptsEndsInTheRefusal();
  testASelectTheSmallerCheckAcceptsWaitsForTheHeap();
  testAFailedSaveOfThePickIsSaid();
  testASettingsChangeEndsTheWait();
  testTheWaitMessageIsDrawnOnceWhileTheTextStays();
  testTheWaitMessageIsDrawnAgainAfterAnInvalidate();
  testTheWaitMessageIsDrawnAgainAfterTheThemeDrewOverIt();
  testANewErrorIsDrawnAfterAWait();
  testAnotherThemeStartsItsOwnWatch();
  testAPickOfTheRunningThemeIsAFirstLoad();
  testTheNetRefusesAReloadAsAWait();
  testTheNetRefusesAFirstLoad();
  testASavedThemeRefusedBeforeTheBuildAtBootIsCleared();
  testASavedThemeRefusedByTheWatchAtBootWaitsAndComesBack();
  testADipSixSecondsAfterBootIsAWait();
  testTheRetryAfterABootWaitIsAReload();
  testABootThemeTheWatchKeepsRefusingIsClearedAfterTheCap();
  testABootWaitThatTheCheckBeforeTheBuildKeepsRefusingIsClearedAfterTheCap();
  testABootThemeThatRanWaitsWithoutACap();
  testAPickedThemeThatRanWaitsWithoutACap();
  testAPickOfTheBootThemeIsAFirstLoad();
  testAnotherThemeThanTheBootThemeIsAFirstLoad();
  testUnloadEndsAPendingAccept();
  testAServiceCallDoesNotSaveTheSettings();
  testASelectBetweenARefusalAndItsFixKeepsThePrevious();
  testTheFixRunsOnce();
  testASelectRefusalPutsThePreviousModeBack();
  testALaterReloadStillLoadsAfter24Days();
  testAThemeChangeEndsTheWaitOfTheOldTheme();
  testAServiceCallDoesNotSaveTheAcceptedPick();
  testTheAcceptedPickIsSavedAtTheNextLoopTop();
  testNoPickMeansNoSave();
  testNoThemeMeansNoSaveAtBoot();
  testAFailedAcceptSaveIsSaidFromTheLoopTop();
  testTheSaveOfAPickFreesTheThemeWhenTheHeapIsShort();
  testASelectBetweenTheAcceptAndTheFixIsNotSaved();
  testTheSameThemeSelectedAgainWaitsForItsOwnPass();
  testAConfigChangeBetweenTheAcceptAndTheFixEndsIt();
  testASelectionThatMovedOnWithoutInvalidateIsNotSaved();
  if (failures) {
    std::printf("mode flow tests: %d failure(s)\n", failures);
    return 1;
  }
  std::printf("mode flow tests passed\n");
  return 0;
}
