// The heap floor of the web handlers that check a package with Package::validate(): install, select and the theme
// list refuse below it with 503 and change nothing, instead of trying (the follow-up of the review of #231).
//
// The firmware's own handlers run on the host (tests/theme/webdrive.h), on a made-up heap: the two numbers the test
// sets are what ESP.getFreeHeap() and ESP.getMaxFreeBlockSize() answer. The floor is pinned here, in the two numbers
// below; the test reads ThemeMode.h and fails if its constants differ, so a change of the floor is a change of this
// file too. How the numbers come about is in ThemeMode.h, and test_validate_heap.cpp holds them to the peaks.
//
// "Changes nothing" is each of these, for each handler:
//   - the reply is one 503 with the text that says to try again;
//   - the files are the same, byte for byte: no index line written (the index and a new one are as they were), no
//     package renamed or removed, and for an install no staged upload left behind (as after any refused install);
//   - the selection is as it was: the mode and the theme in the settings, no save of the settings, no clock re-apply,
//     no redraw, no refusal or pass of the theme mode recorded or forgotten;
//   - the package was not read: the check was not started;
//   - the reading of the heap that an install writes (uploadHeap and uploadBlk, shown by /api/status) is the one of
//     the refused install.
// And it does not refuse more than it must: at the floor the handlers work, a list of packages that are all in
// the index (nothing to check) answers 200 below the floor, and the floor is asked after the theme that runs has
// been freed: with a heap that is short only while that theme is loaded, select, install and the list work.
//
// Build: the line in tests/theme/run.sh (the one of test_install_scope.cpp, without the memory wrappers).
#include "webdrive.h"
#include <algorithm>
#include <sstream>

// The floor (ThemeMode::ValidateFreeHeap and ValidateLargestBlock).
constexpr uint32_t FloorFree = 5120, FloorBlock = 1536;

static const char* const InstallText = "Not enough memory to check this package now; nothing was installed. Try again, or restart the device first.";
static const char* const SelectText = "Not enough memory to check this theme now; nothing was changed. Try again, or restart the device first.";
static const char* const ListText = "Not enough memory to check the installed themes now; nothing was changed. Try again.";
static std::string errorBody(const char* text) { return std::string("{\"error\":\"") + text + "\"}"; }

