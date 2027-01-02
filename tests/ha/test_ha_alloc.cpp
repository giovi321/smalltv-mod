// The Home Assistant screen store and the MQTT client are taken from the heap
// once, at boot, and only when Home Assistant is wanted (a broker host is set).
// This runs the real HaBoot.cpp, HaScreens.cpp and MqttClient.cpp on the host
// against stand-in core headers, with a heap that can be made to run out.
//
// What must hold:
//  - Off: nothing is taken from the heap, and every path that touches the
//    store or the client is harmless (no crash, no screens, no connection).
//  - Ready: the store is ONE block of HA_MAX_SCREENS screens, the client is
//    built once, and screens work as before.
//  - Out of memory (at the store, at the client, or in the client's own
//    receive buffer): the state says so, everything taken is given back, and
//    every path is still harmless.
//  - Safe mode takes nothing.
// "Every path" = each public function of the store and the client, as the
// MQTT callback, the web UI (/api/ha/clear), the mode's render, the loop and
// the status code call them.
#include <ESP8266WiFi.h>
#include <LittleFS.h>
#include <ArduinoJson.h>
#include <new>
#include <stdio.h>
#include <string.h>
#include "Settings.h"
#include "Net.h"
#include "MqttClient.h"
#include <PubSubClient.h>   // the shim (tests/ha/shim)
#include "HaBoot.h"
#include "HaScreens.h"

// ---- stand-ins the real sources link against --------------------------------
FSClass LittleFS;
EspClass ESP;
bool g_pubsubBufferFails = false;
int  g_pubsubLive = 0;
int  g_pubsubConnects = 0;
int  g_pubsubLoops = 0;
int  g_pubsubSubscribes = 0;
int  g_pubsubUnsubscribes = 0;
bool g_pubsubConnectOk = false;

// /ha_screens.json in memory, for the tests of the store given back and taken
// again; the other tests run without a file, as before.
#include <string>
static std::string g_haFile;
static bool g_haFileThere = false;
static int  g_haFileWrites = 0;
static File haFileOpen(const char* path, const char* mode) {
  if (strcmp(path, "/ha_screens.json")) return File();
  if (mode[0] == 'w') { g_haFile.clear(); g_haFileThere = true; g_haFileWrites++; return File::writer(&g_haFile); }
  return g_haFileThere ? File::reader((const uint8_t*)g_haFile.data(), g_haFile.size()) : File();
}
static bool haFileRemove(const char* path) {
  if (strcmp(path, "/ha_screens.json") || !g_haFileThere) return false;
  g_haFileThere = false; g_haFile.clear();
  return true;
}
void (*g_pubsubCallback)(char*, uint8_t*, unsigned int) = nullptr;

static uint32_t g_now = 0;
uint32_t millis() { return g_now; }

static bool g_staUp = true;
NetMode netMode() { return NET_STA; }
bool netConnected() { return g_staUp; }
int g_appReleases = 0;
void appApplyBrightness() {}
void appRelease() { g_appReleases++; }

// ---- a heap that can run out ---------------------------------------------------
// Only the nothrow forms are replaced: that is the form the device code must
// use (the ESP8266 core has no exceptions, and a plain `new` that fails
// panics). Every block taken this way is listed, so "given back" can be
// checked, and the Nth one from arming can be made to fail.
struct Block { void* p; size_t n; };
static Block g_blocks[32];
static int    g_failIn = 0;      // 1 = the next one fails, 2 = the one after, ... 0 = never
static int    g_seen = 0;        // nothrow allocations tried since reset
static size_t g_firstSize = 0;   // size of the first one tried

