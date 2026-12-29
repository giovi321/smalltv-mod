#include "ThemeMode.h"
#if WITH_THEME
#include "Clock.h"
#include "Gfx.h"
#include "Platform.h"
#include "WifiReserve.h"
#include "ThemeDataClient.h"
#include "ThemeFootprint.h"
#include "ThemeText.h"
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
// In flash: read with strcmp_P and FPSTR() only.
const char WaitingForMemory[] PROGMEM = "Waiting for free memory";
#ifndef FPSTR
#define FPSTR(p) (p)   // the host tests
#endif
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
// A "location" source gets the device location in its URL for this fetch
// ({lat}, {lon}): written into the request's own copy of the source, which
// lives until the fetch is collected, so the theme's template stays as it was
// and no heap outlives the fetch. A sibling of refreshData, with its buffers
// off the loop stack when it returns (T12/T13). Not Ok: the fetch is not made.
// The fill holds the template and the filled URL together for a moment (UrlFillRoom bytes more), and the
// heap gate of startThemeDataFetch runs only after it. So the gate is asked first, with that room: a heap
// that would not pass the gate with the fill's bytes taken refuses the fetch before the URL is built (and
// the fill is checked against UrlFillRoom in test_mode_flow.cpp). A plain source fills nothing and asks nothing.
__attribute__((noinline)) static smalltv::UrlFill fillRequestUrl(smalltv::DataFetch& request, const Settings& s) {
  if (!request.source.location) return smalltv::UrlFill::Ok;
  if (!themeFetchRoom(smalltv::UrlFillRoom)) return smalltv::UrlFill::NoRoom;
  return smalltv::fillLocationUrl(request.source.url, s.clock.lat, s.clock.lon);
}
void ThemeMode::refreshData(const Settings& s) {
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
    if (rotating_) {
      const size_t i = result->index;
      faces_[face_].due[i] = dataNextMs_[i];
      faces_[face_].tries[i] = dataTries_[i];
    }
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
    // A "location" source that cannot be fetched now is skipped here, before the request exists
    // (no copy of the source, no heap): the user has not allowed the theme to send the device
    // location, or the device has none. The consent is asked first, and the location is not
    // read without it. No request is made and the old values stay. It is no failed fetch (no
    // 1, 2, 4, 8 minute steps, the count of failures is not touched): the source is looked at
    // again soon, so the request goes out within seconds of the tick or of the location. The
    // status says "noconsent" or "nolocation". The scan goes on to the next source.
    if (sources[i].location) {
      const bool noConsent = !locationConsent_.allowed(loadedId_.c_str());
      if (noConsent || !smalltv::hasLocation(s.clock.lat, s.clock.lon)) {
        themeFetchNote(noConsent ? 4 : 3);
        dataNextMs_[i] = millis() + smalltv::fetchSkipped(dataTries_[i]);
        continue;
      }
    }
    auto request = dataRequests_.start(sources[i], i);
    // A fetch refused for lack of memory counts as a failure: it ends here and
    // the take() above collects it on the next call.
    // A URL that cannot be filled (too long, a bad placeholder) is a failed fetch too: the
    // status says "failed", the retry steps apply. No room for the fill is a refusal for memory,
    // as the gate's own ("refused"), with the same retry steps.
    const smalltv::UrlFill fill = fillRequestUrl(*request, s);
    if (fill != smalltv::UrlFill::Ok) {
      themeFetchNote(fill == smalltv::UrlFill::NoRoom ? 1 : 2);
      request->finish(false);
    } else if (!startThemeDataFetch(request)) request->finish(false);
    smalltv::fetchStarted(dataTries_[i]);
    // A switch can cancel the request before take() sees its result.
    // Charge a failure only in the saved copy. A completed request replaces
    // it using the live counter, so an actual failure counts just once.
    if (rotating_) {
      auto& face = faces_[face_];
      face.tries[i] = dataTries_[i];
      face.due[i] = millis() + smalltv::fetchRetryMs(request->source.interval, face.tries[i]);
      dataNextMs_[i] = face.due[i];
    }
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
  const auto& rotation = s.themeRotation;
  if (onScreen && rotating_ && rotation.enabled && order_ == rotation.ids &&
      seconds_ == rotation.seconds && synced_ == rotation.sync) {
    wake(s);   // Home or an unrelated save keeps the face and its timer.
    return;
  }
  if (rotating_ || loadedId_ != s.themeId || !onScreen || rotation.enabled) unload();
  if (!rotation.enabled) {
    faces_.reset();
    order_ = String();
    faceCount_ = 0;
  }
  rotating_ = ticking_ = backingOff_ = false;
  clockSlot_ = NoSlot;
  visibleMs_ = failures_ = 0;
  if (s.themeRotation.enabled) {
    pending_.drop();
    hasPrev_ = false;
    acceptPending_ = false;
  }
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
  bool wait = false;
  if (rotating_) {
    // A previously playable face may no longer fit. Bound retries per visit.
    wait = faces_[face_].passed && memoryWaits_ < 3;
    if (!wait) {
      // A playlist item is never a manual selection. Skip it without
      // rolling back the saved mode or writing settings.
      unload();
      attempted_ = true;
      error_ = F("Not enough memory for this theme");
      return;
    }
    ++memoryWaits_;
    ticking_ = false;
  } else if (passedTheme_.waitsOnRefusal(loadedId_.c_str(), beforeBuild)) {
    passedTheme_.waited(loadedId_.c_str());
    wait = true;
  }
  if (wait) {
    dropPackage();
    error_ = FPSTR(WaitingForMemory);
    retry_.wait(millis());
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
  const auto text = F("not enough memory to run this theme");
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
      if (rotating_) faces_[face_].passed = true;
      else passedTheme_.passed(loadedId_.c_str());
    }
    return false;
  }
  refuseForMemory(false);
  return true;
}
#endif
// Reordering must not make a network source due. Carry each surviving
// face's deadlines and memory pass across the edit by exact ID.
bool ThemeMode::setOrder(const String& ids) {
  if (order_ == ids) return faces_ != nullptr;
  const int count = ThemeRotation::count(ids.c_str());
  if (count < 2) return false;
  const size_t extra = ids.length() + sizeof(Face) * count + 64;
  if (ESP.getFreeHeap() < LoadFreeHeap + extra || platformMaxFreeBlock() < LoadLargestBlock)
    return false;
  std::unique_ptr<Face[]> next(new (std::nothrow) Face[count]);
  String nextOrder(ids);
  if (!next || nextOrder.length() != ids.length()) return false;
  const char* p = ids.c_str();
  for (int i = 0; i < count; ++i) {
    const size_t n = strcspn(p, ",");
    const int old = faceIndex(p, n);
    if (old >= 0) next[i] = faces_[old];
    p += n + (p[n] != 0);
  }
  order_ = std::move(nextOrder);
  faces_ = std::move(next);
  faceCount_ = count;
  return true;
}

