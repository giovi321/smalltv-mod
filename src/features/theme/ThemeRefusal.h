#pragma once
// What the settings look like after a theme was refused for lack of memory
// (ThemeMargin.h). Pure, so the host tests run it (tests/theme/test_margin.cpp).
//
// The property that matters: after a refusal the settings never name the
// refused theme, so no later boot loads it again and is refused again.
#include <cstdint>
#include <string>

namespace smalltv {

// The three settings a refusal may change.
struct Selection {
  std::string themeId;
  uint8_t mode;
  bool carouselTheme;
};

// `current` is what the settings hold now. `hasPrev`, `prevMode` and `prevId`
// are what the select request replaced (the mode and theme before the user
// picked the refused one); `hasPrev` is false when nothing is known, as after
// a boot. Returns true when `current` changed, so the caller saves it.
//
//  - A selection that is no longer the refused theme is left alone: the user
//    picked something else on the way.
//  - A known previous mode comes back, with the previous theme id (it may be
//    the one kept for a later pick). If that id is the refused theme it is
//    cleared.
//  - A previous theme (mode theme, another id) comes back.
//  - Nothing known: the theme id is cleared and the mode stays; the screen
//    then shows the refusal message.
//  - An empty theme id leaves a carousel's theme tick off: a tick with no
//    theme would show "Select an installed theme".
inline bool afterRefusal(Selection& current, bool hasPrev, uint8_t prevMode, const std::string& prevId,
                         const std::string& refusedId, uint8_t themeMode) {
  if (current.themeId != refusedId) return false;
  if (hasPrev && prevMode != themeMode) {
    current.mode = prevMode;
    current.themeId = prevId == refusedId ? std::string() : prevId;
  } else if (hasPrev && !prevId.empty() && prevId != refusedId) {
    current.mode = themeMode;
    current.themeId = prevId;
  } else {
    current.themeId.clear();
  }
  if (current.themeId.empty()) current.carouselTheme = false;
  return true;
}

// Which theme has passed its memory check since the boot, so a later load of
// it is known to be a reload.
//
// A running theme is dropped (release()) for a web request, a save or a
// carousel page change, and loaded again at the next frame through the same
// checks. If that reload is refused, the cause is the heap of this moment, not
// the theme: it passed before. A refusal of a reload leaves the settings alone
// and is a wait (LoadRetry below): the theme is tried again after a delay.
// A first load (a new pick, an install or delete of the theme) that is
// refused still goes to afterRefusal().
//
// The theme the settings held at boot is between the two. It passed and was
// saved in an earlier boot, but not yet in this one. The check before the build
// is deterministic for that package against that boot's heap, so a theme that
// never fits is still taken out of the settings by it. A watch after the load
// reads the heap of those seconds (a request, a fetch, a Wi-Fi scan), so its
// refusal is a wait for this theme, as for a reload.
//
// A limit on the waits of that theme: a boot theme that only the watch refuses
// (its estimate passes, the fetched values push it under) would otherwise be
// loaded and dropped every 5 s for as long as the device runs. After
// BootWaitCap waits in a row the next refusal is a refusal, and the settings
// are put right as for a theme that never fits. "In a row" means: the theme has
// not run through its watch since the boot, because one run (passed()) makes it
// an ordinary reload for good, with no limit.
class PassedTheme {
 public:
  // 6 waits are 30 s of retries (5 s apart, LoadRetry::DelayMs) on top of the
  // load and the watch of each. A dip from a request, a fetch or a Wi-Fi scan
  // lasts seconds, so a theme that is still refused after 6 tries is not
  // refused for a moment.
  static constexpr unsigned BootWaitCap = 6;
  // setup(): `id` is the theme the settings hold at boot ("" for none).
  void heldAtBoot(const char* id) {
    boot_ = id;
    bootWaits_ = 0;
    bootRan_ = false;
  }
  // Does a refusal of the load of `id` only make it wait? A reload always
  // does. The theme of the boot does when a watch refuses it, not when the
  // check before the build does. The theme of the boot that has not run yet
  // waits at most BootWaitCap times, at either place.
  bool waitsOnRefusal(const char* id, bool beforeBuild) const {
    const bool boot = bootTheme(id);
    if (boot && bootWaits_ >= BootWaitCap) return false;
    return reload_ || (!beforeBuild && boot);
  }
  // The load of `id` was refused and waits: its retry is a reload, and the wait
  // is counted against the cap of the boot theme.
  void waited(const char* id) {
    if (bootTheme(id)) ++bootWaits_;
    if (id_ != id) id_ = id;
  }
  // A load of `id` is about to start: is it a reload of the theme that passed?
  void loadStarts(const char* id) { reload_ = !id_.empty() && id_ == id; }
  bool reload() const { return reload_; }
  // `id` has loaded and passed the check (asked again at every frame after).
  void passed(const char* id) {
    if (id_ != id) id_ = id;
    if (boot_ == id) bootRan_ = true;   // it ran through its watch: no cap from now on
  }
  // A new pick, an install or a delete of THIS theme: its next load is a
  // first load. The pass of another theme stays: installing or deleting an
  // unrelated theme must not turn the running theme's reload into a first
  // load, whose refusal would take it out of the settings.
  void forget(const char* id) {
    if (id_ == id) id_.clear();
    if (boot_ == id) boot_.clear();   // chosen or installed again: a first load of this boot
  }
  // The settings after a refusal; true when they changed and are to be saved.
  // The refusal of a reload changes nothing, except the one that ends the waits
  // of the boot theme (the cap): that theme is taken out of the settings.
  bool refused(Selection& current, bool hasPrev, uint8_t prevMode, const std::string& prevId,
               const std::string& refusedId, uint8_t themeMode) {
    if (reload_ && !(bootTheme(refusedId.c_str()) && bootWaits_ >= BootWaitCap)) return false;
    if (id_ == refusedId) id_.clear();   // a refusal of another theme leaves the pass of this one
    return afterRefusal(current, hasPrev, prevMode, prevId, refusedId, themeMode);
  }

 private:
  // Is `id` the theme of the boot, and has it not run through its watch yet?
  bool bootTheme(const char* id) const { return !boot_.empty() && boot_ == id && !bootRan_; }
  std::string id_;
  std::string boot_;   // the theme the settings held at boot, until it is chosen or installed again
  unsigned bootWaits_ = 0;   // the waits of the boot theme since the boot
  bool bootRan_ = false;     // the boot theme ran through its watch
  bool reload_ = false;
};

// A reload that the memory check refuses is a wait, not a refusal: the theme
// passed before, so the cause is the heap of this moment. The load is tried
// again after DelayMs (a refused check frees the theme, so the heap comes back
// at once; a longer delay would only leave the screen on the message). A
// settings change or a new selection ends the wait early.
class LoadRetry {
 public:
  static constexpr uint32_t DelayMs = 5000;
  void wait(uint32_t now) {
    until_ = now + DelayMs;
    waiting_ = true;
  }
  void cancel() { waiting_ = false; }
  bool waiting() const { return waiting_; }
  // True when no wait is on, or its delay is over. The first time the delay is
  // found over, the wait ends: `now - until_` read as a signed number turns
  // negative again 2^31 ms (24.8 days) later, and a wait that stayed set would
  // then block every later load for as long. The caller loads when this is true.
  bool ready(uint32_t now) {
    if (waiting_ && int32_t(now - until_) >= 0) waiting_ = false;
    return !waiting_;
  }

 private:
  bool waiting_ = false;
  uint32_t until_ = 0;
};

}  // namespace smalltv