static void* takeBlock(size_t n) {
  g_seen++;
  if (g_seen == 1) g_firstSize = n;
  if (g_failIn && --g_failIn == 0) return nullptr;
  void* p = malloc(n ? n : 1);
  if (!p) return nullptr;
  for (Block& b : g_blocks)
    if (!b.p) { b.p = p; b.n = n; return p; }
  return p;   // table full: not tracked
}
static void giveBlock(void* p) {
  if (!p) return;
  for (Block& b : g_blocks)
    if (b.p == p) { b.p = nullptr; b.n = 0; break; }
  free(p);
}
static size_t liveBytes() { size_t t = 0; for (const Block& b : g_blocks) if (b.p) t += b.n; return t; }
static int    liveBlocks() { int t = 0; for (const Block& b : g_blocks) if (b.p) t++; return t; }

void* operator new(std::size_t n, const std::nothrow_t&) noexcept { return takeBlock(n); }
void* operator new[](std::size_t n, const std::nothrow_t&) noexcept { return takeBlock(n); }
void operator delete(void* p) noexcept { giveBlock(p); }
void operator delete[](void* p) noexcept { giveBlock(p); }
void operator delete(void* p, std::size_t) noexcept { giveBlock(p); }
void operator delete[](void* p, std::size_t) noexcept { giveBlock(p); }

// ---- checks ------------------------------------------------------------------------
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

// A message from the broker, through the callback the client was given.
static void deliver(const char* slot, const uint8_t* payload, size_t len) {
  CHECK(g_pubsubCallback != nullptr, "the client has a message callback");
  if (!g_pubsubCallback) return;
  char topic[64];
  snprintf(topic, sizeof topic, "smalltv/smalltv-test/screen/%s", slot);
  g_pubsubCallback(topic, const_cast<uint8_t*>(payload), (unsigned)len);
}

static const char kScreen[] = "{\"bg\":\"#000000\",\"draw\":[{\"t\":\"text\",\"x\":4,\"y\":4,\"s\":2,\"c\":\"#FFFFFF\",\"v\":\"hello\"}]}";

// One boot, from a clean heap. `host` is the broker host setting.
static HaState boot(Settings& s, const char* host, bool safe, int failIn = 0) {
  s.ha.brokerHost = host;
  g_failIn = failIn;
  g_seen = 0;
  g_firstSize = 0;
  g_pubsubCallback = nullptr;
  HaState st = haBoot(haWanted(s), safe);
  g_failIn = 0;
  return st;
}

// Every public path of the store and the client, once. With no store they
// must do nothing and answer "empty"; with a store they behave as before.
static void touchEveryPath(Settings& s, bool storeUp, const char* label) {
  haScreensBegin();
  haScreensReload();
  haScreensApply("kitchen", (const uint8_t*)kScreen, sizeof(kScreen) - 1);   // a retained screen
  haScreensApply("kitchen", nullptr, 0);                                    // its delete
  haScreensApply("hall", (const uint8_t*)kScreen, sizeof(kScreen) - 1);
  g_now += 5000;
  haScreensService();                                                       // the debounced write
  uint8_t live = haScreensLive();
  const HaScreen* first = haScreenAt(0);
  int found = haScreenFind("hall");
  bool dirty = haScreensTakeDirty();
  CHECK(live == (storeUp ? 1 : 0), "%s: live screens %u", label, live);
  CHECK((first != nullptr) == storeUp, "%s: screen 0 %s", label, first ? "there" : "missing");
  CHECK(found == (storeUp ? 0 : -1), "%s: find hall %d", label, found);
  if (storeUp) CHECK(first && !strcmp(first->name, "hall") && dirty, "%s: store works", label);
  else CHECK(!dirty, "%s: nothing changed, nothing dirty", label);

  // The client side: loop, status helpers, the web UI's publish.
  mqttLoop();
  g_now += 70000;
  mqttLoop();
  CHECK(!mqttConnected(), "%s: no broker link", label);
  CHECK(!mqttPublish("smalltv/test/screen/hall", "", true), "%s: nothing published", label);
  char names[HA_MAX_SCREENS][HA_SLOT_LEN];
  uint8_t cleared = haScreensClearAll(names, HA_MAX_SCREENS);                // /api/ha/clear
  CHECK(cleared == (storeUp ? 1 : 0), "%s: cleared %u", label, cleared);
  CHECK(haScreensLive() == 0 && haScreenAt(0) == nullptr, "%s: empty after clear", label);
  (void)s;
}

