// The routes of the consent for the device location, on the host: the firmware's own handlers in
// src/features/theme/ThemeWeb.cpp, driven through the routes they register, on a made-up web server and file
// system (tests/theme/webshim), as test_install_scope.cpp drives the install.
//
// What is checked here is what only the handlers do (the rules they call are in test_consent.cpp):
//   - POST /api/themes/location with "allow": true takes the hosts the page showed (`hosts`) and answers 409
//     when the package has other ones now (another tab reinstalled the ID with a new host);
//   - the same with "allow": false answers 500 when the index cannot be written, and the switch is off in RAM
//     all the same;
//   - a factory reset switches every consent off, in RAM and in the index that the next boot reads
//     (themeLocationConsentOff(), which handleFactory() in WebPortal.cpp calls);
//   - GET /api/themes does not trust an index line that has no list of hosts (3.18.0 and older write their lines with the
//     same revision and no hosts, and rewrite the index on every install and delete; 3.19.0 writes no list for a theme
//     without hosts): the package is read again once, the list shows its hosts, and the line is written with them.
//
// Build (tests/theme/run.sh has the same line):
// c++ -m32 -malign-double -std=c++11 -Wall -Wextra -Werror -Wno-unused-parameter -g -DSMALLTV_ESP8266
//   -DSMALLTV_FAMILY_ESP8266 -DWITH_RAIN=0 -DARDUINOJSON_USE_DOUBLE=0 -DARDUINOJSON_ENABLE_ARDUINO_STRING=1
//   -include tests/fuzz/shim/progmem.h -Itests/theme/webshim -Itests/theme/modeshim -Itests/fuzz/shim -Isrc
//   -Isrc/features/theme -I<ArduinoJson> tests/theme/test_location_route.cpp src/features/theme/ThemeWeb.cpp
//   src/features/theme/ThemeMode.cpp src/features/theme/ThemePackage.cpp src/features/theme/ThemeEngine.cpp
#include "ThemeCatalog.h"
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
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <new>
#include <string>
#include <vector>

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)
#define CHECKF(cond, ...) do { if (!(cond)) { std::printf("FAIL %s:%d  %s: ", __FILE__, __LINE__, #cond); std::printf(__VA_ARGS__); std::printf("\n"); failures++; } } while (0)

int g_heapPause = 0;   // the stand-in file system keeps its own allocations out of a heap count (webshim/LittleFS.h); not counted here

// ---- what the firmware code stands on (as in test_install_scope.cpp) -----------------------------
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
void themeFetchNote(int) {}
bool themeFetchRoom(uint32_t) { return true; }
size_t settingsStoredSize() { return 0; }
bool saveSettings(const Settings&) { return true; }
static Settings cfg;
void appInvalidate() { g_themeMode.invalidate(cfg); }
void appThemeRefused(smalltv::PassedTheme&, bool, uint8_t, const String&, const String&) {}
void appThemeAccepted() {}

// ---- packages -------------------------------------------------------------------------------------
static void put16(std::string& s, unsigned v) { s += char(v & 255); s += char(v >> 8 & 255); }
static void put32(std::string& s, unsigned v) { put16(s, v & 0xffff); put16(s, v >> 16); }
struct Src { std::string id, url; bool location; };
// A spec 2 theme with the given data sources; its one layer shows the first source.
static std::string package(const std::string& id, const std::vector<Src>& sources) {
  std::string m = "{\"spec\":2,\"theme\":{\"id\":\"" + id + "\",\"name\":\"Test\",\"author\":\"test\",\"version\":\"1\"},"
                  "\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"},\"data\":[";
  for (size_t i = 0; i < sources.size(); ++i) {
    const Src& s = sources[i];
    m += std::string(i ? "," : "") + "{\"id\":\"" + s.id + "\",\"url\":\"" + s.url + "\",\"interval\":300," +
         (s.location ? "\"location\":true," : "") + "\"fields\":[{\"id\":\"temp\",\"path\":\"t\"}]}";
  }
  m += "],\"layers\":[{\"id\":\"t00\",\"type\":\"text\",\"x\":8,\"y\":8,\"anchor\":\"top-left\",\"value\":\"{" + sources[0].id +
       ".temp}\",\"size\":16,\"color\":\"#101010\"}]}";
  std::string out = "STH1";
  put16(out, 1);
  put16(out, 0);
  const std::string path = "theme.json";
  put16(out, unsigned(path.size()));
  put32(out, unsigned(m.size()));
  return out + path + m;
}

// ---- driving the routes ---------------------------------------------------------------------------
static bool yes() { return true; }
static ESP8266WebServer web;
static Settings settings;
struct Answer { int code = 0; std::string body; };
static Answer post(const char* route, const std::string& json) {
  Answer a;
  web.args.clear();
  web.args["plain"] = json;
  web.onSend = [&a](int code, const std::string& body) { a.code = code; a.body = body; };
  web.done[route]();
  web.onSend = nullptr;
  return a;
}
static Answer location(const std::string& id, bool allow, const char* hosts = nullptr) {
  std::string json = "{\"id\":\"" + id + "\",\"allow\":" + (allow ? "true" : "false");
  if (hosts) json += std::string(",\"hosts\":\"") + hosts + "\"";
  return post("/api/themes/location", json + "}");
}

