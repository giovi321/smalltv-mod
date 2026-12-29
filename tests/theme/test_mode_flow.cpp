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
// The consent tests read what a fetch left in the mode (the fetched values). The standard
// headers ThemeMode.h includes come first, so that only the mode's own members are opened.
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#define private public
#include "ThemeMode.h"
#undef private
#include "Clock.h"
#include "Gfx.h"
#include "Platform.h"
#include "ThemeCatalog.h"
#include "ThemeDataClient.h"
#include "ThemeFootprint.h"
#include "WifiReserve.h"
#include <Arduino_GFX_Library.h>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <string>
#include <vector>

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)
// The same for two numbers, which the failure line then says.
#define CHECK_AT_MOST(value, limit) do { const long v_ = long(value), l_ = long(limit); if (v_ > l_) { std::printf("FAIL %s:%d  %s is %ld, more than %s = %ld\n", __FILE__, __LINE__, #value, v_, #limit, l_); failures++; } } while (0)
#define CHECK_EQUAL(a, b) do { const long a_ = long(a), b_ = long(b); if (a_ != b_) { std::printf("FAIL %s:%d  %s is %ld, not %s = %ld\n", __FILE__, __LINE__, #a, a_, #b, b_); failures++; } } while (0)

// ---- the heap, as the tests that count bytes see it ------------------------
// Every allocation through operator new is counted: g_live is the bytes asked
// for and not freed yet, g_news the number of allocations made. A header of 16
// bytes in front of each block holds its size, so a delete can take it off.
// The numbers are for differences between two moments of the same run; the
// host's pointers and strings are twice the device's, so they are never
// compared with the device's figures. The other tests do not look at them.
static long g_live = 0;
static long g_peak = 0;   // the most g_live has been since a test last set it to g_live
static unsigned long g_news = 0;
void* operator new(size_t n) {
  void* block = std::malloc(n + 16);
  if (!block) throw std::bad_alloc();
  *static_cast<size_t*>(block) = n;
  g_live += long(n);
  if (g_live > g_peak) g_peak = g_live;
  ++g_news;
  return static_cast<char*>(block) + 16;
}
void operator delete(void* p) noexcept {
  if (!p) return;
  void* block = static_cast<char*>(p) - 16;
  g_live -= long(*static_cast<size_t*>(block));
  std::free(block);
}
void operator delete(void* p, size_t) noexcept { operator delete(p); }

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
static int localSeconds = -1;
bool clockNow(struct tm& t) {
  if (heapFallsInTheFrame) {
    ESP.freeHeap = 3000;
    ESP.maxBlock = 2000;
  }
  if (localSeconds < 0) return false;
  t.tm_hour = localSeconds / 3600;
  t.tm_min = localSeconds / 60 % 60;
  t.tm_sec = localSeconds % 60;
  t.tm_mday = 1;
  t.tm_year = 126;
  return true;
}
// A theme's data fetch, as the test wants it (ThemeDataClient.cpp is not built
// here). It ends at once, so the frame after it collects the result. It needs
// the Wi-Fi up: a test sets WiFi.connected (WiFi.up is the same flag). The
// reply is, in this order: `clientAnswer` (a success with this value for the
// first field), or else the reply that the test set for the source (replies[],
// see nineValues()). The location tests set replies[] to fail (startOnline).
// It records the URL it is asked to fetch and the time of each request.
struct Reply {
  std::vector<smalltv::ThemeValue> values;
  bool ok = true;
};
static Reply replies[4];
static unsigned fetchesStarted = 0;             // the requests the client took
static std::vector<std::string> fetchedUrls;   // the URL of every request that reached the client
static std::vector<int> notedOutcomes;         // what the mode told the status (themeFetchNote)
static bool clientTakesFetch = true;           // false: the client refuses (a short heap)
static std::string clientAnswer;               // not empty: the request ends as a success with this value for the first field
static std::vector<uint32_t> fetchedAt;        // the time (g_millis) of every request that reached the client
static bool clientRecords = false;             // true: the client records the URL and the time of each request (the location tests)
static bool clientNotes = false;              // true: the client notes how a request ended, as ThemeDataClient.cpp does (0 ok, 2 failed)
bool startThemeDataFetch(const std::shared_ptr<smalltv::DataFetch>& request) {
  if (clientRecords) {   // not by default: the heap tests count every byte (g_live)
    fetchedUrls.push_back(request->source.url);
    fetchedAt.push_back(g_millis);
  }
  if (!clientTakesFetch) return false;
  ++fetchesStarted;
  if (!clientAnswer.empty()) {
    request->values.push_back({request->source.id + "." + request->source.fields[0].id, clientAnswer});
    request->finish(true);
    if (clientNotes) notedOutcomes.push_back(0);
    return true;
  }
  const Reply& reply = replies[request->index & 3];
  request->values = reply.values;
  request->finish(reply.ok);
  if (clientNotes) notedOutcomes.push_back(reply.ok ? 0 : 2);
  return true;
}
void themeFetchNote(int outcome) {
  if (clientRecords) notedOutcomes.push_back(outcome);
}
// The heap gate's room for `extra` more bytes (ThemeDataClient.h): the extra bytes the mode asked for, each time.
static std::vector<uint32_t> roomAsked;
static bool clientHasRoom = true;               // false: the gate has no room for the fill of a URL
bool themeFetchRoom(uint32_t extra) {
  roomAsked.push_back(extra);
  return clientHasRoom;
}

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
  WiFi.up = false;            // offline: no data fetch starts (a test of the data path sets it)
  g_themeMode.~ThemeMode();   // a device that has just booted
  new (&g_themeMode) ThemeMode();
  screen.clear();
  g_gfx.rows = 0;
  g_gfx.clearPicture();
  WiFi.connected = false;   // a test that needs a data fetch connects it
  fetchesStarted = 0;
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