static void testOff() {
  Settings s; s.setDefaults();
  mqttBegin(s);
  HaState st = boot(s, "", false);
  CHECK(!haWanted(s), "off: a blank host is not wanted");
  CHECK(st == HA_STATE_OFF && haState() == HA_STATE_OFF, "off: state %d", (int)st);
  CHECK(liveBlocks() == 0 && liveBytes() == 0, "off: nothing taken from the heap (%zu B)", liveBytes());
  CHECK(g_seen == 0, "off: no allocation even tried (%d)", g_seen);
  CHECK(g_pubsubLive == 0, "off: no MQTT client built");
  touchEveryPath(s, false, "off");
  CHECK(g_pubsubConnects == 0, "off: never connects");
  CHECK(haProblem(false) == nullptr, "off and not wanted: no problem");
  CHECK(!strcmp(haProblem(true), "reboot"), "off but wanted since the save: restart needed");
}

static void testReady() {
  Settings s; s.setDefaults();
  mqttBegin(s);
  HaState st = boot(s, "broker.example", false);
  CHECK(haWanted(s), "ready: a host is wanted");
  s.ha.brokerHost = "x";
  CHECK(haWanted(s), "ready: even a one-letter host is wanted");
  s.ha.brokerHost = "broker.example";
  CHECK(st == HA_STATE_READY && haState() == HA_STATE_READY, "ready: state %d", (int)st);
  // The store is ONE block of exactly the configured screens.
  CHECK(g_firstSize == sizeof(HaScreen) * HA_MAX_SCREENS, "ready: store block %zu B, expected %zu B",
        g_firstSize, sizeof(HaScreen) * HA_MAX_SCREENS);
  CHECK(liveBlocks() == 2, "ready: two blocks (store, client), %d live", liveBlocks());
  CHECK(g_pubsubLive == 1, "ready: one MQTT client");
  CHECK(g_pubsubCallback != nullptr, "ready: message callback set");
  touchEveryPath(s, true, "ready");
  CHECK(g_pubsubConnects >= 1, "ready: tries the broker");
  CHECK(haProblem(true) == nullptr, "ready and wanted: no problem");
  CHECK(!strcmp(haProblem(false), "reboot"), "ready but host cleared since: restart frees it");
  // A retained screen arriving through the client's callback lands in the store.
  deliver("zone", (const uint8_t*)kScreen, sizeof(kScreen) - 1);
  CHECK(haScreensLive() == 1, "ready: screen from the callback");
  // Taking the host away does not free anything before the next boot.
  s.ha.brokerHost = "";
  mqttLoop();
  CHECK(liveBlocks() == 2 && haState() == HA_STATE_READY, "ready: host cleared mid-run keeps memory until restart");
}

static void testStoreFails() {
  Settings s; s.setDefaults();
  mqttBegin(s);
  HaState st = boot(s, "broker.example", false, 1);   // the store block is refused
  CHECK(st == HA_STATE_NO_MEMORY && haState() == HA_STATE_NO_MEMORY, "store fails: state %d", (int)st);
  CHECK(liveBlocks() == 0 && liveBytes() == 0, "store fails: nothing left taken (%zu B)", liveBytes());
  CHECK(g_pubsubLive == 0, "store fails: no client built (an earlier test's client is dropped too)");
  touchEveryPath(s, false, "store fails");
  CHECK(!strcmp(haProblem(true), "memory"), "store fails: Status says memory");
  CHECK(haProblem(false) == nullptr, "store fails: host cleared, no problem to show");
}