// The device after a boot: no switch in RAM, the routes registered again (themeWebBegin reads the index).
static void boot() {
  g_themeMode.~ThemeMode();
  new (&g_themeMode) ThemeMode();
  web.done.clear();
  themeWebBegin(web, settings, yes, yes, yes, yes);
}
static void freshDevice() {
  LittleFS.files.clear();
  LittleFS.onCall = nullptr;
  LittleFS.failOpenWrite.clear();
  ESP.freeHeap = 60000;
  ESP.maxBlock = 30000;
  boot();
}
// An installed theme with the index line the install writes for it (the switch off, or on).
static void install(const std::string& id, const std::vector<Src>& sources, bool consent) {
  const std::string pkg = package(id, sources);
  LittleFS.files["/themes/" + id + ".stheme"] = pkg;
  smalltv::InstalledTheme entry;
  entry.id = id;
  entry.name = "Test";
  entry.author = "test";
  entry.version = "1";
  entry.bytes = uint32_t(pkg.size());
  entry.valid = true;
  smalltv::Theme theme;
  std::string error;
  {
    ThemeFile file;
    file.open(("/themes/" + id + ".stheme").c_str());
    smalltv::Package package(file);
    CHECK(package.load(theme, error));
  }
  entry.hosts = smalltv::locationHosts(theme);
  entry.consent = consent;
  LittleFS.files["/themes/.index"] += smalltv::themeIndexLine(entry);
}
static const std::string& index() { return LittleFS.files["/themes/.index"]; }
// The index line of `id`, "" if none.
static std::string lineOf(const std::string& id) {
  const std::string key = "\"id\":\"" + id + "\"";
  const size_t at = index().find(key);
  if (at == std::string::npos) return "";
  const size_t from = index().rfind('\n', at);
  const size_t start = from == std::string::npos ? 0 : from + 1;
  return index().substr(start, index().find('\n', at) - start);
}
static bool lineHasSwitch(const std::string& id) { return lineOf(id).find("\"ok\":true") != std::string::npos; }

static const std::vector<Src> OneHost = {{"w", "http://a.example/f?q={lat}", true}};
static const std::vector<Src> OtherHost = {{"w", "http://b.example/f?q={lat}", true}};
static const std::vector<Src> TwoHosts = {{"w", "http://a.example/f?q={lat}", true}, {"x", "http://b.example/f?q={lon}", true}};
static const std::vector<Src> NoLocation = {{"w", "http://a.example/f", false}};

// ---- the grant takes the hosts the page showed ------------------------------------------------
static void testGrantWithTheHostsShown() {
  freshDevice();
  install("loc-01", OneHost, false);
  const Answer a = location("loc-01", true, "a.example");
  CHECKF(a.code == 200, "the grant answered %d: %s", a.code, a.body.c_str());
  CHECK(g_themeMode.locationConsent().allowed("loc-01"));
  CHECK(lineHasSwitch("loc-01"));
  // two hosts: the list as the page showed it, in the order of the sources
  install("loc-02", TwoHosts, false);
  const Answer two = location("loc-02", true, "a.example,b.example");
  CHECKF(two.code == 200, "the grant of two hosts answered %d: %s", two.code, two.body.c_str());
  CHECK(g_themeMode.locationConsent().allowed("loc-02") && lineHasSwitch("loc-02"));
}

// Another tab reinstalled the ID with another host while the list was open: the tick on the old page
// answers 409, and nothing is switched on.
static void testGrantForOtherHostsIs409() {
  freshDevice();
  install("loc-01", OneHost, false);
  LittleFS.files["/themes/loc-01.stheme"] = package("loc-01", OtherHost);   // the same ID, a new host (b.example)
  const std::string indexBefore = index();
  const Answer a = location("loc-01", true, "a.example");
  CHECKF(a.code == 409, "the grant for the old host answered %d: %s", a.code, a.body.c_str());
  CHECKF(a.body.find("host") != std::string::npos && a.body.find("{\"error\":") == 0, "the answer says what is wrong: %s", a.body.c_str());
  CHECK(!g_themeMode.locationConsent().allowed("loc-01"));
  CHECK(index() == indexBefore);   // not written
  // the page is told again and ticks with the new host: it goes through
  const Answer b = location("loc-01", true, "b.example");
  CHECKF(b.code == 200, "the grant for the new host answered %d: %s", b.code, b.body.c_str());
  CHECK(g_themeMode.locationConsent().allowed("loc-01"));
}

// Not the same list: another order, one host of two, a host more, a prefix, another case, an empty list.
static void testGrantForAnyOtherListIs409() {
  freshDevice();
  install("loc-02", TwoHosts, false);
  for (const char* shown : {"b.example,a.example", "a.example", "b.example", "a.example,b.example,c.example", "a.example,", "a.example,b.exampl",
                            "A.example,b.example", "a.example, b.example", "", "a.example,b.example,"}) {
    const Answer a = location("loc-02", true, shown);
    CHECKF(a.code == 409, "hosts [%s] answered %d: %s", shown, a.code, a.body.c_str());
    CHECKF(!g_themeMode.locationConsent().allowed("loc-02"), "hosts [%s] switched the location on", shown);
  }
  CHECK(!lineHasSwitch("loc-02"));
  CHECK(location("loc-02", true, "a.example,b.example").code == 200);
}

// A grant with no `hosts`, or one that is not a string, is a bad request (an old page cannot approve what it did not show).
static void testGrantNeedsHosts() {
  freshDevice();
  install("loc-01", OneHost, false);
  const Answer none = location("loc-01", true);
  CHECKF(none.code == 400, "no hosts answered %d: %s", none.code, none.body.c_str());
  CHECK(none.body.find("hosts") != std::string::npos);
  const Answer number = post("/api/themes/location", "{\"id\":\"loc-01\",\"allow\":true,\"hosts\":5}");
  CHECKF(number.code == 400, "hosts as a number answered %d: %s", number.code, number.body.c_str());
  const Answer list = post("/api/themes/location", "{\"id\":\"loc-01\",\"allow\":true,\"hosts\":[\"a.example\"]}");
  CHECKF(list.code == 400, "hosts as a list answered %d: %s", list.code, list.body.c_str());
  CHECK(!g_themeMode.locationConsent().allowed("loc-01"));
  CHECK(!lineHasSwitch("loc-01"));
}