// Keep the local-time scratch space out of the package parser's call chain.
__attribute__((noinline)) static uint16_t localSlot(uint16_t seconds) {
  tm t{};
  if (!clockNow(t)) return UINT16_MAX;
  return (t.tm_hour * 3600UL + t.tm_min * 60UL + t.tm_sec) / seconds;
}

// Accumulate only visible time. wake() discards the gap after an overlay
// or a carousel switch. Load at most one package per loop iteration.
__attribute__((noinline)) bool ThemeMode::prepareRotation(const ThemeRotation& rotation, uint16_t slot) {
  // One transition even when a notification spans several boundaries.
  // The first valid clock reading anchors the schedule without a switch.
  const bool boundary = slot != NoSlot && clockSlot_ != NoSlot && slot != clockSlot_;
  clockSlot_ = slot;
  const uint32_t now = millis();
  const bool failed = rotating_ && attempted_ && !package_;
  if (ticking_) visibleMs_ += now - lastTick_;
  lastTick_ = now;
  if (!rotating_ && !retry_.ready(now)) return false;
  if (rotating_ && retry_.waiting()) return true;   // retry this face even across a clock boundary
  if (failed) {
    // At most one pass over the list before backing off. Do not retry
    // broken packages on every frame when none of the clocks can run.
    if (backingOff_) {
      ticking_ = true;
      if (visibleMs_ < 30000) return false;
      backingOff_ = false;
      failures_ = 0;
    } else if (++failures_ >= faceCount_) {
      visibleMs_ = 0;
      backingOff_ = ticking_ = true;
      messageDrawn_ = false;
      return false;
    }
  } else if (rotating_ && (slot == NoSlot ? visibleMs_ < rotation.seconds * 1000UL : !boundary)) {
    ticking_ = bool(package_);
    return true;
  }
  unload();
  if (!rotating_) {
    if (!setOrder(rotation.ids)) {
      error_ = FPSTR(WaitingForMemory);
      retry_.wait(now);
      return false;
    }
    face_ = 0;
    seconds_ = rotation.seconds;
    synced_ = rotation.sync;
  } else {
    face_ = (face_ + 1) % faceCount_;
  }
  rotating_ = true;
  memoryWaits_ = 0;
  ticking_ = false;
  visibleMs_ = 0;
  const char* start = order_.c_str();
  for (unsigned i = 0; i < face_; ++i) start += strcspn(start, ",") + 1;
  loadedId_.concat(start, strcspn(start, ","));
  return true;
}