static void testClientFails() {
  Settings s; s.setDefaults();
  mqttBegin(s);
  HaState st = boot(s, "broker.example", false, 2);   // store fine, client object refused
  CHECK(st == HA_STATE_NO_MEMORY, "client fails: state %d", (int)st);
  CHECK(liveBlocks() == 0 && liveBytes() == 0, "client fails: the store is given back (%zu B)", liveBytes());
  CHECK(g_pubsubLive == 0, "client fails: no client left");
  touchEveryPath(s, false, "client fails");
  CHECK(!strcmp(haProblem(true), "memory"), "client fails: Status says memory");
}

static void testClientBufferFails() {
  Settings s; s.setDefaults();
  mqttBegin(s);
  g_pubsubBufferFails = true;   // the object is built, its receive buffer is not
  {
    // As in PubSubClient 2.8.0: the size reads as set with no buffer, so
    // only setBufferSize()'s result shows the failure.
    int sock = 0;
    PubSubClient c(sock);
    (void)sock;
    CHECK(c.getBufferSize() == MQTT_MAX_PACKET_SIZE, "buffer fails: the size reads %u", c.getBufferSize());
    CHECK(!c.setBufferSize(MQTT_MAX_PACKET_SIZE), "buffer fails: setBufferSize reports it");
  }
  HaState st = boot(s, "broker.example", false);
  g_pubsubBufferFails = false;
  CHECK(st == HA_STATE_NO_MEMORY, "buffer fails: state %d", (int)st);
  CHECK(liveBlocks() == 0 && liveBytes() == 0, "buffer fails: the store is given back (%zu B)", liveBytes());
  CHECK(g_pubsubLive == 0, "buffer fails: the half-built client is destroyed");
  touchEveryPath(s, false, "buffer fails");
  CHECK(!strcmp(haProblem(true), "memory"), "buffer fails: Status says memory");
}

static void testSafeMode() {
  Settings s; s.setDefaults();
  mqttBegin(s);
  HaState st = boot(s, "broker.example", true);
  CHECK(st == HA_STATE_SAFE_MODE && haState() == HA_STATE_SAFE_MODE, "safe: state %d", (int)st);
  CHECK(g_seen == 0 && liveBlocks() == 0, "safe: nothing taken");
  touchEveryPath(s, false, "safe");
  CHECK(!strcmp(haProblem(true), "safe"), "safe: Status says so");
}

// A client without a store must not be possible by design; if it ever were,
// a screen from the broker must still not crash (belt and braces).
static void testClientWithoutStore() {
  Settings s; s.setDefaults();
  s.ha.brokerHost = "broker.example";
  mqttBegin(s);
  boot(s, "", false);   // clean state: off
  CHECK(mqttAlloc(), "client alone: built");
  deliver("zone", (const uint8_t*)kScreen, sizeof(kScreen) - 1);
  deliver("zone", nullptr, 0);
  CHECK(haScreensLive() == 0, "client alone: a screen is dropped, no crash");
  mqttFree();
  CHECK(g_pubsubLive == 0 && liveBlocks() == 0, "client alone: freed");
  mqttFree();   // twice is harmless
}

// A second boot in the same run (the tests share globals) starts clean.
static void testRetryAfterFailure() {
  Settings s; s.setDefaults();
  mqttBegin(s);
  CHECK(boot(s, "broker.example", false, 1) == HA_STATE_NO_MEMORY, "retry: first boot fails");
  CHECK(boot(s, "broker.example", false) == HA_STATE_READY, "retry: next boot works");
  CHECK(liveBlocks() == 2, "retry: store and client taken");
  CHECK(haProblem(true) == nullptr, "retry: no problem after a good boot");
  // The saved screens are loaded once per store: the first load marks the
  // renderer dirty, and a store given back and taken again loads again.
  haScreensBegin();
  CHECK(haScreensTakeDirty(), "retry: the new store loads the saved screens");
  boot(s, "", false);   // back to off for the next test
  CHECK(liveBlocks() == 0, "retry: off again gives everything back, %d live", liveBlocks());
}