// The theme with no location source has nothing to switch on, whatever hosts the page sends (the old answer).
static void testGrantForAThemeWithNoLocationIs400() {
  freshDevice();
  install("plain-01", NoLocation, false);
  const Answer a = location("plain-01", true, "");
  CHECKF(a.code == 400, "answered %d: %s", a.code, a.body.c_str());
  CHECK(a.body.find("does not use the device location") != std::string::npos);
  const Answer b = location("plain-01", true, "a.example");
  CHECKF(b.code == 400, "answered %d: %s", b.code, b.body.c_str());
  CHECK(!g_themeMode.locationConsent().allowed("plain-01"));
}

// What the grant answers when the package is not there, or is not what the page listed: nothing is switched on and
// the index is not written (the answers of the route as it was before the grant's stack was cut; the same on both).
static void testGrantForAPackageThatIsNotInstalledIs404() {
  freshDevice();
  install("loc-01", OneHost, false);
  const std::string indexBefore = index();
  const Answer a = location("nope-01", true, "a.example");
  CHECKF(a.code == 404 && a.body == "{\"error\":\"Theme not installed\"}", "answered %d: %s", a.code, a.body.c_str());
  CHECK(!g_themeMode.locationConsent().allowed("nope-01") && index() == indexBefore);
}
static void testGrantForAnInvalidPackageIs400() {
  freshDevice();
  install("loc-01", OneHost, false);
  const std::string whole = LittleFS.files["/themes/loc-01.stheme"];
  const std::string indexBefore = index();
  for (const std::string& broken : {std::string("STH1 not a package at all"), whole.substr(0, whole.size() - 20), std::string()}) {
    LittleFS.files["/themes/loc-01.stheme"] = broken;
    const Answer a = location("loc-01", true, "a.example");
    CHECKF(a.code == 400 && a.body == "{\"error\":\"Invalid installed theme\"}", "a package of %u bytes answered %d: %s", unsigned(broken.size()), a.code, a.body.c_str());
    CHECK(!g_themeMode.locationConsent().allowed("loc-01") && index() == indexBefore);
  }
}
// The ID inside the package is not the file's name (inspectInstalledTheme() said "Theme ID does not match installed filename").
static void testGrantForAnIdThatIsNotTheFileNameIs400() {
  freshDevice();
  install("loc-01", OneHost, false);
  LittleFS.files["/themes/loc-01.stheme"] = package("loc-02", OneHost);
  const std::string indexBefore = index();
  const Answer a = location("loc-01", true, "a.example");
  CHECKF(a.code == 400 && a.body == "{\"error\":\"Invalid installed theme\"}", "answered %d: %s", a.code, a.body.c_str());
  CHECK(!g_themeMode.locationConsent().allowed("loc-01") && index() == indexBefore);
}
// The line the grant writes is the one the install wrote, with the switch on and nothing else changed, whatever
// the line was before (here: another theme's line is as it was, and this one's old line is replaced in its place at the end).
static void testTheLineOfAGrantIsTheLineOfTheInstallWithTheSwitchOn() {
  freshDevice();
  install("loc-01", OneHost, false);
  install("loc-02", TwoHosts, false);
  const std::string otherLine = lineOf("loc-02");
  smalltv::InstalledTheme expected;
  {
    ThemeFile file;
    CHECK(file.open("/themes/loc-01.stheme"));
    expected = smalltv::inspectInstalledTheme(file, "loc-01");
  }
  CHECK(expected.valid && expected.hosts == "a.example");
  expected.consent = true;
  const Answer a = location("loc-01", true, "a.example");
  CHECKF(a.code == 200, "answered %d: %s", a.code, a.body.c_str());
  CHECKF(lineOf("loc-01") + "\n" == smalltv::themeIndexLine(expected), "the line is: %s", lineOf("loc-01").c_str());
  CHECK(lineHasSwitch("loc-01") && lineOf("loc-02") == otherLine && !lineHasSwitch("loc-02"));
  CHECK(g_themeMode.locationConsent().allowed("loc-01") && !g_themeMode.locationConsent().allowed("loc-02"));
}
// The reason the grant reads the package and not the index: the line of the index can say other hosts than the package, and
// still be trusted by the list (it is trusted for a package of the size it records). Two hosts of the same length give two
// packages of the same size: the file is replaced and the index is as the install left it, as after a power cut between
// the rename and the index write. The grant for what the page showed (from that line) is refused, and the one for the hosts
// of the package goes through and puts them in the line.
static void testTheIndexCanBeStaleWhileTheSizeMatches() {
  freshDevice();
  install("loc-01", OneHost, false);
  LittleFS.files["/themes/loc-01.stheme"] = package("loc-01", OtherHost);
  const std::string line = lineOf("loc-01");
  CHECK(line.find("\"loc\":[\"a.example\"]") != std::string::npos);
  CHECKF(line.find("\"bytes\":" + std::to_string(LittleFS.files["/themes/loc-01.stheme"].size()) + ",") != std::string::npos,
         "the line does not record the size of the new file: %s", line.c_str());   // so the list would trust it
  const Answer old = location("loc-01", true, "a.example");
  CHECKF(old.code == 409, "the hosts of the line answered %d: %s", old.code, old.body.c_str());
  CHECK(!g_themeMode.locationConsent().allowed("loc-01") && lineOf("loc-01") == line);
  const Answer now = location("loc-01", true, "b.example");
  CHECKF(now.code == 200, "the hosts of the package answered %d: %s", now.code, now.body.c_str());
  CHECK(lineOf("loc-01").find("\"loc\":[\"b.example\"]") != std::string::npos && lineHasSwitch("loc-01"));
}