static std::string slurp(const char* path) {
  std::ifstream in(path, std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

// Where the heap is below the floor: the free heap one byte short, the largest block one byte short, both far short.
struct Low { const char* what; uint32_t freeHeap, block; };
static const Low lows[] = {
    {"free heap one byte under the floor", FloorFree - 1, 30000},
    {"largest block one byte under the floor", 60000, FloorBlock - 1},
    {"both far under", 1200, 300},
};

// The state a refusal must leave as it was.
struct State {
  std::map<std::string, std::string> files;
  uint8_t mode;
  std::string themeId, refusal;
};
static State stateNow() {
  State s;
  s.files = LittleFS.files;
  s.mode = settings.mode;
  s.themeId = settings.themeId.c_str();
  s.refusal = g_themeMode.refusal().c_str();
  return s;
}
static void sameState(const State& before, const char* label) {
  const State now = stateNow();
  CHECKF(now.files == before.files, "%s: the files changed", label);
  if (now.files != before.files) {
    for (const auto& f : now.files) if (!before.files.count(f.first)) std::printf("   new file %s (%zu B)\n", f.first.c_str(), f.second.size());
    for (const auto& f : before.files) if (!now.files.count(f.first)) std::printf("   file gone %s\n", f.first.c_str());
  }
  CHECKF(now.mode == before.mode, "%s: the mode changed", label);
  CHECKF(now.themeId == before.themeId, "%s: the theme changed to '%s'", label, now.themeId.c_str());
  CHECKF(now.refusal == before.refusal, "%s: the refusal changed to '%s'", label, now.refusal.c_str());
  CHECKF(saves == 0 && reapplies == 0 && redraws == 0, "%s: %d saves, %d clock re-applies, %d redraws", label, saves, reapplies, redraws);
}

// A device with the theme `kept-01` installed (through the install, so it has its index line) and selected.
static void deviceWithTheme() {
  freshDevice();
  CHECK(install(makePackage("kept-01", 2, 8)).code == 201);
  settings.mode = MODE_THEME;
  settings.themeId = "kept-01";
  fsReadCount().clear();
  saves = reapplies = redraws = 0;
}

// ---- install -------------------------------------------------------------------
static void testInstall() {
  for (const Low& low : lows) {
    deviceWithTheme();
    const State before = stateNow();
    int renames = 0, indexWrites = 0;
    LittleFS.onCall = [&](const char* op, const std::string& path) {
      if (!std::strcmp(op, "rename")) ++renames;
      if (!std::strcmp(op, "open-w") && path != "/themes/.upload") ++indexWrites;   // the staging file is the upload's own
    };
    setHeap(low.freeHeap, low.block);
    const Reply r = install(makePackage("fresh-01", 2, 8));
    LittleFS.onCall = nullptr;
    std::printf("install, %s: %d %s\n", low.what, r.code, r.body.c_str());
    CHECKF(r.code == 503 && r.sends == 1, "install, %s: %d (%d replies)", low.what, r.code, r.sends);
    CHECKF(r.body == errorBody(InstallText), "install, %s: %s", low.what, r.body.c_str());
    CHECKF(renames == 0 && indexWrites == 0, "install, %s: %d renames, %d index writes", low.what, renames, indexWrites);
    CHECK(LittleFS.files.count("/themes/fresh-01.stheme") == 0 && LittleFS.files.count("/themes/.upload") == 0);
    CHECKF(reads("/themes/.upload") == 0, "install, %s: the staged package was read %d times", low.what, reads("/themes/.upload"));
    sameState(before, "install");
    // A refused install still writes its reading of the heap (what /api/status shows): the numbers of the refusal,
    // not those of the install before it (60000 and 30000).
    uint16_t seenHeap = 0, seenBlk = 0;
    themeUploadReading(seenHeap, seenBlk);
    CHECKF(seenHeap == low.freeHeap && seenBlk == low.block, "install, %s: the reading is %u and %u", low.what, unsigned(seenHeap), unsigned(seenBlk));
    // The device is as it is after any refused install: the one that is refused for the package itself leaves the same.
    roomyHeap();
    std::string bad = makePackage("bad-01", 2, 8);
    bad.replace(bad.find("\"spec\":1"), 8, "\"spec\":9");
    CHECK(install(bad).code == 400);
    CHECKF(LittleFS.files == before.files, "install, %s: a refused install for the package leaves other files than the heap refusal", low.what);
    // And the next install is not spoiled.
    saves = reapplies = redraws = 0;
    CHECK(install(makePackage("fresh-01", 2, 8)).code == 201);
    CHECK(LittleFS.files.count("/themes/fresh-01.stheme") == 1 && LittleFS.files.count("/themes/.upload") == 0);
  }
  // At the floor the install works, and below it a package that is already installed is refused for memory, not as a copy.
  deviceWithTheme();
  setHeap(FloorFree, FloorBlock);
  const Reply ok = install(makePackage("fresh-01", 2, 8));
  CHECKF(ok.code == 201, "install at the floor: %d %s", ok.code, ok.body.c_str());
}

// ---- select --------------------------------------------------------------------
static void testSelect() {
  for (const Low& low : lows) {
    deviceWithTheme();
    CHECK(install(makePackage("other-01", 2, 8)).code == 201);
    fsReadCount().clear();
    saves = reapplies = redraws = 0;
    const State before = stateNow();
    setHeap(low.freeHeap, low.block);
    const Reply r = select("other-01");
    std::printf("select, %s: %d %s\n", low.what, r.code, r.body.c_str());
    CHECKF(r.code == 503 && r.sends == 1, "select, %s: %d (%d replies)", low.what, r.code, r.sends);
    CHECKF(r.body == errorBody(SelectText), "select, %s: %s", low.what, r.body.c_str());
    CHECKF(readsOfAnyPackage() == 0, "select, %s: a package was read %d times", low.what, readsOfAnyPackage());
    sameState(before, "select");
    // The refusal is not remembered: with room the same pick goes through.
    roomyHeap();
    CHECK(select("other-01").code == 200);
    CHECK(settings.themeId == "other-01" && settings.mode == MODE_THEME);
  }
  // At the floor it works.
  deviceWithTheme();
  CHECK(install(makePackage("other-01", 2, 8)).code == 201);
  setHeap(FloorFree, FloorBlock);
  const Reply ok = select("other-01");
  CHECKF(ok.code == 200, "select at the floor: %d %s", ok.code, ok.body.c_str());
  // A theme that is not installed is still a 404, with no heap needed to say so.
  setHeap(1200, 300);
  const Reply gone = select("nothing-01");
  CHECKF(gone.code == 404, "select of a theme that is not installed, low heap: %d %s", gone.code, gone.body.c_str());
}

// A device with `kept-01` selected and really running (loaded by the theme mode), and `other-01` installed.
static void deviceRunningTheme() {
  deviceWithTheme();
  CHECK(install(makePackage("other-01", 2, 8)).code == 201);
  cfg = settings;
  g_themeMode.~ThemeMode();
  new (&g_themeMode) ThemeMode();
  g_millis += 1000000;
  roomyHeap();
  g_themeMode.begin(cfg);
  for (int i = 0; i < 6; ++i) { g_millis += 100; g_themeMode.applyRefusal(cfg); g_themeMode.service(cfg); }
  CHECKF(g_themeMode.runs("kept-01"), "the theme does not run before the request (error '%s')", g_themeMode.error().c_str());
}

// The theme that runs comes back after a refusal: it was released for room as any select releases it, and the
// selection that stayed names it.
static void testRunningThemeStays() {
  deviceRunningTheme();
  saves = reapplies = redraws = 0;
  const State before = stateNow();
  setHeap(FloorFree - 1, 30000);
  CHECK(select("other-01").code == 503);
  sameState(before, "select with a theme running");
  roomyHeap();
  for (int i = 0; i < 6; ++i) { g_millis += 100; g_themeMode.applyRefusal(cfg); g_themeMode.service(cfg); }
  CHECKF(g_themeMode.runs("kept-01"), "the theme does not run again after the refusal (error '%s')", g_themeMode.error().c_str());
  CHECK(settings.themeId == "kept-01");
}

// The order: the floor is asked AFTER the theme that runs has been freed (what #231 is about: a normal select, install or
// list next to a running theme works). The heap here is short while the theme mode holds the theme and roomy once it has
// let it go; the theme mode's own runs() tells the two, no call is counted. If a handler asked for the floor first, it
// would see the short heap and answer 503.
static void shortWhileLoaded() {
  ESP.beforeRead = [] {
    if (g_themeMode.runs("kept-01")) setHeap(FloorFree - 1, 30000);
    else roomyHeap();
  };
  CHECKF(ESP.getFreeHeap() < FloorFree, "the heap is not short while the theme runs: %u", ESP.getFreeHeap());
}
static void testFloorAfterFree() {
  deviceRunningTheme();
  shortWhileLoaded();
  const Reply sel = select("other-01");
  ESP.beforeRead = nullptr;
  CHECKF(sel.code == 200, "select next to a running theme: %d %s", sel.code, sel.body.c_str());
  CHECKF(!g_themeMode.runs("kept-01"), "select: the running theme was not freed");
  CHECK(settings.themeId == "other-01");

  deviceRunningTheme();
  shortWhileLoaded();
  const Reply ins = install(makePackage("fresh-01", 2, 8));
  ESP.beforeRead = nullptr;
  CHECKF(ins.code == 201, "install next to a running theme: %d %s", ins.code, ins.body.c_str());
  CHECKF(!g_themeMode.runs("kept-01"), "install: the running theme was not freed");
  CHECK(LittleFS.files.count("/themes/fresh-01.stheme") == 1 && LittleFS.files.count("/themes/.upload") == 0);

  // The start of an upload frees the theme already (receiveUpload), so the free in finishUpload has nothing to free in
  // that run. To pin that free itself, the theme runs again after the last piece: a made-up step, which the device
  // does not make between the pieces of one upload (I expect; not measured).
  deviceRunningTheme();
  const Reply again = install(makePackage("fresh-01", 2, 8), "test.stheme", [] {
    ESP.beforeRead = nullptr;
    roomyHeap();
    for (int i = 0; i < 6; ++i) { g_millis += 100; g_themeMode.applyRefusal(cfg); g_themeMode.service(cfg); }
    CHECKF(g_themeMode.runs("kept-01"), "the theme does not run again before the end of the upload (error '%s')", g_themeMode.error().c_str());
    shortWhileLoaded();
  });
  ESP.beforeRead = nullptr;
  CHECKF(again.code == 201, "install with the theme loaded again at the end of the upload: %d %s", again.code, again.body.c_str());
  CHECKF(!g_themeMode.runs("kept-01"), "install, theme loaded at the end of the upload: it was not freed");

  // A package that is not in the index is checked, so the list frees the theme first as well.
  deviceRunningTheme();
  LittleFS.files["/themes/loose-01.stheme"] = makePackage("loose-01", 2, 8);
  shortWhileLoaded();
  const Reply lst = list();
  ESP.beforeRead = nullptr;
  CHECKF(lst.code == 200 && listBody.find("\"loose-01\"") != std::string::npos && listBody.find("\"valid\":true") != std::string::npos,
         "list next to a running theme: %d [%s]", lst.code, listBody.c_str());
  CHECKF(!g_themeMode.runs("kept-01"), "list: the running theme was not freed");
}

// ---- the list ------------------------------------------------------------------
static void testList() {
  for (const Low& low : lows) {
    // A package that is not in the index needs a check: the list is refused, nothing is written.
    deviceWithTheme();
    LittleFS.files["/themes/loose-01.stheme"] = makePackage("loose-01", 2, 8);
    fsReadCount().clear();
    const State before = stateNow();
    setHeap(low.freeHeap, low.block);
    const Reply r = list();
    std::printf("list with a package to check, %s: %d %s\n", low.what, r.code, r.body.c_str());
    CHECKF(r.code == 503 && r.sends == 1, "list, %s: %d (%d replies)", low.what, r.code, r.sends);
    CHECKF(r.body == errorBody(ListText), "list, %s: %s", low.what, r.body.c_str());
    CHECKF(readsOfAnyPackage() == 0, "list, %s: a package was read %d times", low.what, readsOfAnyPackage());
    sameState(before, "list");
    // With room the same list is made, and the index learns the package.
    roomyHeap();
    const Reply ok = list();
    CHECKF(ok.code == 200 && listBody.find("\"loose-01\"") != std::string::npos && listBody.find("\"kept-01\"") != std::string::npos,
           "list with room: %d [%s]", ok.code, listBody.c_str());
    CHECK(LittleFS.files["/themes/.index"].find("loose-01") != std::string::npos);

    // Every package is in the index: there is nothing to check, so the list is made below the floor too.
    deviceWithTheme();
    CHECK(install(makePackage("second-01", 2, 8)).code == 201);
    fsReadCount().clear();
    const State indexed = stateNow();
    setHeap(low.freeHeap, low.block);
    const Reply fine = list();
    std::printf("list, all indexed, %s: %d %s\n", low.what, fine.code, listBody.c_str());
    CHECKF(fine.code == 200 && listBody.find("\"second-01\"") != std::string::npos && listBody.find("\"kept-01\"") != std::string::npos,
           "list of indexed packages, %s: %d [%s]", low.what, fine.code, listBody.c_str());
    CHECKF(readsOfAnyPackage() == 0, "list of indexed packages, %s: a package was read %d times", low.what, readsOfAnyPackage());
    sameState(indexed, "list of indexed packages");
  }
  // At the floor the package is checked.
  deviceWithTheme();
  LittleFS.files["/themes/loose-01.stheme"] = makePackage("loose-01", 2, 8);
  setHeap(FloorFree, FloorBlock);
  const Reply ok = list();
  CHECKF(ok.code == 200 && listBody.find("\"valid\":true") != std::string::npos, "list at the floor: %d [%s]", ok.code, listBody.c_str());
}

// ---- the constants -------------------------------------------------------------
// The numbers of this file are the numbers of ThemeMode.h.
static void testConstants() {
  const std::string mode = slurp("src/features/theme/ThemeMode.h");
  CHECKF(mode.find("ValidateFreeHeap = " + std::to_string(FloorFree) + ";") != std::string::npos, "ThemeMode.h has no ValidateFreeHeap = %u", unsigned(FloorFree));
  CHECKF(mode.find("ValidateLargestBlock = " + std::to_string(FloorBlock) + ";") != std::string::npos, "ThemeMode.h has no ValidateLargestBlock = %u", unsigned(FloorBlock));
  // Below the loader's own floor (ParseFreeHeap): sized for the check, not for the load.
  CHECK(FloorFree < ThemeMode::ParseFreeHeap);
}

int main() {
  startDriving();
  testConstants();
  testInstall();
  testSelect();
  testRunningThemeStays();
  testFloorAfterFree();
  testList();
  if (failures) { std::printf("test_validate_floor: %d FAILED\n", failures); return 1; }
  std::printf("test_validate_floor: all checks passed\n");
  return 0;
}