// The mode starts before or without a store: that must not use up the one load.
static void testBeginBeforeStore() {
  Settings s; s.setDefaults();
  mqttBegin(s);
  boot(s, "", false);                       // nothing held
  haScreensBegin();                         // no store yet
  haScreensTakeDirty();
  CHECK(haScreensAlloc(), "begin first: store taken later");
  haScreensBegin();
  CHECK(haScreensTakeDirty(), "begin first: the load still happens once the store exists");
  haScreensFree();
  CHECK(liveBlocks() == 0, "begin first: store given back");
}

// A colour is exactly "#RRGGBB". strtol used to take white space, a sign and "0x"
// too, so "#-00001" drew white (#243). A bad bg keeps black; a bad c drops the primitive.
static void testColors() {
  Settings s; s.setDefaults();
  mqttBegin(s);
  boot(s, "", false);
  CHECK(haScreensAlloc(), "colors: store taken");
  haScreensBegin();
  static const struct { const char* c; bool ok; uint16_t rgb; } kCases[] = {
    {"#FFFFFF", true, 0xFFFF}, {"#00ff00", true, 0x07E0}, {"#123456", true, 0x11AA},
    {"#-00001", false, 0}, {"# 12345", false, 0}, {"#0x1234", false, 0},
    {"#+12345", false, 0}, {"#12345G", false, 0}, {"#1234", false, 0}, {"123456", false, 0},
  };
  for (const auto& k : kCases) {
    char json[160];
    snprintf(json, sizeof(json),
             "{\"bg\":\"%s\",\"draw\":[{\"t\":\"rect\",\"x\":0,\"y\":0,\"w\":4,\"h\":4,"
             "\"c\":\"%s\"}]}", k.c, k.c);
    haScreensApply("color", (const uint8_t*)json, strlen(json));
    const HaScreen* sc = haScreenAt(0);
    CHECK(sc != nullptr, "colors: %s stored a screen", k.c);
    if (!sc) continue;
    CHECK(sc->bg == k.rgb, "colors: bg %s gave 0x%04X, expected 0x%04X", k.c, sc->bg, k.rgb);
    CHECK(sc->primCount == (k.ok ? 1 : 0), "colors: c %s kept %u primitives", k.c, sc->primCount);
    if (k.ok && sc->primCount)
      CHECK(sc->prims[0].color == k.rgb, "colors: c %s gave 0x%04X", k.c, sc->prims[0].color);
  }
  haScreensFree();
  CHECK(liveBlocks() == 0, "colors: store given back");
}

// ---- the store only while Home Assistant is shown (#254) ----------------------
static const size_t kStoreBytes = sizeof(HaScreen) * HA_MAX_SCREENS;

// The rule, and the size it is about.
static void testStoreRule() {
  CHECK(kHaStoreOnDemand, "rule: on demand on the ESP8266 (the test builds with SMALLTV_ESP8266)");
  CHECK(haStoreWanted(true, true) && !haStoreWanted(false, true), "rule: on demand follows shown");
  CHECK(haStoreWanted(true, false) && haStoreWanted(false, false), "rule: an ESP32 keeps the store");
  CHECK(sizeof(HaScreen) == 1448 && HA_MAX_SCREENS == 4 && kStoreBytes == 5792,
        "rule: the store is 4 x 1,448 B = 5,792 B (%zu x %d = %zu)", sizeof(HaScreen), (int)HA_MAX_SCREENS, kStoreBytes);
}