// A grant whose line cannot be written is a 500, and the switch is not on: it is set in RAM only once the line is written, so
// no boot could take it back (the revoke does it the other way round: off in RAM first).
static void testGrantThatCannotBeSavedIs500AndSwitchesNothingOn() {
  freshDevice();
  install("loc-01", OneHost, false);
  LittleFS.failOpenWrite = "/themes/.index.new";
  const Answer a = location("loc-01", true, "a.example");
  CHECKF(a.code == 500 && a.body.find("{\"error\":") == 0, "the grant with no index write answered %d: %s", a.code, a.body.c_str());
  CHECK(!g_themeMode.locationConsent().allowed("loc-01"));
  CHECK(LittleFS.files.count("/themes/.index.new") == 0 && LittleFS.files.count("/themes/.index") == 0);   // no index is left that says otherwise
  LittleFS.failOpenWrite.clear();
  boot();
  CHECK(!g_themeMode.locationConsent().allowed("loc-01"));
  // the same grant, once the index can be written again (the line is gone with the index: the grant writes it)
  const Answer b = location("loc-01", true, "a.example");
  CHECKF(b.code == 200, "the grant after it answered %d: %s", b.code, b.body.c_str());
  CHECK(g_themeMode.locationConsent().allowed("loc-01") && lineHasSwitch("loc-01"));
}

// The body is read up to 512 bytes for this route (4 hosts of 96 bytes are 387), 128 for the others.
static void testTheBodyHoldsFourLongHosts() {
  freshDevice();
  std::string hosts, host[4];
  std::vector<Src> sources;
  for (int i = 0; i < 4; ++i) {
    host[i] = std::string(86, char('a' + i)) + ".example" + "xx";   // 96 bytes
    sources.push_back({std::string("s") + char('a' + i), "http://" + host[i] + "/f?q={lat}", true});
    hosts += (i ? "," : "") + host[i];
  }
  install("loc-04", sources, false);
  CHECK(hosts.size() == 4 * 96 + 3);
  const Answer a = location("loc-04", true, hosts.c_str());
  CHECKF(a.code == 200, "four hosts of 96 bytes answered %d: %s", a.code, a.body.c_str());
  CHECK(g_themeMode.locationConsent().allowed("loc-04"));
  // a body over 512 bytes is refused as before
  const Answer big = location("loc-04", true, (hosts + hosts).c_str());
  CHECKF(big.code == 400, "a body of %u bytes answered %d: %s", unsigned(hosts.size() * 2 + 40), big.code, big.body.c_str());
  // the limit is 512 bytes for this route: a body of 512 is read (its hosts are not the package's: 409), one of 513 is not
  const std::string head = "{\"id\":\"loc-04\",\"allow\":true,\"hosts\":\"", tail = "\"}";
  const Answer at512 = post("/api/themes/location", head + std::string(512 - head.size() - tail.size(), 'h') + tail);
  CHECKF(at512.code == 409, "a body of 512 bytes answered %d: %s", at512.code, at512.body.c_str());
  const Answer at513 = post("/api/themes/location", head + std::string(513 - head.size() - tail.size(), 'h') + tail);
  CHECKF(at513.code == 400 && at513.body == "{\"error\":\"Expected JSON with id\"}", "a body of 513 bytes answered %d: %s", at513.code, at513.body.c_str());
  // the other routes still stop at 128 bytes: 128 is read (the ID is then judged), 129 is not
  const std::string selectHead = "{\"id\":\"", selectTail = "\"}";
  const Answer s128 = post("/api/themes/select", selectHead + std::string(128 - selectHead.size() - selectTail.size(), 'x') + selectTail);
  CHECKF(s128.code == 400 && s128.body == "{\"error\":\"Invalid theme ID\"}", "a select body of 128 bytes answered %d: %s", s128.code, s128.body.c_str());
  const Answer s129 = post("/api/themes/select", selectHead + std::string(129 - selectHead.size() - selectTail.size(), 'x') + selectTail);
  CHECKF(s129.code == 400 && s129.body == "{\"error\":\"Expected JSON with id\"}", "a select body of 129 bytes answered %d: %s", s129.code, s129.body.c_str());
  const Answer select = post("/api/themes/select", "{\"id\":\"" + std::string(140, 'x') + "\"}");
  CHECKF(select.code == 400 && select.body == "{\"error\":\"Expected JSON with id\"}", "select with a body over 128 bytes answered %d: %s", select.code, select.body.c_str());
  // and a body of 128 bytes is read by them (a long ID is then refused for what it is)
  const Answer atLimit = post("/api/themes/select", "{\"id\":\"" + std::string(100, 'x') + "\"}");
  CHECKF(atLimit.code == 400 && atLimit.body == "{\"error\":\"Invalid theme ID\"}", "select with a body under 128 bytes answered %d: %s", atLimit.code, atLimit.body.c_str());
}

// A revoke takes no hosts and needs no memory or package.
static void testRevokeNeedsNoHosts() {
  freshDevice();
  install("loc-01", OneHost, true);
  boot();   // the switch is read from the index
  CHECK(g_themeMode.locationConsent().allowed("loc-01"));
  const Answer a = location("loc-01", false);
  CHECKF(a.code == 200, "the revoke answered %d: %s", a.code, a.body.c_str());
  CHECK(!g_themeMode.locationConsent().allowed("loc-01"));
  CHECK(!lineHasSwitch("loc-01") && !lineOf("loc-01").empty());   // the line stays, without the switch
  // for a package that is gone, too
  LittleFS.files.erase("/themes/loc-01.stheme");
  CHECK(location("loc-01", false, "a.example").code == 200);
}