// ---- a theme with data sources (made from manifest text) -----------------------
// Spec 2, two sources `w` (5 fields) and `s` (4 fields) with an interval of 10 s,
// a text layer for each of the nine values and one for each of the two
// `<source>.age` values, so what is on the screen says what the engine holds.
// Every key and value is 15 characters or fewer, so no text has a heap block of
// its own and the bytes a test counts are the lists'. `padding` adds text
// layers with a long static text, so that the engine's estimate (the check
// before the build) is large enough for a test that refuses the theme.
static const char* const DataUrl = "http://data.example.test/v.json";
static std::string wrapPackage(const std::string& manifest) {
  std::string out = "STH1";
  put16(out, 1);
  put16(out, 0);
  const std::string path = "theme.json";
  put16(out, unsigned(path.size()));
  put32(out, unsigned(manifest.size()));
  return out + path + manifest;
}
static std::string dataLayer(int index, const std::string& value) {
  char layer[300];
  std::snprintf(layer, sizeof layer, "%s{\"id\":\"t%02d\",\"type\":\"text\",\"x\":4,\"y\":%d,\"value\":\"%s\",\"size\":12,\"color\":\"#ffffff\"}",
                index ? "," : "", index, 4 + index * 14, value.c_str());
  return layer;
}
static std::string dataManifest(const std::string& id, int padding, int sourceCount = 2, int spec = 2) {
  std::string m = "{\"spec\":" + std::to_string(spec) + ",\"theme\":{\"id\":\"" + id + "\",\"name\":\"Test\",\"author\":\"test\",\"version\":\"1\"},"
                  "\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"},\"data\":[";
  const char* const sources[2] = {"w", "s"};
  const char* const names[2] = {"a", "b"};
  const int counts[2] = {5, 4};
  for (int s = 0; s < sourceCount; ++s) {
    m += std::string(s ? "," : "") + "{\"id\":\"" + sources[s] + "\",\"url\":\"" + DataUrl + "\",\"interval\":10,\"fields\":[";
    for (int f = 1; f <= counts[s]; ++f) m += std::string(f > 1 ? "," : "") + "{\"id\":\"" + names[s] + std::to_string(f) + "\",\"path\":\"" + names[s] + std::to_string(f) + "\"}";
    m += "]}";
  }
  m += "],\"layers\":[";
  int index = 0;
  for (int s = 0; s < sourceCount; ++s)
    for (int f = 1; f <= counts[s]; ++f) m += dataLayer(index++, std::string("{") + sources[s] + "." + names[s] + std::to_string(f) + "}");
  if (spec >= 2)   // a spec 1 theme has no ages
    for (int s = 0; s < sourceCount; ++s) m += dataLayer(index++, std::string("{") + sources[s] + ".age}");
  for (int p = 0; p < padding; ++p) m += dataLayer(index++, std::string(100, 'x'));
  return m + "]}";
}
// One source, one long text that scrolls: what an identical fetch must not restart.
// `scrolls` false: the same long text without the scroll (it does not move, so a frame that is told of
// nothing allocates nothing).
static std::string scrollManifest(const std::string& id, bool scrolls = true) {
  return "{\"spec\":2,\"theme\":{\"id\":\"" + id + "\",\"name\":\"Test\",\"author\":\"test\",\"version\":\"1\"},"
         "\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"},\"data\":[{\"id\":\"w\",\"url\":\"" + std::string(DataUrl) +
         "\",\"interval\":10,\"fields\":[{\"id\":\"a1\",\"path\":\"a1\"}]}],\"layers\":[{\"id\":\"t00\",\"type\":\"text\",\"x\":4,\"y\":40,"
         "\"value\":\"{w.a1} 0123456789 0123456789 0123456789 0123456789\",\"size\":12,\"color\":\"#ffffff\"" +
         (scrolls ? ",\"scroll\":{\"width\":120,\"mode\":\"loop\",\"speed\":30,\"pause\":500,\"gap\":24}" : "") + "}]}";
}
static const char* const DataTheme = "values";
static const char* const DataTheme2 = "values2";   // the same theme under another id
static const char* const DataTheme1 = "values1";   // the same, as a spec 1 theme: no `<source>.age` values
static const char* const BigDataTheme = "valuesbig";   // the same, heavy enough to be refused
static const char* const ScrollTheme = "scrolling";
static const char* const LongTheme = "longtext";   // one source, one long text that does not scroll
static const int Padding = 12;