// Nothing held at boot (no broker host, safe mode, no room): the sync takes
// nothing and changes nothing, whatever the mode on screen.
static void testSyncWithoutBoot() {
  Settings s; s.setDefaults();
  mqttBegin(s);
  boot(s, "", false);
  g_seen = 0;
  haStoreSync(true); haStoreSync(false); haStoreSync(true);
  CHECK(g_seen == 0 && liveBlocks() == 0 && haState() == HA_STATE_OFF, "sync, off: nothing tried (%d)", g_seen);
  CHECK(haProblem(false) == nullptr && !strcmp(haProblem(true), "reboot"), "sync, off: the notes are the old ones");
  boot(s, "broker.example", true);
  g_seen = 0;
  haStoreSync(true);
  CHECK(g_seen == 0 && liveBlocks() == 0 && !strcmp(haProblem(true), "safe"), "sync, safe mode: nothing tried");
  boot(s, "broker.example", false, 1);
  g_seen = 0;
  haStoreSync(true);
  CHECK(g_seen == 0 && liveBlocks() == 0 && !strcmp(haProblem(true), "memory"), "sync, no room at boot: nothing tried");
  boot(s, "", false);
}

// One loop turn of main.cpp's Home Assistant part.
static void turn(bool shown) { mqttLoop(); haStoreSync(shown); }

// Shown at boot, taken off the screen, put back: the store goes and comes
// back with its screens, the client stays, the screen topic follows.
static void testReleaseAndReentry() {
  LittleFS.onOpen = haFileOpen; LittleFS.onRemove = haFileRemove;
  g_haFileThere = false; g_haFile.clear(); g_haFileWrites = 0;
  Settings s; s.setDefaults();
  mqttBegin(s);
  CHECK(boot(s, "broker.example", false) == HA_STATE_READY, "release: ready");
  haStoreSync(true);
  CHECK(liveBlocks() == 2 && haScreensHeld(), "release: shown at boot keeps the store");
  const size_t withStore = liveBytes();
  haScreensBegin();
  haScreensTakeDirty();

  // The broker answers: screens, brightness and the HA status are subscribed.
  g_pubsubConnectOk = true; g_pubsubSubscribes = g_pubsubUnsubscribes = 0;
  g_now += 200000; turn(true);
  CHECK(mqttConnected() && g_pubsubSubscribes == 3, "release: connected, %d subscriptions", g_pubsubSubscribes);
  deliver("hall", (const uint8_t*)kScreen, sizeof(kScreen) - 1);
  CHECK(haScreensLive() == 1 && g_haFileWrites == 0, "release: a screen arrived, its write waits out the debounce");

  // Taken off the screen before the debounce is over: the screen is written
  // first, then the block goes; the client and its buffer stay.
  turn(false);
  CHECK(!haScreensHeld() && liveBlocks() == 1, "release: store given back, %d blocks live", liveBlocks());
  CHECK(withStore - liveBytes() == kStoreBytes, "release: %zu B back, expected %zu", withStore - liveBytes(), kStoreBytes);
  CHECK(g_haFileWrites == 1 && g_haFile.find("\"hall\"") != std::string::npos, "release: the pending screen is in the file");
  CHECK(g_pubsubLive == 1 && mqttConnected() && haState() == HA_STATE_READY, "release: the client stays connected");
  CHECK(haProblem(true) == nullptr, "release: nothing to report");
  CHECK(haScreensLive() == 0 && haScreenAt(0) == nullptr && !haScreensTakeDirty(), "release: no screens, nothing dirty");
  turn(false);
  CHECK(g_pubsubUnsubscribes == 1, "release: the screen topic is unsubscribed (%d)", g_pubsubUnsubscribes);
  turn(false);
  CHECK(g_pubsubUnsubscribes == 1 && g_pubsubSubscribes == 3, "release: once only");

  // A screen that still arrives is dropped: no block, no screen, no write, and
  // the debounce timer does not empty the file later.
  const std::string saved = g_haFile;
  const int seen = g_seen;
  deliver("zone", (const uint8_t*)kScreen, sizeof(kScreen) - 1);
  deliver("hall", nullptr, 0);
  g_now += 60000; turn(false);
  CHECK(liveBlocks() == 1 && g_seen == seen && haScreensLive() == 0, "release: a late screen is dropped");
  CHECK(g_haFileWrites == 1 && g_haFile == saved, "release: the file is left as it was");
  // The mode's own calls while it has no store.
  haScreensBegin(); haScreensReload();
  CHECK(!haScreensHeld() && g_haFile == saved, "release: begin and reload do nothing");

  // Put back on screen: the store is taken, loads the file at once and the
  // screen topic is subscribed again, so the broker sends its retained copies.
  turn(true);
  CHECK(haScreensHeld() && liveBlocks() == 2 && liveBytes() == withStore, "re-entry: store taken again");
  CHECK(haScreensLive() == 1 && haScreenAt(0) && !strcmp(haScreenAt(0)->name, "hall"), "re-entry: the saved screen is back");
  CHECK(haScreensTakeDirty(), "re-entry: the mode repaints");
  turn(true);
  CHECK(g_pubsubSubscribes == 4 && g_pubsubUnsubscribes == 1, "re-entry: screen topic subscribed again (%d)", g_pubsubSubscribes);
  deliver("zone", (const uint8_t*)kScreen, sizeof(kScreen) - 1);   // a retained copy from the broker
  CHECK(haScreensLive() == 2, "re-entry: retained screens land in the store");
  turn(true);
  CHECK(g_pubsubSubscribes == 4, "re-entry: once only");

  // Connected while the store is away: brightness and status only; the screen
  // topic comes with the store.
  turn(false); turn(false);
  CHECK(!haScreensHeld() && g_pubsubUnsubscribes == 2, "reconnect: released again");
  g_staUp = false; turn(false); g_staUp = true;     // the link drops
  CHECK(!mqttConnected(), "reconnect: link down");
  g_pubsubSubscribes = 0;
  g_now += 200000; turn(false);
  CHECK(mqttConnected() && g_pubsubSubscribes == 2, "reconnect: without the screen topic (%d)", g_pubsubSubscribes);
  turn(true); turn(true);
  CHECK(haScreensHeld() && g_pubsubSubscribes == 3 && haScreensLive() == 2, "reconnect: store and topic come back together");

  g_pubsubConnectOk = false;
  boot(s, "", false);
  CHECK(liveBlocks() == 0, "release: off gives everything back");
  LittleFS.onOpen = nullptr; LittleFS.onRemove = nullptr;
}