// ---- the install route and the URLs of the review ---------------------------------------------------------
// The upload stream (start, 1 KB pieces, end) and the handler that runs once the body is in, as test_install_scope.cpp drives them.
static Answer installPackage(const std::string& pkg) {
  Answer a;
  web.onSend = [&a](int code, const std::string& body) { a.code = code; a.body = body; };
  auto receive = web.onUpload["/api/themes/install"];
  auto finish = web.done["/api/themes/install"];
  web.up.status = UPLOAD_FILE_START;
  web.up.filename = "test.stheme";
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
  finish();
  web.onSend = nullptr;
  return a;
}
// What the device answers when a theme with one of the URLs of the review is installed: 400 with the rule's text,
// nothing installed, and no line in the index. The same theme with a plain host is installed, without the switch.
static void testTheUrlsOfTheReviewAreRefusedAtInstall() {
  freshDevice();
  for (const char* url : {"http://good.example?@evil.example/w?lat={lat}&lon={lon}", "http://good.example#@evil.example/w?lat={lat}&lon={lon}",
                          "http://a@evil.example:80@good.example/?q={lat}", "http://x.{lat}.{lon}.com/"}) {
    const Answer a = installPackage(package("rev-01", {{"w", url, true}}));
    CHECKF(a.code == 400, "%s: the install answered %d: %s", url, a.code, a.body.c_str());
    CHECKF(a.body == "{\"error\":\"data[0].url: the host of a \\\"location\\\" source is the text before the first /, and it has none of @ ? # \\\\ { } [ ]\"}",
           "%s: the answer was: %s", url, a.body.c_str());
    CHECKF(LittleFS.files.count("/themes/rev-01.stheme") == 0 && LittleFS.files.count("/themes/.upload") == 0, "%s: something was left", url);
    CHECKF(lineOf("rev-01").empty(), "%s: the index has a line", url);
  }
  const Answer ok = installPackage(package("rev-01", {{"w", "http://good.example/w?lat={lat}&lon={lon}", true}}));
  CHECKF(ok.code == 201, "the plain host answered %d: %s", ok.code, ok.body.c_str());
  CHECK(lineOf("rev-01").find("\"loc\":[\"good.example\"]") != std::string::npos && !lineHasSwitch("rev-01"));
  CHECK(!g_themeMode.locationConsent().allowed("rev-01"));
}

// ---- a revoke whose index write fails ---------------------------------------------------------
static void testRevokeThatCannotBeSavedIs500() {
  freshDevice();
  install("loc-01", OneHost, true);
  install("loc-02", OneHost, true);
  boot();
  CHECK(g_themeMode.locationConsent().allowed("loc-01") && g_themeMode.locationConsent().allowed("loc-02"));
  LittleFS.failOpenWrite = "/themes/.index.new";
  const Answer a = location("loc-01", false);
  CHECKF(a.code == 500, "the revoke with no index write answered %d: %s", a.code, a.body.c_str());
  CHECK(a.body.find("{\"error\":") == 0);
  // nothing leaks: the switch is off in RAM, and no index is left that a boot could read it from
  CHECK(!g_themeMode.locationConsent().allowed("loc-01"));
  CHECK(LittleFS.files.count("/themes/.index") == 0 && LittleFS.files.count("/themes/.index.new") == 0);
  LittleFS.failOpenWrite.clear();
  boot();
  CHECK(!g_themeMode.locationConsent().allowed("loc-01"));
  // and a revoke that can be saved answers 200 again
  install("loc-03", OneHost, true);
  boot();
  const Answer b = location("loc-03", false);
  CHECKF(b.code == 200, "the revoke answered %d: %s", b.code, b.body.c_str());
}

// ---- a factory reset switches every consent off ---------------------------------------------------
static void testFactoryResetSwitchesEveryConsentOff() {
  freshDevice();
  install("loc-01", OneHost, true);
  install("loc-02", TwoHosts, true);
  install("loc-03", OtherHost, false);
  install("plain-01", NoLocation, false);
  boot();
  CHECK(g_themeMode.locationConsent().allowed("loc-01") && g_themeMode.locationConsent().allowed("loc-02"));
  const std::map<std::string, std::string> before = LittleFS.files;
  themeLocationConsentOff();
  CHECKF(g_themeMode.locationConsent().ids().empty(), "the set still holds [%s]", g_themeMode.locationConsent().ids().c_str());
  CHECK(!lineHasSwitch("loc-01") && !lineHasSwitch("loc-02") && !lineHasSwitch("loc-03"));
  // the themes are still installed, with their hosts, and the lines are still there
  for (const char* id : {"loc-01", "loc-02", "loc-03", "plain-01"}) {
    CHECKF(LittleFS.files.count(std::string("/themes/") + id + ".stheme") == 1 && LittleFS.files[std::string("/themes/") + id + ".stheme"] == before.at(std::string("/themes/") + id + ".stheme"), "%s", id);
    CHECKF(!lineOf(id).empty(), "no line for %s", id);
  }
  CHECK(lineOf("loc-02").find("\"loc\":[\"a.example\",\"b.example\"]") != std::string::npos);
  // the boot that follows (the reset reboots the device) finds nothing switched on
  boot();
  CHECKF(g_themeMode.locationConsent().ids().empty(), "after the reboot the set holds [%s]", g_themeMode.locationConsent().ids().c_str());
  // and a theme can be allowed again afterwards
  CHECK(location("loc-01", true, "a.example").code == 200 && g_themeMode.locationConsent().allowed("loc-01"));
}

// With no consent and no index at all, there is nothing to write and nothing breaks.
static void testFactoryResetWithNothingOn() {
  freshDevice();
  themeLocationConsentOff();
  CHECK(g_themeMode.locationConsent().ids().empty());
  install("loc-01", OneHost, false);
  themeLocationConsentOff();
  CHECK(!lineHasSwitch("loc-01") && !lineOf("loc-01").empty());
  CHECK(g_themeMode.locationConsent().ids().empty());
}