// What the next fetches of the two sources bring: nine values, the first one
// as given, and every fetch ends well.
static void nineValues(const std::string& first) {
  replies[0].values = {{"w.a1", first}, {"w.a2", "20.5"}, {"w.a3", "31"}, {"w.a4", "42"}, {"w.a5", "53"}};
  replies[1].values = {{"s.b1", "6.6"}, {"s.b2", "7"}, {"s.b3", "88"}, {"s.b4", "9.9"}};
  replies[0].ok = replies[1].ok = true;
}
// Every fetch fails from now on (the values and the ages stay as they are).
static void failFetches() { replies[0].ok = replies[1].ok = false; }
// A device with the theme `id` selected, the Wi-Fi up and nine values to fetch. `picked`: the
// theme is a pick of the web UI on a device that had no theme (a first load, which a refusal
// clears); else it is the theme the settings held at boot (it passed in an earlier boot, so
// the watch only makes it wait).
static void dataDevice(const char* id, bool wifi = true, bool picked = false) {
  if (picked) {
    reset(MODE_STOCKS, "");
    selectTheme(id);
  } else {
    reset(MODE_THEME, id);
  }
  nineValues("-12.3");
  WiFi.connected = wifi;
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
  g_themeMode.freeForRequest();                   // Carousel.h's next() on the outgoing page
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

// ---- fetched values: what the screen shows, and when it is drawn ----------------
// The checks of this group say what a theme with data sources does today; they
// hold before and after the change that keeps the values once (they are the
// guards of that change). The picture is the 240 x 240 screen of the shim: a
// theme that shows other values draws another picture.

// The picture of the theme once the nine values (and the two ages) have arrived.
static uint64_t pictureWith(const char* first) {
  dataDevice(DataTheme);
  nineValues(first);
  frames(500);
  CHECK(fetchesStarted == 2);   // w, then s: each one's result is collected one frame later
  return g_gfx.hash();
}

static void testAFetchedValueReachesTheScreen() {
  dataDevice(DataTheme, false);
  frames(500);
  CHECK(g_themeMode.error().length() == 0 && g_gfx.rows > 0);
  CHECK(fetchesStarted == 0);
  const uint64_t placeholders = g_gfx.hash();
  const unsigned rows = g_gfx.rows;
  WiFi.connected = true;
  frames(500);
  CHECK(fetchesStarted == 2);
  CHECK(g_gfx.rows > rows);              // the values were drawn
  CHECK(g_gfx.hash() != placeholders);   // and the picture is not the placeholders' any more
  // The same input gives the same picture, another first value another one.
  CHECK(pictureWith("-12.3") == pictureWith("-12.3"));
  CHECK(pictureWith("-12.3") != pictureWith("-12.4"));
  CHECK(pictureWith("-12.3") != placeholders);
}

static void testAChangedValueDrawsAgain() {
  const uint64_t expected = pictureWith("-13.4");
  dataDevice(DataTheme);
  frames(500);
  const unsigned rows = g_gfx.rows;
  const uint64_t before = g_gfx.hash();
  CHECK(fetchesStarted == 2 && before != expected);
  nineValues("-13.4");
  frames(10300);   // both sources are due again 10 s after their last fetch
  CHECK(fetchesStarted == 4);
  CHECK(g_gfx.rows > rows);
  CHECK(g_gfx.hash() == expected);
}

// The same texts again (the next interval) change nothing: nothing is drawn.
static void testTheSameValuesDrawNothing() {
  dataDevice(DataTheme);
  frames(500);
  const unsigned rows = g_gfx.rows;
  const uint64_t picture = g_gfx.hash();
  CHECK(fetchesStarted == 2);
  frames(10300);
  CHECK(fetchesStarted == 4);   // they were fetched and merged ...
  CHECK(g_gfx.rows == rows);    // ... and not one row was drawn
  CHECK(g_gfx.hash() == picture);
  frames(10000);
  CHECK(fetchesStarted == 6 && g_gfx.rows == rows);
}

// A scrolling text goes on across a fetch that brings the same text (the pause
// of its schedule is not started again), as it does across a fetch that fails.
static uint64_t scrollPicture(bool secondFetchWorks, const char* secondValue, uint64_t* movedBy) {
  reset(MODE_THEME, ScrollTheme);
  WiFi.connected = true;
  replies[0].values = {{"w.a1", "-12.3"}};
  replies[0].ok = true;
  frames(2000);
  CHECK(fetchesStarted == 1);
  replies[0].values = {{"w.a1", secondValue}};
  replies[0].ok = secondFetchWorks;
  frames(10300);
  CHECK(fetchesStarted == 2);
  const uint64_t picture = g_gfx.hash();
  frames(300);
  if (movedBy) *movedBy = g_gfx.hash();   // the text is scrolling: the picture moves
  return picture;
}
static void testAnIdenticalFetchDoesNotRestartAScroll() {
  uint64_t later = 0;
  const uint64_t identical = scrollPicture(true, "-12.3", &later);
  CHECK(identical != later);                                     // it scrolls
  CHECK(identical == scrollPicture(false, "-12.3", nullptr));    // the same time on, with a fetch that failed
  CHECK(identical != scrollPicture(true, "-12.4", nullptr));     // another text shows another picture
}

// The "<source>.age" values: they appear with the first fetch, and a minute
// later, with no fetch ending well in between, they are 1 and the screen is
// drawn again, once for the minute and not on the frames between.
static void testTheAgesChangeTheScreenOncePerMinute() {
  dataDevice(DataTheme);
  frames(500);
  failFetches();   // the values stay, the ages grow
  const unsigned rows = g_gfx.rows;
  const uint64_t zero = g_gfx.hash();
  frames(50000);
  CHECK(g_gfx.rows == rows && g_gfx.hash() == zero);
  frames(15000);   // a minute after the two successes
  CHECK(g_gfx.rows > rows && g_gfx.hash() != zero);
  const unsigned oneMinute = g_gfx.rows;
  const uint64_t one = g_gfx.hash();
  frames(40000);
  CHECK(g_gfx.rows == oneMinute && g_gfx.hash() == one);
  frames(25000);   // and the next minute
  CHECK(g_gfx.rows > oneMinute && g_gfx.hash() != one);
}

// A fetch that fails changes nothing, before any value and after the values.
static void testAFailedFetchChangesNothing() {
  dataDevice(DataTheme);
  failFetches();
  frames(500);
  CHECK(fetchesStarted == 2);
  const unsigned rows = g_gfx.rows;
  const uint64_t placeholders = g_gfx.hash();
  frames(30000);
  CHECK(g_gfx.rows == rows && g_gfx.hash() == placeholders);
  dataDevice(DataTheme);
  frames(500);
  const unsigned rowsWith = g_gfx.rows;
  const uint64_t picture = g_gfx.hash();
  failFetches();
  frames(55000);
  CHECK(fetchesStarted >= 3);   // a fetch did fail
  CHECK(g_gfx.rows == rowsWith && g_gfx.hash() == picture);
}

// A release (a web request frees the theme) keeps the values; the reload gives
// them to the first frame, with no fetch in between.
static void testAReloadDrawsTheKeptValuesInItsFirstFrame() {
  dataDevice(DataTheme);
  frames(500);
  const uint64_t picture = g_gfx.hash();
  CHECK(fetchesStarted == 2);
  g_themeMode.release(UINT32_MAX);
  WiFi.connected = false;
  CHECK(!g_themeMode.runs(DataTheme));
  g_gfx.clearPicture();   // what is on the screen now is what the reload draws
  serviceOnly(100);
  CHECK(g_themeMode.runs(DataTheme));
  CHECK(g_gfx.hash() == picture);
  CHECK(fetchesStarted == 2);
}

// A theme switch (unload) starts the next theme with no values: it shows its
// placeholders until its own fetch brings some.
static void testAThemeSwitchStartsTheNextThemeWithNoValues() {
  dataDevice(DataTheme2);
  failFetches();
  frames(500);
  const uint64_t placeholders = g_gfx.hash();
  dataDevice(DataTheme);
  frames(500);
  CHECK(g_gfx.hash() != placeholders);   // the values are on the screen
  failFetches();
  selectTheme(DataTheme2);
  frames(500);
  CHECK(g_themeMode.runs(DataTheme2));
  CHECK(g_gfx.hash() == placeholders);
  CHECK(fetchesStarted == 4);   // the new theme's own two fetches
}

// The final refusal for lack of memory (a theme that never passed) clears the
// values too: the same theme, picked again, starts with none.
static void testAFinalRefusalStartsTheNextLoadWithNoValues() {
  dataDevice(DataTheme);
  failFetches();
  frames(500);
  const uint64_t placeholders = g_gfx.hash();
  dataDevice(DataTheme, true, true);
  frames(500);
  CHECK(g_gfx.hash() != placeholders);
  ESP.freeHeap = 3000;   // the heap falls while the watch looks
  ESP.maxBlock = 2000;
  frames(500);
  CHECK(cfg.themeId == "" && saves == 1 && g_themeMode.refusal() == Refused);
  plenty();
  failFetches();
  selectTheme(DataTheme);
  frames(500);
  CHECK(g_themeMode.runs(DataTheme));
  CHECK(g_gfx.hash() == placeholders);
}

// A refusal that waits (a theme that passed, a reload that finds the heap short)
// keeps the values for the retry.
static void testARefusalThatWaitsKeepsTheValues() {
  dataDevice(BigDataTheme);
  frames(9000);   // passes
  const uint64_t picture = g_gfx.hash();
  CHECK(g_themeMode.runs(BigDataTheme) && fetchesStarted >= 2);
  g_themeMode.release(UINT32_MAX);
  noRoomFor(BigDataTheme);
  WiFi.connected = false;
  frames(2000);
  CHECK(lastText() == Waiting && g_themeMode.refusal() == "");
  roomFor(BigDataTheme);
  frames(12000);
  CHECK(g_themeMode.runs(BigDataTheme));
  CHECK(g_gfx.hash() == picture);
}

// The memory watch (ThemeMargin.h) restarts when the first values of a load change the texts, and
// only then. The watch is 8 s long; the theme loads in the first frame. A dip of the heap that
// comes after the first 8 s is refused only if the first values moved the end of the watch.
// The Wi-Fi comes up at `wifiAtMs` (0: never); the fetches bring nine values, or none that the
// reply names when `emptyReply` is set; at `changeAtMs` (0: never) the next fetches bring another
// first value; at `dipAtMs` the heap falls for four frames. True: the watch refused the theme.
static bool dipRefuses(unsigned wifiAtMs, bool emptyReply, unsigned changeAtMs, unsigned dipAtMs, const char* id = DataTheme) {
  dataDevice(id, false, true);
  if (emptyReply) {
    replies[0].values.clear();
    replies[1].values.clear();
  }
  unsigned now = 0;
  const auto runTo = [&](unsigned until) {
    if (until > now) frames(until - now);
    now = until > now ? until : now;
  };
  if (wifiAtMs) {
    runTo(wifiAtMs);
    WiFi.connected = true;
  }
  if (changeAtMs) {
    runTo(changeAtMs);
    nineValues("-13.4");
  }
  runTo(dipAtMs);
  ESP.freeHeap = 3000;
  ESP.maxBlock = 2000;
  frames(400);
  return cfg.themeId != id;
}
static void testTheMarginWatchRestartsAtTheFirstValues() {
  CHECK(dipRefuses(5000, false, 0, 9000));    // first values at 5 s: the watch runs to about 13 s
  CHECK(!dipRefuses(0, false, 0, 9000));      // no fetch: the watch ended at 8 s, the dip comes later
  CHECK(dipRefuses(5000, true, 0, 9000));     // a fetch that ends well but brings no value restarts it as well
  // A spec 1 theme has no ages, so a fetch that ends well and brings nothing new changes no text and
  // makes no age: the watch restarts on the applied result all the same (what the base does), not on
  // a difference of texts.
  CHECK(dipRefuses(5000, true, 0, 9000, DataTheme1));
  CHECK(!dipRefuses(0, true, 0, 9000, DataTheme1));
  CHECK(dipRefuses(5000, false, 0, 9000, DataTheme1));
}
static void testTheMarginWatchRestartsOnlyAtTheFirstValues() {
  // Values at 1 s (the watch goes on to about 9 s), the next fetch at about 11 s brings a changed text
  // after the watch is over: that does not start it again, so a dip at 12 s is not refused.
  CHECK(!dipRefuses(1000, false, 10000, 12000));
  // The same dip at 12 s is refused when the first values came at 5 s (the watch runs to about 13 s): the test sees a restart.
  CHECK(dipRefuses(5000, false, 0, 12000));
}

// ---- the values are held once ----------------------------------------------------
// Before the change a theme with data sources held its values twice: ThemeMode's own list (grown
// by push_back, so in a block of 16 slots for 9 values and 2 ages) and a copy of it in the engine.
// These tests count the bytes that operator new has live (g_live: bytes asked for, so no
// rounding), and say how many a theme's values hold. A ThemeValue is 64 bytes on this host (two
// std::strings); every key and value of the test theme fits in the string itself, so the bytes
// are the lists' and nothing else.
//
// Which of them were green before the change (guards) and which red is said in
// cloud-results/values-dedupe/logs/red-*.log.
static const long Slot = long(sizeof(smalltv::ThemeValue));
static const long Values = 9 + 2;   // nine fetched values and the two `<source>.age` values
static const long Slack = 0;

// Bytes live once all the values have arrived and no fetch is in flight, minus the bytes live
// before the first fetch (the theme loaded and drawn, no value).
static long heldByTheValues() {
  dataDevice(DataTheme, false);
  frames(500);
  const long before = g_live;
  WiFi.connected = true;
  frames(500);
  WiFi.connected = false;
  CHECK(fetchesStarted == 2);
  return g_live - before;
}
// Not two lists: at most the one list that push_back grows (16 slots for these 11 values).
static void testValuesHeldOnce() {
  CHECK_AT_MOST(heldByTheValues(), 16 * Slot + Slack);
}
// And that one list is exact: the reserve at the first values asks for the 11 slots, not for a doubling.
static void testValuesHeldExactly() {
  CHECK_AT_MOST(heldByTheValues(), Values * Slot + Slack);
}

// After a theme switch and after the final refusal the list's block is given back, not only
// emptied (std::vector::clear() keeps it): the bytes live equal those of a run that never had values.
static void testTheBlockIsGivenBackByASwitch() {
  dataDevice(DataTheme2);
  failFetches();
  frames(500);
  const long never = g_live;   // the second theme loaded, no value fetched
  dataDevice(DataTheme);
  frames(500);
  failFetches();
  selectTheme(DataTheme2);
  frames(500);
  CHECK(g_themeMode.runs(DataTheme2));
  CHECK_EQUAL(g_live, never);
}
static long liveAfterARefusal(bool withValues) {
  dataDevice(DataTheme, withValues, true);
  frames(500);
  ESP.freeHeap = 3000;
  ESP.maxBlock = 2000;
  frames(500);
  CHECK(cfg.themeId == "" && saves == 1 && g_themeMode.refusal() == Refused);
  plenty();
  return g_live;
}
static void testTheBlockIsGivenBackByARefusal() {
  const long never = liveAfterARefusal(false);
  CHECK_EQUAL(liveAfterARefusal(true), never);
}
// The block is given back by the refusal itself, before the settings fix of the next loop top (it
// saves the settings and needs the heap; its unload would free the list too, one frame later).
static long liveAtTheRefusal(bool withValues) {
  dataDevice(DataTheme, withValues, true);
  frames(500);
  ESP.freeHeap = 3000;
  ESP.maxBlock = 2000;
  serviceOnly(500);   // no loop top: applyRefusal() and the unload that follows it have not run
  CHECK(g_themeMode.refusal() == Refused && cfg.themeId == DataTheme);
  plenty();
  return g_live;
}
static void testTheBlockIsGivenBackAtTheRefusal() {
  const long never = liveAtTheRefusal(false);
  CHECK_EQUAL(liveAtTheRefusal(true), never);
}

// A theme that leaves the screen (another mode is set and the modes are invalidated, main.cpp's
// appInvalidate) frees its list at once, with nothing loaded after it to do that.
static long liveAfterLeavingTheScreen(bool withValues) {
  dataDevice(DataTheme, withValues);
  frames(500);
  cfg.mode = MODE_STOCKS;
  appInvalidate();
  return g_live;
}
static void testTheBlockIsGivenBackWhenTheThemeLeavesTheScreen() {
  const long never = liveAfterLeavingTheScreen(false);
  CHECK_EQUAL(liveAfterLeavingTheScreen(true), never);
}

// A fetch that fails makes no block: the list is made when the first values arrive, not at the
// load and not when a fetch fails (the memory watch looks at the first frames; a failed fetch
// must leave the heap as it was).
static void testAFailedFetchMakesNoBlock() {
  dataDevice(DataTheme, false);
  frames(500);
  const long before = g_live;
  WiFi.connected = true;
  failFetches();
  frames(500);
  CHECK(fetchesStarted == 2);
  CHECK_EQUAL(g_live, before);
}

// A package installed again under the same id with other sources (so a different set of
// values): the values kept for the old one do not belong to it.
static void testAChangedPackageStartsWithNoValues() {
  const std::string path = std::string("/themes/") + DataTheme + ".stheme";
  const std::string twoSources = LittleFS.files[path];
  LittleFS.files[path] = wrapPackage(dataManifest(DataTheme, 0, 1));
  dataDevice(DataTheme);
  failFetches();
  frames(500);
  const uint64_t placeholders = g_gfx.hash();   // the one-source theme with no value
  LittleFS.files[path] = twoSources;
  dataDevice(DataTheme);
  frames(500);
  CHECK(g_gfx.hash() != placeholders);
  LittleFS.files[path] = wrapPackage(dataManifest(DataTheme, 0, 1));
  installPackage(DataTheme);   // the upload releases the running theme, which keeps its values
  WiFi.connected = false;
  frames(500);
  CHECK(g_themeMode.runs(DataTheme));
  CHECK(g_gfx.hash() == placeholders);
  LittleFS.files[path] = twoSources;
}

// `device.wifi` follows the link: a theme that shows it is painted again when the link goes down or
// comes back, and a link that stays as it is costs nothing.
static void testTheWifiStateReachesTheTheme() {
  LittleFS.files["/themes/wifi.stheme"] = wrapPackage(
      "{\"spec\":2,\"theme\":{\"id\":\"wifi\",\"name\":\"Test\",\"author\":\"test\",\"version\":\"1\"},"
      "\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"},\"layers\":["
      "{\"id\":\"r\",\"type\":\"shape\",\"shape\":\"rectangle\",\"x\":0,\"y\":-20,\"width\":10,\"height\":10,\"fill\":\"#ffffff\","
      "\"bind\":{\"y\":{\"source\":\"device.wifi\",\"input\":[0,1],\"output\":[100,-20]}}}]}");
  reset(MODE_THEME, "wifi");
  WiFi.connected = true;
  frames(1000);
  CHECK(g_themeMode.error().length() == 0);
  for (int round = 0; round < 2; ++round) {
    unsigned rows = g_gfx.rows;
    frames(1000);
    CHECK(g_gfx.rows == rows);         // connected and steady: nothing is painted
    WiFi.connected = false;
    frames(1000);
    CHECK(g_gfx.rows > rows);          // gone: the layer comes on screen
    rows = g_gfx.rows;
    const unsigned long before = g_news;
    serviceOnly(1000);
    CHECK(g_gfx.rows == rows && g_news == before);
    WiFi.connected = true;
    frames(1000);
    CHECK(g_gfx.rows > rows);          // back: it leaves again
  }
}

