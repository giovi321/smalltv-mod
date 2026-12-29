#pragma once
#include "config.h"
#if WITH_THEME
#include "Mode.h"
#include "ThemeConsent.h"
#include "ThemePackage.h"
#include "ThemeData.h"
#include "ThemeMargin.h"
#include "ThemeRefusal.h"
#include "ThemeSelection.h"
#include <LittleFS.h>
#include <memory>
#include <vector>

class ThemeFile : public smalltv::Source {
 public:
  bool open(const String& path) {
    file_ = LittleFS.open(path, "r");
    return bool(file_);
  }
  uint32_t size() const override { return file_ ? file_.size() : 0; }
  bool read(uint32_t offset, void* dest, size_t count) override {
    return file_ && file_.seek(offset) && file_.read(static_cast<uint8_t*>(dest), count) == count;
  }
  void pause() override { yield(); }
 private:
  File file_;
};
class ThemeMode : public DisplayMode {
 public:
  const char* id() const override { return "theme"; }
  uint8_t modeConst() const override { return MODE_THEME; }
  void begin(const Settings&) override;
  void service(const Settings&) override;
  void invalidate(const Settings&) override;
  void wake(const Settings&) override {
    ticking_ = false;  // leave time spent in other modes out of the rotation
    engine_.invalidate();
    messageDrawn_ = false;
  }
  // The load error, or when there is none the text of a refusal for lack of
  // memory (GET /api/themes shows it).
  const String& error() const { return error_.length() ? error_ : refusal_; }
  // What parsing a package needs: its peak heap (tests/theme/test_memory.cpp
  // holds the examples to 5 KB) plus about 1 KB that the network code may
  // claim meanwhile, and blocks of up to 1 KB (the same test's
  // largest-request limit) with some slack.
  static constexpr uint32_t ParseFreeHeap = 6144;
  static constexpr uint32_t ParseLargestBlock = 1536;
  // What the web handlers that only check a package (install, select, the
  // theme list and the grant of the device location: Package::validate()) need,
  // below which they answer 503 and change nothing. Not the numbers above: validate() keeps one layer at a
  // time, and the load needs up to 3.3 times as much (the 40 x 128 package:
  // 12,416 B against 3,712 B), so those would refuse a package that the check
  // reads. The free heap is the largest need of the four routes among the
  // bundled themes, the 26 x 128, 32 x 65 and 40 x 128 packages, the made-up
  // ones and those with location sources (3,952 B, the grant on the 36 show
  // rules in 9 layers: the 3,824 B of validate() and the 128 B of the summary
  // the grant keeps on the heap; the others need what validate() needs; host
  // count, the ESP8266's charge for a block) plus 1 KB for what the network
  // code may claim meanwhile, as ParseFreeHeap allows; rounded up to 5,120 B
  // (144 B over). The longest hosts, 4 x 96 B, peak at 3,472 B in the grant. The largest
  // block is the largest block the check asks for (1,024 B) plus 512 B.
  // tests/theme/test_validate_heap.cpp holds both to those peaks and
  // tests/theme/test_validate_floor.cpp holds the handlers to the numbers.
  // Packages the format allows but no theme needs (256 files of their own,
  // or 4 sources of 8 fields with long paths) need up to 9.6 KB: the check
  // answers them with its own memory error, as before.
  static constexpr uint32_t ValidateFreeHeap = 5120;
  static constexpr uint32_t ValidateLargestBlock = 1536;
  // Frees the loaded theme when the heap is short of what a web request needs,
  // so the request does not run out of memory next to it; on the ESP8266 a
  // theme and a second package parse do not fit together (issue #30). With
  // enough heap it does nothing. The selection, the fetched values and the
  // fetch schedule stay: the next service() call loads the theme again and
  // repaints it with the same values, and no source is fetched early.
  void release(uint32_t needFree = ParseFreeHeap, uint32_t needLargestBlock = ParseLargestBlock);
  // True while the theme `id` is loaded: its package is open and not released.
  bool runs(const char* id) const { return package_ && loadedId_ == id; }
  // DisplayMode::freeForRequest(), before a settings read, save or import.
  // A save needs about 7 KB of heap (#35's measurement on a SmallTV-Ultra)
  // plus the same 1 KB of network slack as ParseFreeHeap, and builds a
  // 2.4 KB settings document, next to a heap copy of the previous settings
  // (SettingsTransaction.h; 1,060 B on the ESP8266, 1,280 B allowed here).
  // On the ESP8266 with a theme running that is not free, so the theme is
  // released; on the ESP32 boards it always is, and the theme stays.
  // Reserve four rounded-up copies of the largest rotation list for
  // the request, parsed JSON, transaction snapshot and save document.
  static constexpr uint32_t ListBudget = 800;  // 783 characters, terminator and allocator overhead
  static constexpr uint32_t RequestFreeHeap = 8192 + 1280 + 4 * ListBudget;
  static constexpr uint32_t RequestLargestBlock = 3072 + ListBudget;
  void freeForRequest() override { release(RequestFreeHeap, RequestLargestBlock); }
  // The refusal for lack of memory (ThemeMargin.h), "" when there is none. It
  // lives in RAM only: not in the settings, and it survives unload() because
  // the settings fix that follows a refusal changes the selection.
  const String& refusal() const { return refusal_; }
  // The mode and theme the select request replaced, kept until the theme is
  // loaded: a refusal puts them back (ThemeRefusal.h).
  // While an earlier pick still waits to be saved, the previous theme stays
  // the last one that passed: a refusal of this pick must not save the earlier one.
  void rememberPrevious(uint8_t mode, const String& id) {
    if (hasPrev_ && pending_.pending()) return;
    hasPrev_ = true;
    prevMode_ = mode;
    prevId_ = id;
  }
  // An install or delete of the theme `id` lets it try again: its pass is
  // forgotten, and the refusal is cleared if it was that theme's. Any other
  // theme's refusal and pass stay (installing an unrelated theme must not turn
  // the running theme's next reload into a first load). The user's switch for the
  // device location is that theme's too: a package that is installed or removed
  // is a new one, and asks again.
  void forgetRefusal(const char* id) {
    passedTheme_.forget(id);
    const int slot = faceIndex(id, strlen(id));
    if (slot >= 0) faces_[slot] = Face();
    if (refusedId_ == id) { refusal_ = ""; refusedId_ = ""; }
    locationConsent_.set(id, false);
  }
  // The theme IDs the user has allowed to send the device location (ThemeConsent.h). A
  // "location" data source is fetched only for a theme in this set; refreshData() asks it each time
  // such a source is due, and looks again every 5 s at one it skipped, so a change counts within
  // seconds.
  smalltv::LocationConsent& locationConsent() { return locationConsent_; }
  // A new select of `id`: whatever refusal is shown goes (the selection moved
  // on), and the picked theme's next load is a first load.
  void clearRefusal(const char* id) {
    refusal_ = "";
    refusedId_ = "";
    passedTheme_.forget(id);
  }
  // The load of the picked theme passed, but the save of the setting failed
  // (appThemeAccepted in main.cpp): say so in /api/themes and /api/status. The
  // old setting stays in flash, and comes back at the next boot. The theme
  // runs, so the web UI words this text apart from a refusal (webui.html,
  // themeNote); it matches on this exact text.
  void saveFailed() {
    refusal_ = F("could not save the selected theme");
    refusedId_ = "";
  }
  // The select request picked this theme but did not save the setting: it is
  // saved once the theme has loaded and passed the memory check, so a crash
  // during the first load does not bring the theme back at the next boot
  // (ThemeSelection.h).
  void saveAfterLoad(const String& id) { pending_.pick(id.c_str()); }
  // main.cpp's loop() calls this at the top, before the active mode's
  // service(), on every board. When the pick has loaded and passed, service()
  // only asks for the save (acceptSelection): the save is deep (about 2.2 KB of
  // stack through LittleFS), so it does not run under service()'s frame. Here
  // it runs once, if the live selection is still that theme and no newer pick
  // waits (a request may have run in between).
  void applyAccepted(const Settings& s);
#if defined(SMALLTV_FAMILY_ESP8266)
  // main.cpp's loop() calls this before the active mode's service(). A refusal
  // inside service() only drops the theme and asks for the settings fix here:
  // the fix saves the settings (about 2.2 KB of stack through LittleFS), and
  // doing that under service()'s own 496 B frame put the chain at about 3.1 KB.
  void applyRefusal(const Settings& s);
#endif
 private:
  void unload();
  void showLoadError();
  bool prepareRotation(const ThemeRotation& rotation, uint16_t slot);
  static constexpr uint16_t NoSlot = UINT16_MAX;
  uint16_t clockSlot_ = NoSlot;
  uint32_t lastTick_ = 0, visibleMs_ = 0;
  // One bounded entry per selected ID. Keep deadlines, never a second
  // engine, package or set of user data. No table when rotation is off.
  struct Face {
    uint32_t due[smalltv::MaxDataSources] = {};
    uint8_t tries[smalltv::MaxDataSources] = {};
    bool passed = false;
  };
  String order_;
  std::unique_ptr<Face[]> faces_;
  int faceIndex(const char* id, size_t length) const {
    const char* p = order_.c_str();
    for (int i = 0; *p; ++i) {
      size_t n = strcspn(p, ",");
      if (n == length && !memcmp(p, id, n)) return i;
      p += n + (p[n] != 0);
    }
    return -1;
  }
  bool setOrder(const String& ids);
  uint8_t face_ = 0, faceCount_ = 0;
  uint16_t seconds_ = 0;
  bool synced_ = false;
  uint8_t failures_ = 0, memoryWaits_ = 0;
  bool rotating_ = false, ticking_ = false, backingOff_ = false;
  void refreshData(const Settings& s);
  void acceptSelection(const Settings& s);
  void dropPackage();   // what release() frees: the package, the file and the engine's theme
#if defined(SMALLTV_FAMILY_ESP8266)
  bool refusedBeforeBuild(smalltv::Theme& theme);   // true: the theme was refused and dropped
  bool checkMargin();   // true: the theme was refused and dropped
  void refuseForMemory(bool beforeBuild);
  smalltv::MarginWatch marginWatch_;
  bool fetchWatched_ = false;   // the first fetched values of this load restarted the watch
  bool refusalPending_ = false;   // a refusal waits for applyRefusal()
#endif
  smalltv::LocationConsent locationConsent_;
  smalltv::PendingSelection pending_;
  // Which theme passed its memory check since the boot: a refusal of its
  // reload leaves the settings alone (ThemeRefusal.h). Survives unload().
  smalltv::PassedTheme passedTheme_;
  // A reload that the memory check refused waits here, then tries again.
  smalltv::LoadRetry retry_;
  bool hasPrev_ = false;
  uint8_t prevMode_ = 0;
  String prevId_;
  String refusal_, refusedId_;
  smalltv::Engine engine_;
  std::unique_ptr<ThemeFile> file_;
  std::unique_ptr<smalltv::Package> package_;
  String loadedId_, error_;
  std::vector<uint32_t> dataNextMs_;
  // Per source: 0 = never started, else 1 + failures in a row (fetchWaitMs).
  std::vector<uint8_t> dataTries_;
  smalltv::DataRequests dataRequests_;
  smalltv::DataAges dataAges_;
  size_t dataCursor_ = 0;
  int8_t wifi_ = -1;   // the `device.wifi` the engine has: 1 connected, 0 not, -1 not told yet
  // Set by release(): the next load of the same theme keeps the data state.
  bool keepData_ = false;
  bool attempted_ = false, messageDrawn_ = false;
  bool acceptPending_ = false;   // a pick passed: applyAccepted() saves it
};
extern ThemeMode g_themeMode;
#endif