void ThemeMode::showLoadError() {
  if (messageDrawn_) return;
  gfxMessage("THEMES", error_.c_str(), C_WHITE);
  messageDrawn_ = true;
}

// Per-frame entry point: loads the selected theme at most once per selection
// (via `attempted_`, so a failed load is not retried every call -- only on
// the next invalidate()/selection change), then renders it. `attempted_` and
// `loadedId_` together are the load state machine; everything past the load
// block runs every call once a package is open.
void ThemeMode::service(const Settings& s) {
  if (s.themeRotation.enabled) {
    const uint16_t slot = s.themeRotation.sync ? localSlot(s.themeRotation.seconds) : NoSlot;
    if (!prepareRotation(s.themeRotation, slot)) {
      if (backingOff_ && !messageDrawn_) error_ = F("No playable themes");
      showLoadError();
      return;
    }
  } else if (loadedId_ != s.themeId) {
    unload();
    loadedId_ = s.themeId;
  }
  // A web request, or the buffers of its reply, can briefly hold the heap a
  // load needs; the load then waits, checked again every frame.
  const bool loadFits = ESP.getFreeHeap() >= LoadFreeHeap && platformMaxFreeBlock() >= LoadLargestBlock;
  if (!attempted_ && !loadFits && strcmp_P(error_.c_str(), WaitingForMemory)) {
    error_ = FPSTR(WaitingForMemory);
    messageDrawn_ = false;
  }
  // A reload that the memory check refused waits for its delay (retry_).
  if (!attempted_ && loadFits && retry_.ready(millis())) {
    attempted_ = true;
#if defined(SMALLTV_FAMILY_ESP8266)
    // Is this a reload of a theme that passed? Said before any check can refuse it.
    if (!rotating_) passedTheme_.loadStarts(s.themeId.c_str());
#endif
    std::string error;
    smalltv::Theme theme;
    // After a refusal the setting no longer names the theme; say why instead.
    if (!smalltv::validId(loadedId_.c_str())) smalltv::assignFlash(error, refusal_.length() ? refusal_.c_str() : PSTR("Select an installed theme"));
    else {
      file_.reset(new ThemeFile);
      if (!file_->open("/themes/" + loadedId_ + ".stheme")) smalltv::assignFlash(error, PSTR("Theme file not found"));
      else {
        package_.reset(new smalltv::Package(*file_));
        if (!package_->load(theme, error)) package_.reset();
        else if (theme.id != loadedId_.c_str()) {
          smalltv::assignFlash(error, PSTR("Theme ID mismatch"));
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
      if (rotating_) showLoadError();
      // For a manual selection the settings are put right at the top of the next loop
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
        if (rotating_) {
          for (size_t i = 0; i < theme.data.size(); ++i) {
            dataNextMs_[i] = faces_[face_].due[i];
            dataTries_[i] = faces_[face_].tries[i];
          }
        }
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
    showLoadError();
    return;
  }
  // `device.wifi`: the engine is told only when the link goes up or down.
  const int8_t wifi = WiFi.status() == WL_CONNECTED;
  if (wifi != wifi_) {
    wifi_ = wifi;
    engine_.setDeviceValues({{"device.wifi", wifi ? "1" : "0"}});
  }
  refreshData(s);
  tm t{};
  const bool valid = clockNow(t);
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
    error_ = F("Could not read theme asset");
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
  if (rotating_) {
    failures_ = 0;
    if (!ticking_) { lastTick_ = millis(); ticking_ = true; }
    return;
  }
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