// A fetch that brings the same texts does no work: the frame that collects it allocates what a
// frame that collects a failed fetch does (nothing), so no copy of the list is made and no text
// is expanded again (a frame that is told of nothing allocates what an idle frame of a plain theme
// does, which is nothing). The long-text theme has one source and a text that does not fit a
// string's own bytes, so a text that is expanded again does allocate.
static unsigned long collectFrameAllocations(bool fetchWorks) {
  reset(MODE_THEME, LongTheme);
  WiFi.connected = true;
  replies[0].values = {{"w.a1", "-12.3"}};
  replies[0].ok = true;
  frames(2000);
  CHECK(fetchesStarted == 1);
  replies[0].ok = fetchWorks;   // the second fetch: the same text, or a failure
  for (int i = 0; i < 200 && fetchesStarted < 2; ++i) serviceOnly(100);
  CHECK(fetchesStarted == 2);
  const unsigned long before = g_news;
  serviceOnly(100);   // the frame that collects it
  return g_news - before;
}
// What one frame allocates by itself: a loaded theme with no data source and no text beyond a
// string's own bytes (nothing to build again whatever the engine is told).
static unsigned long idleFrameAllocations() {
  reset(MODE_THEME, Light);
  frames(1000);
  const unsigned long before = g_news;
  serviceOnly(100);
  return g_news - before;
}
static void testAnIdenticalFetchAllocatesNothingMore() {
  const unsigned long failed = collectFrameAllocations(false);
  const unsigned long identical = collectFrameAllocations(true);
  CHECK_EQUAL(identical, failed);
  CHECK_EQUAL(identical, idleFrameAllocations());   // a frame that is told of nothing builds nothing
}

