// The theme install (finishUpload() in src/features/theme/ThemeWeb.cpp) on the
// host: the firmware's own handlers, driven through the routes they register,
// on a made-up web server and file system (tests/theme/webshim). The question
// is when the theme that the validation parses is freed. It was alive until the
// handler returned, so it was still allocated while the staging file was
// renamed, the index was written and the 201 came back (issue #205, item 5).
// selectTheme() already ends its block before the reply.
//
// Heap is counted the way test_memory.cpp counts it (the malloc family and
// operator new are wrapped), in host bytes: the same code and the same
// package, so the same count before and after, which is what is compared.
//
// Build (tests/theme/run.sh has the same line; -m32 so a size is the device's):
// c++ -m32 -malign-double -std=c++11 -Wall -Wextra -Werror -Wno-unused-parameter -g -DSMALLTV_ESP8266
//   -DSMALLTV_FAMILY_ESP8266 -DWITH_RAIN=0 -DARDUINOJSON_USE_DOUBLE=0 -DARDUINOJSON_ENABLE_ARDUINO_STRING=1
//   -include tests/fuzz/shim/progmem.h -Itests/theme/webshim -Itests/theme/modeshim -Itests/fuzz/shim -Isrc
//   -Isrc/features/theme -I<ArduinoJson> -Wl,--wrap=malloc,--wrap=free,--wrap=realloc
//   tests/theme/test_install_scope.cpp src/features/theme/ThemeWeb.cpp src/features/theme/ThemeMode.cpp
//   src/features/theme/ThemePackage.cpp src/features/theme/ThemeEngine.cpp
#include "ThemeMode.h"
#include "ThemeWeb.h"
#include "Clock.h"
#include "Gfx.h"
#include "Platform.h"
#include "ThemeDataClient.h"
#include "ThemeFootprint.h"
#include "WifiReserve.h"
#include <Arduino_GFX_Library.h>
#include <ArduinoJson.h>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <malloc.h>
#include <map>
#include <new>
#include <string>
#include <vector>

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)
#define CHECKF(cond, ...) do { if (!(cond)) { std::printf("FAIL %s:%d  %s: ", __FILE__, __LINE__, #cond); std::printf(__VA_ARGS__); std::printf("\n"); failures++; } } while (0)

// ---- the heap ---------------------------------------------------------------
// Live bytes of the blocks handed out by the wrapped malloc family. A table of
// the pointers (no allocation of its own) keeps a block the wrapper did not
// hand out from being subtracted.
static long live = 0;
int g_heapPause = 0;   // above 0: the stand-in file system's own allocations (webshim/LittleFS.h)
static const size_t Slots = 1 << 17;
static void* const Freed = reinterpret_cast<void*>(1);
static struct { void* p; size_t n; } slots[Slots];
static size_t slotOf(void* p) { return (reinterpret_cast<size_t>(p) >> 3) * 2654435761u & (Slots - 1); }
static void* track(void* p) {
  if (!p || g_heapPause) return p;
  size_t i = slotOf(p);
  while (slots[i].p && slots[i].p != Freed && slots[i].p != p) i = (i + 1) & (Slots - 1);
  slots[i].p = p;
  slots[i].n = malloc_usable_size(p);
  live += long(slots[i].n);
  return p;
}
static void untrack(void* p) {
  if (!p) return;
  for (size_t i = slotOf(p), t = 0; slots[i].p && t < Slots; i = (i + 1) & (Slots - 1), ++t)
    if (slots[i].p == p) {
      live -= long(slots[i].n);
      slots[i].p = Freed;
      return;
    }
}
extern "C" {
void* __real_malloc(size_t);
void* __real_realloc(void*, size_t);
void __real_free(void*);
void* __wrap_malloc(size_t n) { return track(__real_malloc(n)); }
void __wrap_free(void* p) { untrack(p); __real_free(p); }
void* __wrap_realloc(void* p, size_t n) {
  untrack(p);
  return track(__real_realloc(p, n));
}
}
void* operator new(size_t n) {
  void* p = __wrap_malloc(n);
  if (!p) throw std::bad_alloc();
  return p;
}
void operator delete(void* p) noexcept { __wrap_free(p); }
void operator delete(void* p, size_t) noexcept { __wrap_free(p); }