// Not shown at boot: the store goes back before anything else is taken, and
// comes when Home Assistant is put on screen. No room then: the note says
// memory, the next try is a second later, and it clears when it fits.
static void testTakenLater() {
  Settings s; s.setDefaults();
  mqttBegin(s);
  CHECK(boot(s, "broker.example", false) == HA_STATE_READY, "later: ready");
  haStoreSync(false);
  CHECK(!haScreensHeld() && liveBlocks() == 1 && g_pubsubLive == 1, "later: only the client is kept");
  CHECK(haProblem(true) == nullptr, "later: nothing to report");
  touchEveryPath(s, false, "later, no store");

  g_failIn = 1; g_seen = 0;
  haStoreSync(true);
  CHECK(!haScreensHeld() && g_seen == 1 && liveBlocks() == 1, "later: no room, nothing taken");
  CHECK(!strcmp(haProblem(true), "memory"), "later: Status says memory");
  g_failIn = 0;
  g_now += 500; haStoreSync(true);
  CHECK(g_seen == 1 && !haScreensHeld(), "later: not tried again within the second");
  g_now += 600; haStoreSync(true);
  CHECK(g_seen == 2 && haScreensHeld() && liveBlocks() == 2, "later: taken at the next try");
  CHECK(g_firstSize == kStoreBytes, "later: one block of %zu B", g_firstSize);
  CHECK(haProblem(true) == nullptr, "later: the note is gone");
  // No room, then taken off the screen again: the note goes with the wish.
  haStoreSync(false);
  g_failIn = 1; haStoreSync(true); g_failIn = 0;
  CHECK(!strcmp(haProblem(true), "memory"), "later: short again");
  haStoreSync(false);
  CHECK(haProblem(true) == nullptr && liveBlocks() == 1, "later: not shown, nothing to report");
  boot(s, "", false);
  CHECK(liveBlocks() == 0, "later: off gives everything back");
}