static void testRotationInput() {
  using Error = ThemeRotation::Error;
  ThemeRotation r;
  JsonDocument doc;
  auto o = doc.to<JsonObject>();
  o["enabled"] = true;
  CHECK(r.validate(o) == Error::TooFew);
  o["ids"] = "a,b";
  for (const char* json : {"0", "9", "3601", "12.5", "true", "null", "\"60\""}) {
    JsonDocument input;
    CHECK(!deserializeJson(input, json));
    o["seconds"] = input.as<JsonVariantConst>();
    CHECK(r.validate(o) == Error::Seconds);
  }
  o["seconds"] = 3600;
  o["sync"] = 1;
  CHECK(r.validate(o) == Error::Flags);
  o["sync"] = false;
  for (auto list : {"a,a", "a,", "a,,b", "../a,b", "a, b"}) {
    o["ids"] = list;
    CHECK(r.validate(o) == Error::Ids);
  }
  o["ids"] = 42;
  CHECK(r.validate(o) == Error::Ids);
  std::string full;
  for (int n = 0; n < 16; ++n) {
    if (n) full += ',';
    full += std::string(48, char('a' + n));
  }
  o["ids"] = full;
  CHECK(r.validate(o) == Error::None);
  r.read(o);
  doc.clear();
  r.relocateIds();
  CHECK(r.enabled && r.ids.length() == 783 && r.seconds == 3600);
  o = doc.to<JsonObject>();
  o["ids"] = "single";
  CHECK(r.validate(o) == Error::TooFew);
  o["ids"] = full + ",q";
  CHECK(r.validate(o) == Error::Ids);
  r.read(o);
  CHECK(r.ids.length() == 783);
}

