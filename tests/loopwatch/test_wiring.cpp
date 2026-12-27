// The loop watch is wired where it matters. The timers and the restart cannot
// run here, so this reads the sources (line endings dropped, so a Windows
// checkout reads the same): a check on the wiring and on the order of steps,
// not on the behaviour (test_loopwatch.cpp holds that).
// c++ -std=c++11 -Wall -Wextra -Werror -g tests/loopwatch/test_wiring.cpp -o /tmp/smalltv-loopwatch-wiring && /tmp/smalltv-loopwatch-wiring
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static std::string slurp(const char* path) {
  std::ifstream f(path);
  std::stringstream ss;
  ss << f.rdbuf();
  std::string s = ss.str();
  s.erase(std::remove(s.begin(), s.end(), '\r'), s.end());
  return s;
}
// The text from the first `start` to the next "\n}\n" (the end of a function).
static std::string body(const std::string& src, const std::string& start, size_t from = 0) {
  size_t a = src.find(start, from);
  if (a == std::string::npos) return "";
  size_t b = src.find("\n}\n", a);
  return src.substr(a, b == std::string::npos ? std::string::npos : b - a);
}
static const size_t npos = std::string::npos;
static size_t at(const std::string& s, const std::string& needle, size_t from = 0) { return s.find(needle, from); }
static bool has(const std::string& s, const std::string& needle) { return s.find(needle) != npos; }