// The index cannot be written: the switches are off in RAM, and no index is left for the boot to read them from.
static void testFactoryResetThatCannotWriteTheIndex() {
  freshDevice();
  install("loc-01", OneHost, true);
  install("loc-02", OneHost, true);
  boot();
  CHECK(g_themeMode.locationConsent().allowed("loc-01"));
  LittleFS.failOpenWrite = "/themes/.index.new";
  themeLocationConsentOff();
  CHECK(g_themeMode.locationConsent().ids().empty());
  CHECK(LittleFS.files.count("/themes/.index") == 0);
  LittleFS.failOpenWrite.clear();
  boot();
  CHECKF(g_themeMode.locationConsent().ids().empty(), "after the reboot the set holds [%s]", g_themeMode.locationConsent().ids().c_str());
  CHECK(LittleFS.files.count("/themes/loc-01.stheme") == 1);   // the themes stay
}

// ---- GET /api/themes reads the index of the firmware that wrote it ------------------------------
// 3.18.0 and older refuse a theme with a location source (an unknown key), so nobody installs one there. The path to a line
// without hosts is: a theme with a location source is installed with 3.19.0 (the line has "loc"); an older firmware runs
// later and installs or deletes any theme, which writes the whole index again without the hosts (the same revision, no
// "loc"); the device is back on 3.19.0 or later. The line then says nothing about the hosts of its theme. It is not a line
// of a theme without hosts, and the list must not trust it as one: the package is read again, once, and the line is written
// with its hosts. 3.19.0 itself writes no "loc" on the line of a theme without hosts, so a device that comes from 3.19.0 has
// such lines too: they are read again once, and nothing changes in the list.
struct Listed {
  bool found = false, valid = false, hasHosts = false, consent = false;
  std::string hosts;
};
static int g_packageReads = 0;   // how often the list opened a package to inspect it
static int g_dropHeapAtRead = 0;   // if not 0: the heap is nearly gone once the list has opened this many packages
// GET /api/themes, and what it says of `id`. The reads of packages it made are added to g_packageReads.
static Listed list(const std::string& id) {
  std::string sent;
  clientBody() = &sent;
  LittleFS.onCall = [](const char* op, const std::string& path) {
    if (!strcmp(op, "open-r") && path.size() > 7 && path.compare(path.size() - 7, 7, ".stheme") == 0 && ++g_packageReads == g_dropHeapAtRead) {
      ESP.freeHeap = 100;
      ESP.maxBlock = 50;
    }
  };
  web.done["/api/themes"]();
  LittleFS.onCall = nullptr;
  clientBody() = nullptr;
  Listed out;
  JsonDocument doc;
  if (deserializeJson(doc, sent)) {
    CHECKF(false, "the reply is not JSON: %s", sent.c_str());
    return out;
  }
  for (JsonObject t : doc["themes"].as<JsonArray>()) {
    if (id != t["id"].as<const char*>()) continue;
    out.found = true;
    out.valid = t["valid"].as<bool>();
    out.hasHosts = !t["locationHosts"].isNull();
    out.hosts = out.hasHosts ? t["locationHosts"].as<const char*>() : "";
    out.consent = t["locationConsent"].as<bool>();
  }
  return out;
}
// The line 3.18.0 and older write for an installed theme (the keys and their order as themeIndexLine() has them there: no
// "loc", no "ok"), again for every line of the index when they install or delete a theme. 3.19.0 writes the same line for a
// theme without hosts.
static std::string lineWithoutHosts(const std::string& id) {
  return "{\"revision\":1,\"id\":\"" + id + "\",\"bytes\":" + std::to_string(LittleFS.files["/themes/" + id + ".stheme"].size()) +
         ",\"name\":\"Test\",\"author\":\"test\",\"version\":\"1\"}\n";
}
// A theme with a location source whose line an older firmware wrote again without the hosts, the device now on 3.19.0 or
// later: the list shows the hosts, and the switch can be ticked.
static void testLineWithoutHostsShowsTheHosts() {
  freshDevice();
  LittleFS.files["/themes/loc-01.stheme"] = package("loc-01", OneHost);
  LittleFS.files["/themes/.index"] = lineWithoutHosts("loc-01");
  boot();
  g_packageReads = 0;
  const Listed first = list("loc-01");
  CHECKF(first.found && first.valid, "listed: found %d, valid %d", first.found, first.valid);
  CHECKF(first.hasHosts && first.hosts == "a.example", "the list says the hosts are [%s] (shown: %d)", first.hosts.c_str(), first.hasHosts);
  CHECK(!first.consent);
  CHECKF(g_packageReads == 1, "the package was read %d times", g_packageReads);
  CHECKF(lineOf("loc-01").find("\"loc\":[\"a.example\"]") != std::string::npos, "the line is: %s", lineOf("loc-01").c_str());
  // the package is not read again on the next lists: the line is written, and it is used
  const Listed again = list("loc-01");
  CHECKF(again.hasHosts && again.hosts == "a.example", "the second list says [%s]", again.hosts.c_str());
  CHECKF(g_packageReads == 1, "after the second list the package was read %d times", g_packageReads);
  // and the switch can be ticked, with the hosts the page showed
  const Answer a = location("loc-01", true, first.hosts.c_str());
  CHECKF(a.code == 200, "the grant answered %d: %s", a.code, a.body.c_str());
  CHECK(g_themeMode.locationConsent().allowed("loc-01"));
  const Listed ticked = list("loc-01");
  CHECK(ticked.hasHosts && ticked.consent);
  CHECKF(g_packageReads == 1, "after the grant the package was read %d times", g_packageReads);
}
// The same line of a theme without a location source: read once, and then used. Never read again on every list.
static void testLineWithoutHostsOfAPlainThemeIsReadOnce() {
  freshDevice();
  LittleFS.files["/themes/plain-01.stheme"] = package("plain-01", NoLocation);
  LittleFS.files["/themes/.index"] = lineWithoutHosts("plain-01");
  boot();
  g_packageReads = 0;
  for (int i = 0; i < 3; ++i) {
    const Listed t = list("plain-01");
    CHECK(t.found && t.valid && !t.hasHosts && !t.consent);
  }
  CHECKF(g_packageReads <= 1, "three lists read the package %d times", g_packageReads);
}
// A line written by this firmware is used as it is, with and without hosts, the switch on or off: no package is read. An
// old line next to them is the only one that is.
static void testLinesOfThisFirmwareAreUsed() {
  freshDevice();
  install("loc-01", OneHost, false);
  install("loc-02", TwoHosts, true);
  install("plain-01", NoLocation, false);
  LittleFS.files["/themes/old-01.stheme"] = package("old-01", OtherHost);
  LittleFS.files["/themes/.index"] += lineWithoutHosts("old-01");
  boot();
  g_packageReads = 0;
  const Listed one = list("loc-01"), two = list("loc-02"), plain = list("plain-01"), old = list("old-01");
  CHECK(one.valid && one.hasHosts && one.hosts == "a.example" && !one.consent);
  CHECK(two.valid && two.hasHosts && two.hosts == "a.example,b.example" && two.consent);
  CHECK(plain.valid && !plain.hasHosts && !plain.consent);
  CHECK(old.valid && old.hasHosts && old.hosts == "b.example" && !old.consent);
  CHECKF(g_packageReads == 1, "the old line and the three lines of this firmware: %d packages were read, not one (the old one)", g_packageReads);
  g_packageReads = 0;
  list("loc-01");
  list("old-01");
  CHECKF(g_packageReads == 0, "once the index is written again, a list reads %d packages", g_packageReads);
  CHECK(g_themeMode.locationConsent().allowed("loc-02") && lineHasSwitch("loc-02"));   // the switch is kept through the rewrite
}