static void testRotationDeadlines() {
  for (auto id : {"slow1", "slow2"}) {
    auto manifest = dataManifest(id, 0, 1);
    manifest.replace(manifest.find("interval\":10"), 12, "interval\":60");
    LittleFS.files[std::string("/themes/") + id + ".stheme"] = wrapPackage(manifest);
  }
  dataDevice("slow1");
  auto& r = cfg.themeRotation;
  r.ids = "slow1,slow2";
  r.seconds = 10;
  r.enabled = true;
  appInvalidate();
  g_millis = UINT32_MAX - 11000;
  frames(15500);
  CHECK(fetchesStarted == 2 && g_themeMode.runs("slow2"));
  appInvalidate();   // unrelated save or Home
  frames(4000);
  CHECK(g_themeMode.runs("slow2"));
  frames(1000);
  CHECK(g_themeMode.runs("slow1") && fetchesStarted == 2);
  r.ids = "slow2,slow1";
  appInvalidate();
  frames(39000);
  CHECK(fetchesStarted == 2);
  frames(15000);
  CHECK(fetchesStarted == 4);
}

static void testRotationCancelledFetch() {
  auto manifest = dataManifest("weather", 0, 1);
  manifest.replace(manifest.find("interval\":10"), 12, "interval\":600");
  LittleFS.files["/themes/weather.stheme"] = wrapPackage(manifest);
  dataDevice("weather");
  auto& r = cfg.themeRotation;
  r.ids = "weather,light";
  r.seconds = 30;
  r.enabled = r.sync = true;
  appInvalidate();
  localSeconds = 29;
  frames(100);
  CHECK(fetchesStarted == 1);
  localSeconds = 30;  // switch before take() can collect the result
  frames(30000);
  localSeconds = 60;
  frames(29900);
  CHECK(g_themeMode.runs("weather") && fetchesStarted == 1);
  frames(300);
  CHECK(fetchesStarted == 2);
  localSeconds = 90;
  frames(30000);
  localSeconds = 120;
  frames(100000);
  CHECK(fetchesStarted == 2);  // the completed retry earned the full interval
  localSeconds = -1;
}

static void testRotationReload() {
  reset(MODE_THEME, Light);
  auto& r = cfg.themeRotation;
  r.ids = "heavy,light";
  r.enabled = true;
  r.seconds = 10;
  appInvalidate();
  frames(20000);
  CHECK(g_themeMode.runs(Light));
  noRoomFor(Heavy);
  frames(400);
  CHECK(lastText() == Waiting);
  plenty();
  frames(4000);
  CHECK(!g_themeMode.runs(Light) && !g_themeMode.runs(Heavy));
  frames(1000);
  CHECK(g_themeMode.runs(Heavy) && saves == 0);
}