// haScreenFind(): the live index of a slot name — the identity a renderer
// keeps when the live set changes shape (the list is sorted by slot, so
// indexes shift when a screen arrives or expires).
static void testFind() {
  Settings s; s.setDefaults();
  mqttBegin(s);
  boot(s, "", false);
  CHECK(haScreensAlloc(), "find: store taken");
  haScreensBegin();
  static const char kJson[] = "{\"bg\":\"#000000\",\"draw\":[{\"t\":\"text\",\"x\":4,\"y\":4,\"s\":2,\"c\":\"#FFFFFF\",\"v\":\"hi\"}]}";
  haScreensApply("b", (const uint8_t*)kJson, strlen(kJson));
  haScreensApply("a", (const uint8_t*)kJson, strlen(kJson));
  haScreensApply("c", (const uint8_t*)kJson, strlen(kJson));
  CHECK(haScreensLive() == 3, "find: three live screens");
  CHECK(haScreenFind("a") == 0 && haScreenFind("b") == 1 && haScreenFind("c") == 2,
        "find: sorted by slot, indexes 0/1/2, got %d/%d/%d",
        haScreenFind("a"), haScreenFind("b"), haScreenFind("c"));
  CHECK(haScreenFind("zz") == -1, "find: unknown slot is -1");
  // A screen arriving before the current one shifts indexes; the name does not.
  haScreensApply("aa", (const uint8_t*)kJson, strlen(kJson));
  CHECK(haScreenFind("b") == 2, "find: b moved to index 2 after aa arrived, got %d", haScreenFind("b"));
  CHECK(haScreenFind("c") == 3, "find: c moved to index 3, got %d", haScreenFind("c"));
  // Deleting a slot takes it out of the live list.
  haScreensApply("aa", nullptr, 0);
  CHECK(haScreenFind("aa") == -1, "find: deleted slot is -1");
  CHECK(haScreenFind("b") == 1, "find: b back to index 1, got %d", haScreenFind("b"));
  // Expiry drops the screen out of the live list.
  static const char kTtl[] = "{\"ttl\":1,\"bg\":\"#000000\",\"draw\":[{\"t\":\"text\",\"x\":4,\"y\":4,\"s\":2,\"c\":\"#FFFFFF\",\"v\":\"hi\"}]}";
  haScreensApply("d", (const uint8_t*)kTtl, strlen(kTtl));
  CHECK(haScreenFind("d") == 3, "find: d live before its ttl, got %d", haScreenFind("d"));
  g_now += 2000;
  CHECK(haScreenFind("d") == -1, "find: d expired out of the live list");
  CHECK(haScreenFind("b") == 1, "find: b unaffected by d's expiry, got %d", haScreenFind("b"));
  haScreensFree();
  CHECK(liveBlocks() == 0, "find: store given back");
}

int main() {
  setvbuf(stdout, nullptr, _IONBF, 0);   // a crash must not swallow the lines before it
  testOff();
  testReady();
  testStoreFails();
  testClientFails();
  testClientBufferFails();
  testSafeMode();
  testClientWithoutStore();
  testRetryAfterFailure();
  testBeginBeforeStore();
  testColors();
  testStoreRule();
  testSyncWithoutBoot();
  testReleaseAndReentry();
  testTakenLater();
  testFind();
  if (g_failed) {
    printf("ha alloc tests: %d of %d checks FAILED\n", g_failed, g_checks);
    return 1;
  }
  printf("ha alloc tests passed: %d checks\n", g_checks);
  return 0;
}