// What the fix costs after an update: every line without hosts is read again, once. These tests count the packages the lists
// open. Three old lines and one package that is refused (it is not a package, so it never gets a line and every list reads it,
// as before the fix): the first list opens all four, the next ones only the refused one.
static void testCostWithARefusedPackageIsOnce() {
  freshDevice();
  LittleFS.files["/themes/loc-01.stheme"] = package("loc-01", OneHost);
  LittleFS.files["/themes/loc-02.stheme"] = package("loc-02", TwoHosts);
  LittleFS.files["/themes/plain-01.stheme"] = package("plain-01", NoLocation);
  LittleFS.files["/themes/bad-01.stheme"] = "this is not a package";
  LittleFS.files["/themes/.index"] = lineWithoutHosts("loc-01") + lineWithoutHosts("loc-02") + lineWithoutHosts("plain-01");
  boot();
  int reads[5] = {0, 0, 0, 0, 0};
  Listed one;
  for (int i = 0; i < 5; ++i) {
    g_packageReads = 0;
    one = list("loc-02");
    reads[i] = g_packageReads;
    CHECKF(one.valid && one.hasHosts && one.hosts == "a.example,b.example", "list %d: loc-02 says [%s]", i + 1, one.hosts.c_str());
  }
  CHECKF(reads[0] == 4, "the first list opened %d packages, not the three old lines and the refused one", reads[0]);
  for (int i = 1; i < 5; ++i) CHECKF(reads[i] == 1, "list %d opened %d packages, not only the refused one", i + 1, reads[i]);
  CHECK(!list("bad-01").valid);
  CHECK(lineOf("loc-01").find("\"loc\":[") != std::string::npos && lineOf("plain-01").find("\"loc\":[]") != std::string::npos);
  CHECK(lineOf("bad-01").empty());
}
// The index cannot be written (publishIndex() leaves no index then): every list reads every package, as a list does when
// there is no index. Once the write works, one more list reads them and the ones after it read none.
static void testCostWhenTheIndexCannotBeWritten() {
  freshDevice();
  LittleFS.files["/themes/loc-01.stheme"] = package("loc-01", OneHost);
  LittleFS.files["/themes/plain-01.stheme"] = package("plain-01", NoLocation);
  LittleFS.files["/themes/.index"] = lineWithoutHosts("loc-01") + lineWithoutHosts("plain-01");
  boot();
  LittleFS.failOpenWrite = "/themes/.index.new";
  for (int i = 0; i < 2; ++i) {
    g_packageReads = 0;
    const Listed t = list("loc-01");
    CHECKF(t.valid && t.hasHosts && t.hosts == "a.example", "failing write, list %d: [%s]", i + 1, t.hosts.c_str());
    CHECKF(g_packageReads == 2, "failing write, list %d opened %d packages (the index is gone: both are read)", i + 1, g_packageReads);
    CHECK(LittleFS.files.count("/themes/.index") == 0 && LittleFS.files.count("/themes/.index.new") == 0);
  }
  LittleFS.failOpenWrite.clear();
  g_packageReads = 0;
  list("loc-01");
  CHECKF(g_packageReads == 2, "the list after the write came back opened %d packages", g_packageReads);
  CHECK(LittleFS.files.count("/themes/.index") == 1 && lineOf("loc-01").find("\"loc\":[\"a.example\"]") != std::string::npos);
  for (int i = 0; i < 3; ++i) {
    g_packageReads = 0;
    list("loc-01");
    CHECKF(g_packageReads == 0, "list %d after the index was written opened %d packages", i + 1, g_packageReads);
  }
}
// The floor is asked once per list, after the running theme is freed and before the first package that has to be checked
// (as the select asks it before its check). What the first check takes from the heap does not make the next package refused:
// here the heap is nearly gone as soon as the first package is opened, and the list still checks the other two.
static void testTheFloorIsAskedOnceBeforeTheFirstCheck() {
  freshDevice();
  for (const char* id : {"loc-01", "loc-02", "plain-01"}) {
    LittleFS.files[std::string("/themes/") + id + ".stheme"] = package(id, id[0] == 'l' ? OneHost : NoLocation);
    LittleFS.files["/themes/.index"] += lineWithoutHosts(id);
  }
  boot();
  g_dropHeapAtRead = 1;
  g_packageReads = 0;
  const Listed second = list("loc-02");
  g_dropHeapAtRead = 0;
  CHECKF(second.found && second.valid && second.hasHosts, "the list after the heap fell: found %d, valid %d, hosts shown %d", second.found, second.valid, second.hasHosts);
  CHECKF(g_packageReads == 3, "the list opened %d packages, not the three", g_packageReads);
  CHECK(lineOf("plain-01").find("\"loc\":[]") != std::string::npos && lineOf("loc-01").find("\"loc\":[\"a.example\"]") != std::string::npos);
}
// A device that never had an old line: no list reads a package (the price is paid by the old lines only).
static void testNoCostWithoutOldLines() {
  freshDevice();
  install("loc-01", OneHost, false);
  install("plain-01", NoLocation, false);
  boot();
  for (int i = 0; i < 3; ++i) {
    g_packageReads = 0;
    CHECK(list("loc-01").valid);
    CHECKF(g_packageReads == 0, "list %d opened %d packages", i + 1, g_packageReads);
  }
}

