// The theme web handlers of src/features/theme/ThemeWeb.cpp (install, select, the list, the grant), driven on the host
// through the routes they register, on a made-up web server, file system and heap (tests/theme/webshim): the
// handlers are the firmware's own, the heap is the two numbers the test sets in ESP.freeHeap and ESP.maxBlock.
// Include it once in a test that links ThemeWeb.cpp, ThemeMode.cpp, ThemePackage.cpp and ThemeEngine.cpp (the
// line in tests/theme/run.sh for test_install_scope.cpp has the flags; this one needs no memory wrappers).
//
// What a test sees: the reply (code and body), the files, the settings, and how often the handlers asked for
// a save of the settings, a re-apply of the clock and a redraw (the three things a change of the selection
// does); and how often each file was read (webshim/LittleFS.h).
#pragma once
#include "ThemeMode.h"
#include "ThemeWeb.h"
#include "Clock.h"
#include "Gfx.h"
#include "Platform.h"
#include "ThemeDataClient.h"
#include "WifiReserve.h"
#include <Arduino_GFX_Library.h>
#include <ArduinoJson.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <new>
#include <string>
#include <vector>

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)
#define CHECKF(cond, ...) do { if (!(cond)) { std::printf("FAIL %s:%d  %s: ", __FILE__, __LINE__, #cond); std::printf(__VA_ARGS__); std::printf("\n"); failures++; } } while (0)

// ---- what the firmware code stands on (as in test_install_scope.cpp) ---------
int g_heapPause = 0;   // the stand-in file system counts it (webshim/LittleFS.h); nothing is counted here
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
bool startThemeDataFetch(const std::shared_ptr<smalltv::DataFetch>&) { return false; }
void themeFetchNote(int) {}
bool themeFetchRoom(uint32_t) { return true; }
size_t settingsStoredSize() { return 0; }
static Settings cfg;
// What a change of the selection does, counted (the handlers must do none of it for a refusal).
static int saves = 0, reapplies = 0, redraws = 0;
bool saveSettings(const Settings&) { ++saves; return true; }
void clockReapply(const Settings&) { ++reapplies; }
void appInvalidate() { ++redraws; g_themeMode.invalidate(cfg); }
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

// ---- driving the routes ------------------------------------------------------
static bool yes() { return true; }
static ESP8266WebServer web;
static Settings settings;

struct Reply {
  int code = 0;
  std::string body;
  int sends = 0;   // how many replies the handler gave
};
static Reply lastReply;
static void watchReplies() {
  lastReply = Reply();
  web.onSend = [](int code, const std::string& body) {
    lastReply.code = code;
    lastReply.body = body;
    ++lastReply.sends;
  };
}

// The heap the handlers see.
static void setHeap(uint32_t freeHeap, uint32_t largestBlock) {
  ESP.freeHeap = freeHeap;
  ESP.maxBlock = largestBlock;
}
static void roomyHeap() { setHeap(60000, 30000); }

// One install of `pkg`: the upload stream (start, 1 KB pieces, end), then the handler that runs once the body is
// in. The heap stays as the test set it (the stand-in server's own buffers cost none). `beforeEnd`, if given, runs
// after the last piece and before that handler.
static Reply install(const std::string& pkg, const char* filename = "test.stheme", const std::function<void()>& beforeEnd = nullptr) {
  watchReplies();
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
  if (beforeEnd) beforeEnd();
  finish();
  web.onSend = nullptr;
  return lastReply;
}
// POST /api/themes/select with {"id": id}.
static Reply select(const std::string& id) {
  watchReplies();
  web.args["plain"] = "{\"id\":\"" + id + "\"}";
  web.done["/api/themes/select"]();
  web.args.clear();
  web.onSend = nullptr;
  return lastReply;
}
// A spec 2 package with one data source that sends the device location to `host` (made up), its one text layer
// showing the source.
__attribute__((unused)) static std::string makeLocationPackage(const std::string& id, const std::string& host = "wx.example") {
  std::string m = "{\"spec\":2,\"theme\":{\"id\":\"" + id + "\",\"name\":\"Name Q\",\"author\":\"Author Q\",\"version\":\"7.3.1\"},"
                  "\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"},"
                  "\"data\":[{\"id\":\"s0\",\"url\":\"http://" + host + "/f?q={lat}\",\"interval\":300,\"location\":true,"
                  "\"fields\":[{\"id\":\"p\",\"path\":\"p\"}]}],"
                  "\"layers\":[{\"id\":\"t00\",\"type\":\"text\",\"x\":8,\"y\":8,\"anchor\":\"top-left\",\"value\":\"{s0.p}\",\"size\":16,\"color\":\"#101010\"}]}";
  std::string out = "STH1";
  put16(out, 1);
  put16(out, 0);
  const std::string path = "theme.json";
  put16(out, unsigned(path.size()));
  put32(out, unsigned(m.size()));
  return out + path + m;
}
// POST /api/themes/location with {"id": id, "allow": allow}, and `"hosts"` if given (what a grant must carry).
__attribute__((unused)) static Reply location(const std::string& id, bool allow, const char* hosts = nullptr) {
  watchReplies();
  web.args["plain"] = "{\"id\":\"" + id + "\",\"allow\":" + (allow ? "true" : "false") + (hosts ? std::string(",\"hosts\":\"") + hosts + "\"" : "") + "}";
  web.done["/api/themes/location"]();
  web.args.clear();
  web.onSend = nullptr;
  return lastReply;
}
// GET /api/themes: the reply, and what the handler wrote to the client as the body of a 200.
static std::string listBody;
__attribute__((unused)) static Reply list() {
  watchReplies();
  listBody.clear();
  clientBody() = &listBody;
  web.done["/api/themes"]();
  clientBody() = nullptr;
  web.onSend = nullptr;
  return lastReply;
}

__attribute__((unused)) static int reads(const std::string& path) {
  auto it = fsReadCount().find(path);
  return it == fsReadCount().end() ? 0 : it->second;
}
__attribute__((unused)) static int readsOfAnyPackage() {
  int n = 0;
  for (const auto& r : fsReadCount()) if (r.first.size() > 7 && r.first.compare(r.first.size() - 7, 7, ".stheme") == 0) n += r.second;
  return n;
}

// A device with nothing installed, a roomy heap, and the settings as a fresh one has them.
static void freshDevice() {
  LittleFS.files.clear();
  LittleFS.onCall = nullptr;
  LittleFS.failOpenRead.clear();
  fsReadCount().clear();
  fsReadFault() = nullptr;
  roomyHeap();
  settings = Settings();
  cfg = Settings();
  saves = reapplies = redraws = 0;
  g_themeMode.~ThemeMode();
  new (&g_themeMode) ThemeMode();
}
static void startDriving() {
  themeWebBegin(web, settings, yes, yes, yes, yes);
  CHECK(web.done.count("/api/themes/install") == 1 && web.onUpload.count("/api/themes/install") == 1);
  CHECK(web.done.count("/api/themes/select") == 1 && web.done.count("/api/themes") == 1);
  CHECK(web.done.count("/api/themes/location") == 1);
}