int main() {
  const std::string mainc = slurp("src/main.cpp");
  const std::string plat = slurp("src/Platform.cpp");
  const std::string web = slurp("src/WebPortal.cpp");
  CHECK(!mainc.empty() && !plat.empty() && !web.empty());

  // setup(): the watch is armed last, after the Wi-Fi connect, the boot
  // update and the start screen, with the web portal's busy check.
  const std::string setup = body(mainc, "void setup() {");
  CHECK(!setup.empty());
  const size_t arm = at(setup, "platformLoopWatchBegin(webPortalBusy);");
  CHECK(arm != npos);
  CHECK(at(setup, "netBegin(") < arm && at(setup, "webPortalBegin(") < arm && at(setup, "delay(3500)") < arm);
  CHECK(at(setup, "otaBootUpdate(") < arm);

  // loop(): the beat is the first thing of every pass, before any early return.
  const std::string loop = body(mainc, "void loop() {");
  CHECK(!loop.empty());
  const size_t beat = at(loop, "platformLoopBeat();");
  CHECK(beat != npos);
  CHECK(beat < at(loop, "netLoop();") && beat < at(loop, "return;"));
  size_t beats = 0;
  for (size_t p = at(mainc, "platformLoopBeat()"); p != npos; p = at(mainc, "platformLoopBeat()", p + 1)) beats++;
  CHECK(beats == 1);
  // the stage marks sit right before the calls they name
  const char* marks[][2] = {{"LOOP_STAGE_NET", "netLoop();"}, {"LOOP_STAGE_WEB", "webPortalLoop();"},
                            {"LOOP_STAGE_WG", "wgService("}, {"LOOP_STAGE_MQTT", "mqttLoop();"},
                            {"LOOP_STAGE_TCP", "tcpOrphansService();"}, {"LOOP_STAGE_CLOCK", "clockService("},
                            {"LOOP_STAGE_THEME_SAVE", "applyAccepted("}, {"LOOP_STAGE_NOTIFY", "g_notifyMode.service("},
                            {"LOOP_STAGE_MODE, m->modeConst()", "m->service("}, {"LOOP_STAGE_BUTTON", "buttonService();"}};
  for (auto& m : marks) {
    const size_t a = at(loop, std::string("platformLoopStage(") + m[0]);
    const size_t b = at(loop, m[1]);
    if (!(a != npos && b != npos && a < b)) std::printf("stage %s not before %s\n", m[0], m[1]);
    CHECK(a != npos && b != npos && a < b);
  }

  // The busy check: uploads, firmware writes and the GitHub check and update.
  const std::string busy = body(web, "bool webPortalBusy() {");
  CHECK(has(busy, "server.uploadInProgress()") && has(busy, "Update.isRunning()") && has(busy, "g_otaBusy"));
  const std::string check = body(web, "static void handleCheckUpdate() {");
  CHECK(at(check, "g_otaBusy = true;") < at(check, "otaCheckLatest(") &&
        at(check, "otaCheckLatest(") < at(check, "g_otaBusy = false;") && at(check, "g_otaBusy = false;") != npos);
  const std::string wl = body(web, "void webPortalLoop() {");
  const size_t on = at(wl, "g_otaBusy = true;"), off = at(wl, "g_otaBusy = false;");
  CHECK(on != npos && off != npos && on < at(wl, "otaCheckLatest(") && on < at(wl, "otaUpdateFromGitHub(") &&
        at(wl, "otaUpdateFromGitHub(") < off);

  // The rain tile: the download and each decode pass ask for their time.
  const std::string rain = slurp("src/features/rain/RainClient.cpp");
  const std::string frame = body(rain, "static bool fetchFrame(");
  CHECK(at(frame, "platformLoopExtend(2UL * s.httpTimeout + RAIN_TILE_DEADLINE_MS);") < at(frame, "http.GET()"));
  CHECK(at(rain, "platformLoopExtend(RAIN_DECODE_MAX_MS);") < at(rain, "S->passStartMs = millis();"));
  CHECK(at(rain, "platformLoopExtend(RAIN_DECODE_MAX_MS);") != npos);

  // ESP8266: the record before the restart, system_restart() from the timer
  // (not ESP.restart(), whose esp_suspend() is for the loop's own context),
  // ESP.reset() if the first did not take, and the timer at LOOP_WATCH_TICK_MS.
  const size_t esp8266 = at(plat, "#else  // ESP8266");
  CHECK(esp8266 != npos);
  const std::string tick8 = body(plat, "static void watchTick(void*) {", esp8266);
  CHECK(!tick8.empty());
  CHECK(at(tick8, "s_watch.stalled(now, busy)") < at(tick8, "crashRecordWatch(reason);"));
  CHECK(at(tick8, "s_lowHeap.low(now, ESP.getFreeHeap(), s_watch.armed(), busy)") < at(tick8, "crashRecordWatch(reason);"));
  CHECK(at(tick8, "reason = CRASH_RST_LOW_MEMORY;") != npos && at(tick8, "reason = CRASH_RST_LOOP_STALL;") != npos);
  CHECK(at(tick8, "crashRecordWatch(reason);") < at(tick8, "system_restart();"));
  CHECK(at(tick8, "s_watchFired = true;") < at(tick8, "system_restart();"));
  CHECK(at(tick8, "if (s_watchFired) { ESP.reset(); return; }") < at(tick8, "s_watch.stalled("));
  CHECK(at(tick8, "const bool busy = s_watchBusy && s_watchBusy();") < at(tick8, "s_watch.stalled("));
  CHECK(!has(tick8, "ESP.restart()"));
  CHECK(has(body(plat, "void platformLoopWatchBegin(bool (*busy)()) {", esp8266), "os_timer_arm(&s_watchTimer, LOOP_WATCH_TICK_MS, true)"));
  const std::string rec8 = body(plat, "static void crashRecordWatch(uint8_t reason) {");
  CHECK(has(rec8, "crashFillHead(r, reason, 0, 0, 0,"));
  CHECK(has(rec8, "s_lows.heap()") && has(rec8, "ESP.getMaxFreeBlockSize()"));
  CHECK(has(rec8, "loopTraceWords(") && has(rec8, "g_pcont->sp_suspend"));
  CHECK(at(rec8, "r.where = crashWhere(") < at(rec8, "crashSealBlock(") && at(rec8, "crashSealBlock(") < at(rec8, "crashStore(r)"));
  CHECK(!has(rec8, "String") && !has(rec8, "new ") && !has(rec8, "malloc"));
  // the crash callback keeps the stage too, inside the checked bytes (before the first store)
  const std::string cb = body(plat, "extern \"C\" void custom_crash_callback(");
  CHECK(at(cb, "r.where = crashWhere(g_loopStage, g_loopStageMode);") < at(cb, "crashStore(r)"));
  // the reader passes it on
  const std::string get8 = body(plat, "bool platformCrashRecordGet(PlatformCrashRecord& out) {\n", esp8266);
  CHECK(has(get8, "out.stage     = uint8_t(r.where);") && has(get8, "out.stageMode = uint8_t(r.where >> 8);"));

  // ESP32: an esp_timer, the record in .noinit memory, then esp_restart().
  const std::string e32 = plat.substr(0, esp8266);
  CHECK(has(e32, "static __NOINIT_ATTR CrashRtc s_rec;"));
  const std::string tick32 = body(e32, "static void watchTick(void*) {");
  CHECK(has(tick32, "r.rstReason   = reason;"));
  CHECK(has(tick32, "reason = CRASH_RST_LOOP_STALL;") && has(tick32, "reason = CRASH_RST_LOW_MEMORY;"));
  CHECK(has(tick32, "s_lowHeap.low(now, ESP.getFreeHeap(), s_watch.armed(), busy)"));
  CHECK(has(tick32, "ESP.getMaxAllocHeap()") && has(tick32, "r.flags     = CRASH_DETAIL;"));
  CHECK(at(tick32, "r.check = crashCheck(r);") < at(tick32, "s_rec = r;") && at(tick32, "s_rec = r;") < at(tick32, "esp_restart();"));
  const std::string begin32 = body(e32, "void platformLoopWatchBegin(bool (*busy)()) {");
  CHECK(has(begin32, "esp_timer_start_periodic(timer, uint64_t(LOOP_WATCH_TICK_MS) * 1000)"));
  CHECK(has(begin32, "ESP_TIMER_TASK"));
  CHECK(has(e32, "void platformCrashRecordClear() { memset(&s_rec, 0, sizeof(s_rec)); }"));

  if (failures) { std::printf("%d loop watch wiring check(s) failed\n", failures); return 1; }
  std::printf("loop watch wiring tests passed\n");
  return 0;
}