// ---- GET /api/themes lists what the directory holds ----------------------------------------------
// The list is made from the directory first (listPackages()): every file `<id>.stheme` whose ID is an ID, with its size, and at
// most MaxThemes of them; a file of another kind, and a name that is no ID, are not packages. Then each one is read, so the
// rows hold what the check of the package says (the packages here are valid), and the size is the file's.
static std::vector<std::pair<std::string, long>> listedPackages() {
  std::string sent;
  clientBody() = &sent;
  web.done["/api/themes"]();
  clientBody() = nullptr;
  std::vector<std::pair<std::string, long>> out;
  JsonDocument doc;
  if (deserializeJson(doc, sent)) {
    CHECKF(false, "the reply is not JSON: %s", sent.c_str());
    return out;
  }
  for (JsonObject t : doc["themes"].as<JsonArray>()) out.emplace_back(t["id"].as<const char*>(), t["bytes"].as<long>());
  return out;
}
static void testTheListIsMadeFromTheDirectory() {
  freshDevice();
  LittleFS.files["/themes/loc-01.stheme"] = package("loc-01", OneHost);
  LittleFS.files["/themes/readme.txt"] = "not a package";
  LittleFS.files["/themes/Bad Name.stheme"] = package("loc-01", OneHost);
  LittleFS.files["/themes/.index.stheme"] = "a name that is no ID";
  LittleFS.files["/themes/folder.stheme/"] = "";   // a directory whose name looks like a package's
  boot();
  const auto one = listedPackages();
  CHECKF(one.size() == 1 && one[0].first == "loc-01", "the list has %zu rows: the first is '%s'", one.size(), one.empty() ? "" : one[0].first.c_str());
  CHECKF(!one.empty() && one[0].second == long(LittleFS.files["/themes/loc-01.stheme"].size()), "the size shown is %ld, the file's is %zu", one.empty() ? -1L : one[0].second,
         LittleFS.files["/themes/loc-01.stheme"].size());
  // more packages than the list holds: the first 16 in the order of the directory
  freshDevice();
  for (int i = 0; i < 18; ++i) {
    char id[16];
    std::snprintf(id, sizeof id, "pack-%02d", i);
    LittleFS.files[std::string("/themes/") + id + ".stheme"] = package(id, OneHost);
  }
  boot();
  const auto many = listedPackages();
  CHECKF(many.size() == 16, "the list has %zu rows, not 16", many.size());
  CHECKF(many.size() == 16 && many.front().first == "pack-00" && many.back().first == "pack-15", "the rows run from '%s' to '%s'", many.empty() ? "" : many.front().first.c_str(),
         many.empty() ? "" : many.back().first.c_str());
}

int main() {
  boot();
  CHECK(web.done.count("/api/themes/location") == 1);
  CHECK(web.done.count("/api/themes") == 1);
  testTheListIsMadeFromTheDirectory();
  testCostWithARefusedPackageIsOnce();
  testCostWhenTheIndexCannotBeWritten();
  testNoCostWithoutOldLines();
  testTheFloorIsAskedOnceBeforeTheFirstCheck();
  testLineWithoutHostsShowsTheHosts();
  testLineWithoutHostsOfAPlainThemeIsReadOnce();
  testLinesOfThisFirmwareAreUsed();
  testGrantWithTheHostsShown();
  testGrantForOtherHostsIs409();
  testGrantForAnyOtherListIs409();
  testGrantNeedsHosts();
  testGrantForAThemeWithNoLocationIs400();
  testGrantForAPackageThatIsNotInstalledIs404();
  testGrantForAnInvalidPackageIs400();
  testGrantForAnIdThatIsNotTheFileNameIs400();
  testTheLineOfAGrantIsTheLineOfTheInstallWithTheSwitchOn();
  testTheIndexCanBeStaleWhileTheSizeMatches();
  testGrantThatCannotBeSavedIs500AndSwitchesNothingOn();
  testTheBodyHoldsFourLongHosts();
  testRevokeNeedsNoHosts();
  testTheUrlsOfTheReviewAreRefusedAtInstall();
  testRevokeThatCannotBeSavedIs500();
  testFactoryResetSwitchesEveryConsentOff();
  testFactoryResetWithNothingOn();
  testFactoryResetThatCannotWriteTheIndex();
  if (failures) { std::printf("test_location_route: %d FAILED\n", failures); return 1; }
  std::printf("test_location_route: all checks passed\n");
  return 0;
}