// ---- what the firmware code stands on (as in test_mode_flow.cpp) ------------
uint32_t g_millis = 1000;
WiFiClass WiFi;
MDNSClass MDNS;
UpdateClass Update;
EspClass ESP;
FSClass LittleFS;
static Arduino_GFX g_gfx;
uint16_t gfxTint(uint16_t rgb565) { return rgb565; }
Arduino_GFX* gfxDev() { return &g_gfx; }
void gfxMessage(const char*, const char*, uint16_t) {}
bool clockNow(struct tm&) { return false; }
void clockReapply(const Settings&) {}
bool startThemeDataFetch(const std::shared_ptr<smalltv::DataFetch>&) { return false; }
void themeFetchNote(int) {}   // ThemeMode::refreshData tells the status how a fetch ended
bool themeFetchRoom(uint32_t) { return true; }   // ... and asks the heap gate for the room of a filled URL
size_t settingsStoredSize() { return 0; }
bool saveSettings(const Settings&) { return true; }
static Settings cfg;
void appInvalidate() { g_themeMode.invalidate(cfg); }
void appThemeRefused(smalltv::PassedTheme&, bool, uint8_t, const String&, const String&) {}
void appThemeAccepted() {}

// ---- packages ---------------------------------------------------------------
static void put16(std::string& s, unsigned v) { s += char(v & 255); s += char(v >> 8 & 255); }
static void put32(std::string& s, unsigned v) { put16(s, v & 0xffff); put16(s, v >> 16); }
// A package of `layers` text layers of `chars` characters (the shape of tools/make_oom_theme.py).
static std::string makePackage(const std::string& id, int layers, int chars) {
  std::string m = "{\"spec\":1,\"theme\":{\"id\":\"" + id + "\",\"name\":\"Name Q\",\"author\":\"Author Q\",\"version\":\"7.3.1\"},"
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
static std::string readFile(const char* path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// ---- driving the routes ------------------------------------------------------
static bool yes() { return true; }
static ESP8266WebServer web;
static Settings settings;

struct Seen {
  bool renamed = false, indexed = false, replied = false;
  long atRename = 0, atIndex = 0, atReply = 0;   // live bytes at the first rename / index write / reply
  int code = 0;
  std::string body;
  long before = 0;   // live bytes when the handler is entered
};

// What the validation's theme costs while it is alive: the same package loaded
// by Package::load() into a Theme, counted as the handler's own block does.
static long themeBytes(const std::string& pkg) {
  LittleFS.files["/measure.stheme"] = pkg;
  long bytes = 0;
  {
    const long start = live;
    smalltv::Theme theme;
    std::string error;
    ThemeFile file;
    file.open("/measure.stheme");
    smalltv::Package package(file);
    const bool ok = package.load(theme, error);
    // The theme and what the loader still holds, as at the end of the handler's block.
    bytes = live - start;
    CHECK(ok);
  }
  LittleFS.files.erase("/measure.stheme");
  return bytes;
}

// What reply() itself holds when it hands the answer to the server: its JSON
// document and the text of the answer (ThemeWeb.cpp, reply()). The hook at the
// reply sees that too, so it is taken off.
static long replyBytes(const char* key, const char* message) {
  const long start = live;
  JsonDocument doc;
  doc[key] = String(message);
  String json;
  serializeJson(doc, json);
  return live - start;
}

// One install of `pkg`: the upload stream (start, 1 KB pieces, end), then the
// handler that runs once the body is in. `seen` is filled by the hooks.
static Seen install(const std::string& pkg, const char* filename = "test.stheme") {
  Seen seen;
  LittleFS.onCall = [&seen](const char* op, const std::string& path) {
    if (!std::strcmp(op, "rename") && path == "/themes/.upload" && !seen.renamed) { seen.renamed = true; seen.atRename = live; }
    if (!std::strcmp(op, "open-w") && path == "/themes/.index.new" && !seen.indexed) { seen.indexed = true; seen.atIndex = live; }
  };
  web.onSend = [&seen](int code, const std::string& body) {
    if (!seen.replied) { seen.replied = true; seen.atReply = live; }
    seen.code = code;
    seen.body = body;
  };
  auto receive = web.onUpload["/api/themes/install"];
  auto finish = web.done["/api/themes/install"];
  web.up.status = UPLOAD_FILE_START;
  web.up.filename = filename;
  web.up.totalSize = pkg.size();
  receive();
  web.up.status = UPLOAD_FILE_WRITE;
  for (size_t at = 0; at < pkg.size(); at += HTTP_UPLOAD_BUFLEN) {
    web.up.currentSize = std::min<size_t>(HTTP_UPLOAD_BUFLEN, pkg.size() - at);
    std::memcpy(web.up.buf, pkg.data() + at, web.up.currentSize);
    receive();
  }
  web.up.status = UPLOAD_FILE_END;
  web.up.currentSize = 0;
  receive();
  seen.before = live;
  finish();
  LittleFS.onCall = nullptr;
  web.onSend = nullptr;
  return seen;
}

static std::string jsonId(const std::string& body) {   // the id of {"id":"..."}
  const std::string key = "{\"id\":\"";
  if (body.compare(0, key.size(), key) != 0 || body.back() != '}') return "<not an id reply: " + body + ">";
  return body.substr(key.size(), body.size() - key.size() - 2);
}

static void freshDevice() {
  LittleFS.files.clear();
  LittleFS.onCall = nullptr;
  ESP.freeHeap = 60000;
  ESP.maxBlock = 30000;
}

// The two packages whose sizes the issue names: 32 plain text layers, and the
// bundled Pixel Room.
struct Case { const char* label; std::string pkg; const char* id; };

static void testInstall(const Case& c) {
  freshDevice();
  const long theme = themeBytes(c.pkg);
  const Seen s = install(c.pkg);
  const long dRename = s.atRename - s.before, dIndex = s.atIndex - s.before;
  const long dReply = s.atReply - s.before - replyBytes("id", c.id);   // without the reply's own document
  std::printf("%-12s theme %5ld B   live above the handler's start:  at the rename %5ld B   at the index %5ld B   at the reply %5ld B\n",
              c.label, theme, dRename, dIndex, dReply);
  CHECKF(s.code == 201, "%s: the install answered %d: %s", c.label, s.code, s.body.c_str());
  CHECK(s.renamed && s.indexed && s.replied);
  CHECKF(theme > 600, "%s: the theme counts only %ld B", c.label, theme);
  // The theme the validation parsed is freed before each of the three steps:
  // what is still held there is a few small strings, not the theme.
  CHECKF(dRename < theme / 2, "%s: %ld B live at the rename, the theme is %ld B", c.label, dRename, theme);
  CHECKF(dIndex < theme / 2, "%s: %ld B live at the index write, the theme is %ld B", c.label, dIndex, theme);
  CHECKF(dReply < theme / 2, "%s: %ld B live at the reply, the theme is %ld B", c.label, dReply, theme);
  // And the install itself is whole: the id in the reply, the file, the index line.
  CHECKF(jsonId(s.body) == c.id, "%s: reply %s", c.label, s.body.c_str());
  CHECK(LittleFS.files.count(std::string("/themes/") + c.id + ".stheme") == 1);
  CHECK(LittleFS.files[std::string("/themes/") + c.id + ".stheme"] == c.pkg);
  CHECK(LittleFS.files.count("/themes/.upload") == 0);
  CHECK(LittleFS.files.count("/themes/.index.new") == 0);
  const std::string index = LittleFS.files["/themes/.index"];
  CHECKF(index.find(c.id) != std::string::npos, "%s: the index has no line for the theme: [%s]", c.label, index.c_str());
}

// The index line carries the fields of the theme, not only its id: a theme
// whose name, author and version are known only inside the block.
static void testIndexFields() {
  freshDevice();
  const std::string pkg = makePackage("fields-01", 3, 10);
  const Seen s = install(pkg);
  CHECK(s.code == 201);
  const std::string index = LittleFS.files["/themes/.index"];
  // One line, each field with its own value (the package's size is what was stored).
  CHECKF(index.find("\"id\":\"fields-01\"") != std::string::npos, "the index line: [%s]", index.c_str());
  CHECKF(index.find("\"name\":\"Name Q\"") != std::string::npos, "the index line: [%s]", index.c_str());
  CHECKF(index.find("\"author\":\"Author Q\"") != std::string::npos, "the index line: [%s]", index.c_str());
  CHECKF(index.find("\"version\":\"7.3.1\"") != std::string::npos, "the index line: [%s]", index.c_str());
  CHECKF(index.find("\"bytes\":" + std::to_string(pkg.size()) + ",") != std::string::npos, "the index line: [%s]", index.c_str());
  CHECK(std::count(index.begin(), index.end(), '\n') == 1);
}

// A second install adds its line and keeps the first one's.
static void testTwoThemes() {
  freshDevice();
  CHECK(install(makePackage("first-01", 2, 8)).code == 201);
  CHECK(install(makePackage("second-01", 2, 8)).code == 201);
  const std::string index = LittleFS.files["/themes/.index"];
  CHECK(index.find("\"id\":\"first-01\"") != std::string::npos && index.find("\"id\":\"second-01\"") != std::string::npos);
  CHECK(std::count(index.begin(), index.end(), '\n') == 2);
}

// Installing a theme lets that theme try again after a refusal, and no other
// (ThemeMode::forgetRefusal(id) is called with the id the validation read).
static void testRefusalForgotten() {
  freshDevice();
  const std::string heavy = makePackage("heavy-01", 32, 65);
  LittleFS.files["/themes/heavy-01.stheme"] = heavy;
  cfg = Settings();
  cfg.mode = MODE_THEME;
  cfg.themeId = "heavy-01";
  g_themeMode.~ThemeMode();
  new (&g_themeMode) ThemeMode();
  g_millis += 1000000;
  ESP.freeHeap = 60000;
  ESP.maxBlock = 30000;
  g_themeMode.begin(cfg);
  // The heap is one byte short of what the theme needs beside the Wi-Fi reserve.
  smalltv::Theme theme;
  std::string error;
  {
    ThemeFile file;
    file.open("/themes/heavy-01.stheme");
    smalltv::Package package(file);
    CHECK(package.load(theme, error));
  }
  ESP.freeHeap = uint32_t(smalltv::engineBytes(theme)) + WifiReserveFreeHeap - 1;
  ESP.maxBlock = 20000;
  for (unsigned t = 0; t < 500; t += 100) {
    g_millis += 100;
    g_themeMode.applyRefusal(cfg);
    g_themeMode.service(cfg);
  }
  const String refused = g_themeMode.refusal();
  CHECKF(refused.length() > 0, "the theme was not refused for memory (refusal [%s], error [%s])", refused.c_str(), g_themeMode.error().c_str());
  // Another theme's install leaves the refusal alone.
  ESP.freeHeap = 60000;
  ESP.maxBlock = 30000;
  CHECK(install(makePackage("other-01", 2, 8)).code == 201);
  CHECK(g_themeMode.refusal() == refused);
  // The refused theme is removed and installed again: its refusal goes.
  LittleFS.files.erase("/themes/heavy-01.stheme");
  CHECK(install(heavy).code == 201);
  CHECKF(g_themeMode.refusal().length() == 0, "the refusal stays after the theme is installed again: [%s]", g_themeMode.refusal().c_str());
}

// The same id twice: the second answers 409, installs nothing, and the first stays.
static void testDuplicate(const Case& c) {
  freshDevice();
  const Seen first = install(c.pkg);
  CHECK(first.code == 201);
  const std::string before = LittleFS.files[std::string("/themes/") + c.id + ".stheme"];
  const long theme = themeBytes(c.pkg);
  const Seen s = install(c.pkg);
  CHECKF(s.code == 409, "%s: the second install answered %d", c.label, s.code);
  CHECK(s.body.find("already installed") != std::string::npos);
  CHECK(!s.renamed);
  CHECK(LittleFS.files[std::string("/themes/") + c.id + ".stheme"] == before);
  CHECK(LittleFS.files.count("/themes/.upload") == 0);
  const long d = s.atReply - s.before - replyBytes("error", "Theme ID already installed; remove it or use a new ID");
  std::printf("%-12s duplicate: 409, live above the handler's start at the reply %5ld B (theme %ld B)\n", c.label, d, theme);
  CHECKF(d < theme / 2, "%s: %ld B live at the 409, the theme is %ld B", c.label, d, theme);
}

// A package that does not validate: 400 with the loader's message, nothing installed.
static void testInvalid() {
  freshDevice();
  std::string bad = makePackage("bad-01", 2, 10);
  bad.replace(bad.find("\"spec\":1"), 8, "\"spec\":9");
  const Seen s = install(bad);
  CHECKF(s.code == 400, "an invalid package answered %d: %s", s.code, s.body.c_str());
  std::printf("invalid package: %d %s\n", s.code, s.body.c_str());
  CHECK(s.body.find("{\"error\":\"") == 0 && s.body.find("spec") != std::string::npos);   // the loader's own words, about the field that is wrong
  CHECK(!s.renamed && !s.indexed);
  CHECK(LittleFS.files.count("/themes/bad-01.stheme") == 0);
  CHECK(LittleFS.files.count("/themes/.upload") == 0);
}

// The staged file cannot be opened for the validation (validateStaged(): "Cannot
// read uploaded package"): 400 with that text, nothing written to the index, no
// file installed, the staging file gone, and what was installed before is as it
// was. The file system fails the one open of the staging file; the install
// after it works, so nothing is left behind that spoils the next one.
static void testCannotRead() {
  freshDevice();
  CHECK(install(makePackage("kept-01", 2, 8)).code == 201);
  const std::map<std::string, std::string> before = LittleFS.files;   // the installed theme and the index line
  const String refusalBefore = g_themeMode.refusal();
  LittleFS.failOpenRead = "/themes/.upload";
  const Seen s = install(makePackage("lost-01", 2, 8));
  std::printf("staged file cannot be opened: %d %s\n", s.code, s.body.c_str());
  CHECK(LittleFS.failOpenRead.empty());   // the failure was reached: the staging file was opened for reading
  CHECKF(s.code == 400, "the answer was %d: %s", s.code, s.body.c_str());
  CHECKF(s.body == "{\"error\":\"Cannot read uploaded package\"}", "the answer was: %s", s.body.c_str());
  CHECK(!s.renamed && !s.indexed);
  CHECK(LittleFS.files == before);   // no file added or changed, the staging file gone, the index as it was
  CHECK(LittleFS.files.count("/themes/lost-01.stheme") == 0);
  CHECK(LittleFS.files.count("/themes/.upload") == 0);
  CHECK(LittleFS.files.count("/themes/.index.new") == 0);
  CHECK(g_themeMode.refusal() == refusalBefore);
  // The next install is not affected.
  CHECK(install(makePackage("lost-01", 2, 8)).code == 201);
  CHECK(LittleFS.files.count("/themes/lost-01.stheme") == 1);
}

int main() {
  themeWebBegin(web, settings, yes, yes, yes, yes);
  CHECK(web.done.count("/api/themes/install") == 1 && web.onUpload.count("/api/themes/install") == 1);
  const Case cases[] = {
      {"32 layers", makePackage("plain-32", 32, 12), "plain-32"},
      {"Pixel Room", readFile("examples/themes/pixel-room.stheme"), "pixel-room"},
  };
  CHECK(!cases[1].pkg.empty());
  for (const Case& c : cases) testInstall(c);
  testIndexFields();
  testTwoThemes();
  for (const Case& c : cases) testDuplicate(c);
  testInvalid();
  testCannotRead();
  testRefusalForgotten();
  if (failures) { std::printf("test_install_scope: %d FAILED\n", failures); return 1; }
  std::printf("test_install_scope: all checks passed\n");
  return 0;
}