static void testRotationPersistentRefusal() {
  reset(MODE_THEME, Light);
  auto& r = cfg.themeRotation;
  r.ids = "heavy,light";
  r.enabled = true;
  r.seconds = 10;
  appInvalidate();
  frames(20000);
  noRoomFor(Heavy);
  frames(14900);
  CHECK(lastText() == Waiting);
  frames(600);
  CHECK(g_themeMode.runs(Light) && saves == 0);
  plenty();
  frames(10000);
  CHECK(g_themeMode.runs(Heavy) && saves == 0);
}

static void testRotation() {
  install(Other, 1, 4);
  reset(MODE_CAROUSEL, Light);
  cfg.carouselTheme = true;
  auto& r = cfg.themeRotation;
  JsonDocument doc;
  auto o = doc.to<JsonObject>();
  o["ids"] = "other,missing,light";
  o["enabled"] = true;
  o["seconds"] = 10;
  r.read(o);
  CHECK(r.enabled && r.seconds == 10 && r.includes(Light));
  CHECK(!r.includes("oth") && ThemeRotation::count("one,one") < 0);
  CHECK(ThemeRotation::count("one,../bad") < 0 && ThemeRotation::count("one,") < 0);
  JsonDocument saved;
  r.write(saved.to<JsonObject>());
  ThemeRotation copy;
  copy.read(saved.as<JsonObjectConst>());
  CHECK(copy.ids == r.ids && copy.seconds == r.seconds && copy.enabled);
  appInvalidate();
  g_millis = UINT32_MAX-2000;
  frames(5100);
  CHECK(g_themeMode.runs(Other));
  g_millis += 60000; // another page or notification
  g_themeMode.wake(cfg);
  frames(5000);
  CHECK(g_themeMode.runs(Other));
  frames(200);
  CHECK(g_themeMode.runs(Light) && lastText() == "Theme file not found");
  frames(10000);
  CHECK(g_themeMode.runs(Other) && saves == 0 && cfg.themeId == Light);
  r.ids = "heavy,light";
  appInvalidate();
  noRoomFor(Heavy);
  frames(100);
  plenty();
  frames(100);
  CHECK(g_themeMode.runs(Light) && saves == 0 && cfg.carouselTheme);
  r.ids = "gone,missing";
  appInvalidate();
  frames(500);
  CHECK(lastText() == "No playable themes");
  install("gone", 1, 4);
  frames(31000);
  CHECK(g_themeMode.runs("gone"));
  r.enabled = false;
  appInvalidate();
  frames(100);
  CHECK(g_themeMode.runs(Light) && saves == 0);
}

static void testClockAlignedRotation() {
  install(Other, 1, 4);
  reset(MODE_THEME, Light);
  auto& r = cfg.themeRotation;
  CHECK(!r.sync);
  r.ids = "light,other";
  r.seconds = 30;
  r.enabled = r.sync = true;
  JsonDocument doc;
  r.write(doc.to<JsonObject>());
  ThemeRotation copy;
  copy.read(doc.as<JsonObjectConst>());
  CHECK(copy.enabled && copy.sync && copy.seconds == 30);
  appInvalidate();
  frames(100);
  CHECK(g_themeMode.runs(Light));
  frames(30000);  // no wall clock yet
  CHECK(g_themeMode.runs(Other));
  localSeconds = 29;
  frames(100);
  CHECK(g_themeMode.runs(Other));
  localSeconds = 30;
  frames(500);
  CHECK(g_themeMode.runs(Light));
  localSeconds = 59;
  frames(100);
  CHECK(g_themeMode.runs(Light));
  localSeconds = 61;  // missed the exact second
  frames(100);
  CHECK(g_themeMode.runs(Other));
  g_themeMode.wake(cfg);
  localSeconds = 184;
  frames(100);
  CHECK(g_themeMode.runs(Light));
  r.seconds = 60;
  appInvalidate();
  localSeconds = 86369;
  frames(100);
  localSeconds = 86399;
  frames(100);
  CHECK(g_themeMode.runs(Light));
  localSeconds = 0;
  frames(100);
  CHECK(g_themeMode.runs(Other));
  localSeconds = 30;
  frames(100);
  CHECK(g_themeMode.runs(Other));
  localSeconds = 60;
  frames(100);
  CHECK(g_themeMode.runs(Light) && saves == 0);
  localSeconds = -1;
}

static void testRotationReleasesPreviousTheme() {
  install(Other, 1, 4);
  reset(MODE_THEME, Light);
  cfg.themeRotation.ids = "light,other";
  cfg.themeRotation.enabled = true;
  cfg.themeRotation.seconds = 10;
  appInvalidate();
  frames(100);
  CHECK(g_themeMode.runs(Light));
  // Warm up both packages, then compare live allocations at the same point in each cycle.
  frames(10000);
  CHECK(g_themeMode.runs(Other));
  frames(10000);
  CHECK(g_themeMode.runs(Light));
  const long before = g_live;
  for (int i = 0; i < 100; ++i) {
    frames(10000);
    CHECK(g_themeMode.runs(Other));
    frames(10000);
    CHECK(g_themeMode.runs(Light));
    CHECK_EQUAL(g_live, before);
  }
  CHECK(saves == 0);
}

#include "test_mode_flow_location.h"

static void testRotationUsesEachThemesLocationConsent() {
  LittleFS.files["/themes/loc.stheme"] = makeDataPackage("loc", WeatherUrl, true);
  LittleFS.files["/themes/loc2.stheme"] = makeDataPackage("loc2", WeatherUrl, true);
  startOnline("loc", 51.5f, 10.25f);
  cfg.themeRotation.ids = "loc2,loc";
  cfg.themeRotation.enabled = true;
  cfg.themeRotation.seconds = 10;
  appInvalidate();
  frames(500);
  CHECK(g_themeMode.runs("loc2") && fetchedUrls.empty() && allNotes(4));
  frames(10000);
  CHECK(g_themeMode.runs("loc") && fetchedUrls.size() == 1);
  notedOutcomes.clear();
  frames(10000);
  CHECK(g_themeMode.runs("loc2") && fetchedUrls.size() == 1 && allNotes(4));
  WiFi.up = false;
}

