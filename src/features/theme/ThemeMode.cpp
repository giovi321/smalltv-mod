#include "ThemeMode.h"
#if WITH_THEME
#include "Clock.h"
#include "Gfx.h"
#include "Platform.h"
#include "WifiReserve.h"
#include "ThemeDataClient.h"
#include "ThemeFootprint.h"
#include <Arduino_GFX_Library.h>
#include <font/glcdfont.h>
#include <algorithm>

ThemeMode g_themeMode;
// main.cpp: saves the settings once a theme picked in the web UI has loaded
// and passed (ThemeSelection.h). On every board.
extern void appThemeAccepted();
#if defined(SMALLTV_FAMILY_ESP8266)
// main.cpp: puts the settings right after a refusal and saves them. The
// history says whether the refused load was a reload of a theme that passed:
// then the settings stay (ThemeRefusal.h).
extern void appThemeRefused(smalltv::PassedTheme& history, bool hasPrev, uint8_t prevMode, const String& prevId, const String& refusedId);
#endif
namespace {
// Adapts the portable engine's Display interface to this device's actual
// panel: glyphColumn() reads the built-in font from flash (PROGMEM), and
// row() applies the usual panel color tint before handing the row to the
// GFX driver. yield() every 16 rows keeps a large dirty region from starving
// WiFi/other tasks during a long render.
class Panel : public smalltv::Display {
 public:
  uint8_t glyphColumn(uint8_t c, uint8_t col) const override {
    return pgm_read_byte(font + unsigned(c) * 5 + col);
  }
  void row(int x, int y, const uint16_t* pixels, int count) override {
    uint16_t tinted[240];
    for (int i = 0; i < count; ++i) tinted[i] = gfxTint(pixels[i]);
    gfxDev()->draw16bitRGBBitmap(x, y, tinted, count, 1);
    if ((y & 15) == 15) yield();
  }
};
// What a load needs before it starts: a package parse (ThemeMode.h). A failed
// allocation mid-load restarts the ESP8266, so a load that would not fit
// waits instead.
constexpr uint32_t LoadFreeHeap = ThemeMode::ParseFreeHeap;
constexpr uint32_t LoadLargestBlock = ThemeMode::ParseLargestBlock;
const char* const WaitingForMemory = "Waiting for free memory";
}
void ThemeMode::begin(const Settings& s) {
  // The theme the settings hold now passed and was saved in an earlier boot: a
  // watch that refuses it in this boot makes it wait (ThemeRefusal.h).
  passedTheme_.heldAtBoot(s.themeId.c_str());
  LittleFS.mkdir("/themes");
  // An interrupted install leaves its staging file behind; boot is the one
  // point it is safe to remove without racing a request in progress.
  LittleFS.remove("/themes/.upload");
}
// Drops every bit of state for the currently loaded theme -- the open
// package/file, any in-flight or fetched data, and the engine itself -- so
// the next service() call starts a clean load from scratch.
void ThemeMode::unload() {
  dataRequests_.cancel();
  dataRequests_.take();
  package_.reset();
  file_.reset();
  dataNextMs_.clear();
  dataTries_.clear();
  engine_.dropValues();   // the list and its block: the next theme starts with no value
  dataAges_.reset(0);
  dataCursor_ = 0;
  engine_.setTheme(smalltv::Theme{}, millis());
  loadedId_ = "";
  attempted_ = messageDrawn_ = keepData_ = false;
  error_ = "";
  retry_.cancel();   // a wait belongs to the theme that was loaded, not to the next one
  acceptPending_ = false;   // so does a save that was due for it
#if defined(SMALLTV_FAMILY_ESP8266)
  marginWatch_.drop();   // the time kept for a released theme is not the next theme's
#endif
}
// Frees what a loaded theme holds and keeps what the next load of the same
// theme reuses (the fetched values and the fetch schedule, keepData_).
// A fetch in flight is dropped; its source is still due, so the reload
// fetches it again.
__attribute__((noinline)) void ThemeMode::dropPackage() {
  dataRequests_.cancel();
  dataRequests_.take();
  package_.reset();
  file_.reset();
  // The engine's list of fetched values stays: it is the data the reload reuses (keepData_).
  engine_.setTheme(smalltv::Theme{}, millis());
  // The flag "message drawn" stays: dropping a package draws nothing, so a
  // message on the screen is still there (a retry that is refused again does
  // not draw it twice).
  // What the theme drew over it is noted where it is drawn (service()).
  attempted_ = false;
  keepData_ = true;
}
void ThemeMode::release(uint32_t needFree, uint32_t needLargestBlock) {
  if (!package_ || (ESP.getFreeHeap() >= needFree && platformMaxFreeBlock() >= needLargestBlock)) return;
#if defined(SMALLTV_FAMILY_ESP8266)
  marginWatch_.interrupt(millis());   // a watch that is not over goes on at the reload
#endif
  dropPackage();
}
// Collects a finished fetch (if any) and, with at most one request in flight
// at a time, starts the next source whose interval has elapsed, round-robin
// over sources so no single slow/failing one starves the others.
void ThemeMode::refreshData() {
  const auto& sources = engine_.theme().data;
  // The "<source>.age" values (DataAges): move the ages on, and a fetch that
  // just ended sets or leaves its source's age. millis() only; no wall clock.
  dataAges_.tick(millis());
  // `changed`: a fetch was applied or an age moved (the memory watch looks at that).
  // `differs`: a text is new or changed (collectFetch only adds and changes), or an age value is new,
  // changed or removed (DataAges::publish); the engine must look at its list again.
  bool changed = false, differs = false;
  if (auto result = dataRequests_.take()) {
    // The first values of a load: the list becomes one block of exactly the slots the theme can
    // fill. Not at load time: a fetch may fail, and a block made then would be held from the first
    // frame on (the memory watch looks at those frames) for nothing. Push_back alone would end in a
    // block of the next power of two (16 slots for 11 values) after blocks of 1, 2, 4 and 8 slots
    // were made and freed. A reload finds its block (the kept values) and makes none.
    if (result->success && !result->values.empty()) {
      auto& list = engine_.editValues();
      const size_t slots = smalltv::fetchedValueSlots(sources, engine_.theme().spec >= 2);
      if (list.capacity() < slots) list.reserve(slots);
    }
    // A success merges its values into the engine's own list and sets the age to 0.
    changed = smalltv::collectFetch(*result, dataAges_, engine_.editValues(), &differs);
    // Schedule from completion, preserving the interval even for slow sources.
    // A failure is tried again sooner (1, 2, 4, 8 minutes, never beyond the
    // interval); a success returns to the interval.
    dataNextMs_[result->index] = millis() + smalltv::fetchWaitMs(sources[result->index].interval, result->success, dataTries_[result->index]);
  }
  // The ages change once a minute. The engine is told only when a text changed:
  // a fetch's new values, or a new age. A fetch that brings the same texts does
  // no work (no resolve pass, no restart of a scroll's pause).
  if (dataAges_.publish(sources, engine_.editValues())) changed = differs = true;
  if (differs) engine_.valuesEdited();
#if defined(SMALLTV_FAMILY_ESP8266)
  // The first values of a load change the texts, and so the heap: watch again.
  if (changed && !fetchWatched_) {
    fetchWatched_ = true;
    marginWatch_.restart(millis());
  }
#endif
  if (sources.empty() || dataRequests_.busy() || WiFi.status() != WL_CONNECTED) return;
  // Scan forward from `dataCursor_` for the first source that is due (an
  // unscheduled one always is), start it, and advance the cursor past it --
  // so a source that just fired goes to the back of the round-robin queue.
  for (size_t offset = 0; offset < sources.size(); ++offset) {
    size_t i = (dataCursor_ + offset) % sources.size();
    if (!smalltv::fetchDue(dataTries_[i], dataNextMs_[i], millis())) continue;
    auto request = dataRequests_.start(sources[i], i);
    // A fetch refused for lack of memory counts as a failure: it ends here and
    // the take() above collects it on the next call.
    if (!startThemeDataFetch(request)) request->finish(false);
    smalltv::fetchStarted(dataTries_[i]);
    dataCursor_ = (i + 1) % sources.size();
    break;
  }
}
// Called when the theme should be redrawn from scratch, e.g. when a
// notification overlay just finished. Switches to a different theme by
// unloading first; otherwise leaves the loaded package alone and only marks
// the engine's next update() as a full repaint.
void ThemeMode::invalidate(const Settings& s) {
  const bool onScreen = s.mode == MODE_THEME || (s.mode == MODE_CAROUSEL && s.carouselTheme);
  if (loadedId_ != s.themeId || !onScreen) unload();
  // The select request remembered the mode before it and kept a pick to save.
  // If the settings moved on by another path (a config save that changed the
  // mode or the theme), that no longer applies: a later refusal must not put
  // the old mode back over the user's newer choice, and a pick the newer
  // settings no longer name is not saved.
  if (hasPrev_ && !pending_.stillSelected(s.themeId.c_str(), s.mode == MODE_THEME)) {
    hasPrev_ = false;
    pending_.drop();
  }
  // A failed load may be retried after installation or settings changes.
  if (!package_) {
    attempted_ = false;
    retry_.cancel();   // also a reload that waits for its delay
  }
  engine_.invalidate();
  messageDrawn_ = false;
}
#if defined(SMALLTV_FAMILY_ESP8266)
// Frees what a parsed theme holds. A sibling of refuseForMemory() and not a
// line in it: the temporary lives in this frame, which is gone before the
// settings are saved (T13).
__attribute__((noinline)) static void dropTheme(smalltv::Theme& theme) {
  smalltv::Theme gone(std::move(theme));
}
// Drops the theme for lack of memory, the way release() does. `beforeBuild` is
// true for the check before the engine builds the theme, false for the watch.
//  - A reload of a theme that passed is only a wait: the cause is the heap of
//    this moment, not the theme. So is a watch's refusal of the theme the
//    settings held at boot (it passed in an earlier boot). The settings stay
//    as they are, the fetched values stay for the retry, and the load is
//    tried again after LoadRetry::DelayMs (the screen says "Waiting for free
//    memory"). The retry counts as a reload, so a short heap before its build
//    is a wait too. The boot theme waits at most PassedTheme::BootWaitCap
//    times before it has run through its watch once; the next refusal is a
//    refusal, as below (a theme that never fits leaves the settings).
//  - Anything else is a refusal: the app is told to put the settings right
//    (main.cpp), so no boot loads the theme again. The heap is free again
//    before that call, which saves the settings. `loadedId_` and `attempted_`
//    stay as they are, so the refused theme is not loaded again at the next
//    frame.
// Nothing here ends the program: the device goes on with the previous mode.
__attribute__((noinline)) void ThemeMode::refuseForMemory(bool beforeBuild) {
  if (passedTheme_.waitsOnRefusal(loadedId_.c_str(), beforeBuild)) {
    passedTheme_.waited(loadedId_.c_str());   // its retry is a reload; the boot theme counts its waits
    dropPackage();
    error_ = WaitingForMemory;   // messageDrawn_ is not reset: the text on the screen is this one, or the theme has drawn over it
    retry_.wait(millis());   // attempted_ is false again: the load starts when the delay is over
    return;
  }
  dataRequests_.cancel();
  dataRequests_.take();
  package_.reset();
  file_.reset();
  dataNextMs_.clear();
  dataTries_.clear();
  engine_.dropValues();
  dataAges_.reset(0);
  dataCursor_ = 0;
  engine_.setTheme(smalltv::Theme{}, millis());
  // The screen says why, and the refusal is kept (GET /api/themes,
  // /api/status) until a new pick, an install or a delete of this theme.
  const char* const text = "not enough memory to run this theme";
  error_ = text;
  refusal_ = text;
  refusedId_ = loadedId_;
  messageDrawn_ = false;
  keepData_ = false;
  pending_.drop();   // a refused theme is never saved
  refusalPending_ = true;   // applyRefusal() puts the settings right from the loop top
}
// The settings fix of a refusal (main.cpp, appThemeRefused: the settings are
// put right, saved, and the modes invalidated). Called once per loop, before
// service(), so the save does not run under service()'s frame. If the
// selection moved on since the refusal (a select or a config save in the
// same loop), there is nothing to fix and the previous selection kept in
// hasPrev_ belongs to the new pick.
__attribute__((noinline)) void ThemeMode::applyRefusal(const Settings& s) {
  if (!refusalPending_) return;
  refusalPending_ = false;
  if (s.themeId != refusedId_) return;
  appThemeRefused(passedTheme_, hasPrev_, prevMode_, prevId_, refusedId_);
  hasPrev_ = false;
}
// The check before the engine builds the theme (ThemeMargin.h, tooBigToBuild):
// the package is parsed, nothing else is allocated yet. How many bytes the
// engine is about to add (the layers' states and texts, ThemeFootprint.h) is
// known from the parsed theme, so a theme that would take the heap under the
// Wi-Fi reserve is refused now, before the heap goes down, not 200 ms after.
// On the device the first check after the load came too late (#132): the
// Wi-Fi code ran on 1 KB for that long and crashed. Values fetched later can
// change the texts: the check after the load stays as the net for those.
// Both numbers are read here; service() only learns whether the theme is gone.
__attribute__((noinline)) bool ThemeMode::refusedBeforeBuild(smalltv::Theme& theme) {
  const smalltv::MarginLimits limits{WifiReserveFreeHeap, ParseLargestBlock};
  if (!smalltv::tooBigToBuild(ESP.getFreeHeap(), platformMaxFreeBlock(), uint32_t(smalltv::engineBytes(theme)), limits)) return false;
  dropTheme(theme);
  refuseForMemory(true);
  return true;
}
// One reading of the margin per frame while the watch is on (ThemeMargin.h).
// The loop stack is tight, so the numbers are compared here and service()
// only learns whether the theme is gone.
__attribute__((noinline)) bool ThemeMode::checkMargin() {
  const smalltv::MarginLimits limits{WifiReserveFreeHeap, ParseLargestBlock};
  if (!marginWatch_.check(millis(), ESP.getFreeHeap(), platformMaxFreeBlock(), limits)) {
    if (!marginWatch_.active()) {
      hasPrev_ = false;   // the load passed its test: the old selection no longer applies
      passedTheme_.passed(loadedId_.c_str());   // a refusal of its reload will leave the settings alone
    }
    return false;
  }
  refuseForMemory(false);
  return true;
}
#endif
// Per-frame entry point: loads the selected theme at most once per selection
// (via `attempted_`, so a failed load is not retried every call -- only on
// the next invalidate()/selection change), then renders it. `attempted_` and
// `loadedId_` together are the load state machine; everything past the load
// block runs every call once a package is open.
void ThemeMode::service(const Settings& s) {
  if (loadedId_ != s.themeId) {
    unload();
    loadedId_ = s.themeId;
  }
  // A web request, or the buffers of its reply, can briefly hold the heap a
  // load needs; the load then waits, checked again every frame.
  const bool loadFits = ESP.getFreeHeap() >= LoadFreeHeap && platformMaxFreeBlock() >= LoadLargestBlock;
  if (!attempted_ && !loadFits && error_ != WaitingForMemory) {
    error_ = WaitingForMemory;
    messageDrawn_ = false;
  }
  // A reload that the memory check refused waits for its delay (retry_).
  if (!attempted_ && loadFits && retry_.ready(millis())) {
    attempted_ = true;
#if defined(SMALLTV_FAMILY_ESP8266)
    // Is this a reload of a theme that passed? Said before any check can refuse it.
    passedTheme_.loadStarts(s.themeId.c_str());
#endif
    std::string error;
    smalltv::Theme theme;
    // After a refusal the setting no longer names the theme; say why instead.
    if (!smalltv::validId(s.themeId.c_str())) error = refusal_.length() ? refusal_.c_str() : "Select an installed theme";
    else {
      file_.reset(new ThemeFile);
      if (!file_->open("/themes/" + s.themeId + ".stheme")) error = "Theme file not found";
      else {
        package_.reset(new smalltv::Package(*file_));
        if (!package_->load(theme, error)) package_.reset();
        else if (theme.id != s.themeId.c_str()) {
          error = "Theme ID mismatch";
          package_.reset();
        }
      }
    }
    if (!error.empty()) {
      error_ = error.c_str();
      messageDrawn_ = false;   // a new text: draw it, whatever was on the screen before
      package_.reset();
      file_.reset();
      hasPrev_ = false;   // no theme, so nothing to refuse later
    }
#if defined(SMALLTV_FAMILY_ESP8266)
    // Parsed, and nothing built yet: refuse a theme the engine would take the
    // heap under the Wi-Fi reserve with, before it does (ThemeMode::refusedBeforeBuild).
    else if (refusedBeforeBuild(theme)) {
      // Dropped. The settings are put right at the top of the next loop
      // (applyRefusal), which also invalidates the mode and clears the error
      // text. Nothing is drawn in this frame: the frame after that loads again
      // from the corrected settings and draws the reason (or the previous
      // mode takes the screen).
      return;
    }
#endif
    else {
      // After a release the same package loads again, so its sources match.
      // The engine kept the values of a released theme (its list). setTheme() resolves every layer
      // against them and makes the first update() a full one, which reads every value, so they are
      // known at the first frame of a reload (unlike a first load, where the values come later), and the estimate before
      // the build (ThemeFootprint.h) does not count them. The check after the
      // load (checkMargin) covers that.
      if (!keepData_ || dataNextMs_.size() != theme.data.size()) {
        dataNextMs_.assign(theme.data.size(), 0);
        dataTries_.assign(theme.data.size(), 0);
        engine_.dropValues();
        // Only a spec 2 theme can use "<source>.age"; a spec 1 theme gets none.
        dataAges_.reset(theme.data.size(), theme.spec >= 2);
        dataCursor_ = 0;
      }
      engine_.setTheme(std::move(theme), millis());
      error_ = "";
#if defined(SMALLTV_FAMILY_ESP8266)
      // The texts of the layers are allocated by the first update() below; the
      // margin is checked after that, further down.
      fetchWatched_ = false;
      marginWatch_.resume(millis());   // a watch that a release cut short goes on, else it starts
#endif
    }
  }
  if (!package_) {
    if (!messageDrawn_) {
      gfxMessage("THEMES", error_.c_str(), C_WHITE);
      messageDrawn_ = true;
    }
    return;
  }
  refreshData();
  tm t{};
  bool valid = clockNow(t);
  Panel panel;
  engine_.setLanguage(smalltv::languageFromCode(s.clock.lang.c_str()));
  auto dirty = engine_.update(millis(), valid ? &t : nullptr);
#if defined(SMALLTV_FAMILY_ESP8266)
  // After the first update the layers hold their texts: this is the heap the
  // theme leaves for the Wi-Fi code. Too little drops the theme (ThemeMargin.h).
  if (checkMargin()) return;
#endif
  // A render failure (a corrupt or truncated asset read mid-frame) is treated
  // like a load failure: drop the package and show an error rather than
  // risk repeatedly failing on every subsequent frame.
  if (!smalltv::render(engine_, dirty, *package_, panel)) {
    dataRequests_.cancel();
    dataRequests_.take();
    error_ = "Could not read theme asset";
    package_.reset();
    file_.reset();
    messageDrawn_ = false;
  } else {
    messageDrawn_ = false;   // the theme draws over a message that was on the screen
    acceptSelection(s);
  }
}
// The theme was drawn. If the select request picked it and did not save the
// setting (ThemeSelection.h), the save is due: on the ESP8266 when the watch of
// the margin is over (the theme passed), on the other boards after the first
// good frame. It is not made here: the save is deep (about 2.2 KB of stack
// through LittleFS) and this runs under service()'s frame. This only asks for
// it; applyAccepted() makes it from the loop top. A refused theme never gets here.
__attribute__((noinline)) void ThemeMode::acceptSelection(const Settings& s) {
  if (!pending_.pending()) return;
#if defined(SMALLTV_FAMILY_ESP8266)
  const bool passed = !marginWatch_.active();
#else
  const bool passed = true;
#endif
  if (!pending_.accept(s.themeId.c_str(), passed)) return;
  acceptPending_ = true;
}
// The save of an accepted pick (main.cpp, appThemeAccepted), once, from the top
// of the loop, before service(). A request can run between the accept and here,
// so the pick is checked again. The save is skipped when
//  - the live settings no longer name the theme that is loaded: another select
//    or a config save moved on. A select has its own pick, saved after its own
//    pass; a config save has already written the live settings;
//  - a newer pick waits (the same theme chosen again): it is saved after its pass.
__attribute__((noinline)) void ThemeMode::applyAccepted(const Settings& s) {
  if (!acceptPending_) return;
  acceptPending_ = false;
  if (s.themeId != loadedId_ || pending_.pending()) return;
  // The save builds the settings as JSON, which needs heap a theme close to the
  // reserve does not leave: free the theme first, as a web request does. It
  // loads again at the next frame, with the data it had.
  release(ParseFreeHeap, ParseLargestBlock);
  appThemeAccepted();
}
#endif