int main() {
  install(Heavy, 32, 128);
  install(Light, 1, 5);
  LittleFS.files[std::string("/themes/") + DataTheme + ".stheme"] = wrapPackage(dataManifest(DataTheme, 0));
  LittleFS.files[std::string("/themes/") + DataTheme2 + ".stheme"] = wrapPackage(dataManifest(DataTheme2, 0));
  LittleFS.files[std::string("/themes/") + DataTheme1 + ".stheme"] = wrapPackage(dataManifest(DataTheme1, 0, 2, 1));
  LittleFS.files[std::string("/themes/") + BigDataTheme + ".stheme"] = wrapPackage(dataManifest(BigDataTheme, Padding));
  LittleFS.files[std::string("/themes/") + ScrollTheme + ".stheme"] = wrapPackage(scrollManifest(ScrollTheme));
  LittleFS.files[std::string("/themes/") + LongTheme + ".stheme"] = wrapPackage(scrollManifest(LongTheme, false));
  CHECK(bytesFor(Heavy) + WifiReserveFreeHeap - 1 >= ThemeMode::ParseFreeHeap);   // a load starts, then is refused
  CHECK(bytesFor(Light) + WifiReserveFreeHeap < 60000);
  CHECK(bytesFor(DataTheme) > 0 && bytesFor(DataTheme2) > 0 && bytesFor(ScrollTheme) > 0);   // they parse
  CHECK(bytesFor(BigDataTheme) + WifiReserveFreeHeap - 1 >= ThemeMode::ParseFreeHeap);   // a load starts, then is refused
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
  testAFetchedValueReachesTheScreen();
  testAChangedValueDrawsAgain();
  testTheSameValuesDrawNothing();
  testAnIdenticalFetchDoesNotRestartAScroll();
  testTheAgesChangeTheScreenOncePerMinute();
  testAFailedFetchChangesNothing();
  testAReloadDrawsTheKeptValuesInItsFirstFrame();
  testAThemeSwitchStartsTheNextThemeWithNoValues();
  testAFinalRefusalStartsTheNextLoadWithNoValues();
  testARefusalThatWaitsKeepsTheValues();
  testTheMarginWatchRestartsAtTheFirstValues();
  testTheMarginWatchRestartsOnlyAtTheFirstValues();
  testValuesHeldOnce();
  testValuesHeldExactly();
  testTheBlockIsGivenBackByASwitch();
  testTheBlockIsGivenBackByARefusal();
  testTheBlockIsGivenBackAtTheRefusal();
  testAnIdenticalFetchAllocatesNothingMore();
  testTheWifiStateReachesTheTheme();
  testTheBlockIsGivenBackWhenTheThemeLeavesTheScreen();
  testAFailedFetchMakesNoBlock();
  testAChangedPackageStartsWithNoValues();
  testRotationInput();
  testRotationDeadlines();
  testRotationCancelledFetch();
  testRotationReload();
  testRotationPersistentRefusal();
  testRotation();
  testClockAlignedRotation();
  testRotationReleasesPreviousTheme();
  testRotationUsesEachThemesLocationConsent();
  testALocationSourceFetchesTheFilledUrl();
  testAChangedLocationIsUsedByTheNextFetch();
  testNoLocationMakesNoRequest();
  testAPlainSourceIsNeverFilled();
  testALocationFetchRefusedByTheClientIsNotNoted();
  testARefusedSourceIsAskedAgainOnTheBackoffNotInATightLoop();
  testNoConsentMakesNoRequest();
  testNoConsentIsSaidBeforeNoLocation();
  testTheConsentOfAnotherThemeIsNotThisThemes();
  testRevokedWhileRunningSkipsTheNextFetch();
  testTheLoadedThemeDecides();
  testAReinstallAsksAgain();
  testAnotherInstallKeepsTheSwitch();
  testADeleteClearsTheSwitch();
  testAPlainThemeIsUnaffectedByTheConsent();
  testATickIsFetchedWithinSeconds();
  testTwoLocationSourcesAreFetchedOneAfterTheOther();
  testALocationIsFetchedWithinSeconds();
  testOneZeroCoordinateIsALocation();
  testTheSavedLocationIsNotRounded();
  testASkippedSourceKeepsItsValuesAndItsAge();
  testAPlainSourceIsNotHeldUpBySkippedOneFirst();
  testAPlainSourceIsNotHeldUpBySkippedOneSecond();
  testAPlainSourceKeepsItsScheduleAfterTheTick();
  testAFailureAfterATickKeepsItsSteps();
  testASkipIsNoFailureAndKeepsTheCount();
  testATickLoopDoesNotHammerAServerThatIsDown();
  testATickLoopAtTheDueMomentMakesOneRequest();
  testASuccessKeepsItsIntervalAfterUntickAndTick();
  testASuccessOffAcrossItsDueMomentIsFetchedAtTheTick();
  testTheWrapOfMillisKeepsTheseRules();
  testASkippedSourceAllocatesNothingPerLook();
  testTheStatusWordWithASkippedAndAPlainSource();
  testALocationSourceAsksTheGateForTheRoomOfTheFill();
  testAPlainSourceAsksNoRoom();
  testASkippedSourceAsksNoRoom();
  testNoRoomForTheFillRefusesTheFetchAndBuildsNoUrl();
  testTheRoomCoversThePeakOfTheFill();
  testAnUrlThatCannotBeFilledIsAFailedFetch();
  testASkippedSourceKeepsTheValuesOnTheScreenAndAllocatesNothing();
  testTheFirstValuesAfterTheTickAreOneExactBlock();
  testTheKeptValuesOfASkippedSourceAreOnTheFirstFrameOfAReload();
  testTheBlockIsGivenBackWhenASkippedThemeIsSwitched();
  if (failures) {
    std::printf("mode flow tests: %d failure(s)\n", failures);
    return 1;
  }
  std::printf("mode flow tests passed\n");
  return 0;
}
