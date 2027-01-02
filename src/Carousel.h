// Carousel.h - which page MODE_CAROUSEL shows, and when it moves on. No
// hardware and no clock of its own: the time comes in as an argument, so
// tests/carousel runs it on a PC with stand-in modes.
//
// main.cpp owns the one instance, over its mode registry (kModes). The loop
// asks service() for the page to run, the touch button calls home() and
// step(), and a notification overlay calls release() and credit().
//
// A switch calls wake() on the incoming mode: repaint from cached data, no
// refetch. A mode can also show internal pages of its own (the HA screens):
// carouselNextPage() walks them, one carousel slice each, before moving on.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "Mode.h"

namespace smalltv {

// Whether a mode is ticked in the carousel settings.
inline bool carouselHas(const Settings& s, const DisplayMode* m) {
  switch (m->modeConst()) {
#if WITH_MINER
    case MODE_MINER: return s.carouselMiner;
#endif
    case MODE_STOCKS: return s.carouselTicker;
    case MODE_USAGE:  return s.carouselUsage;
    case MODE_RADAR:  return s.carouselRadar;
#if WITH_RAIN
    case MODE_RAIN:   return s.carouselRain;
#endif
#if WITH_CALENDAR
    case MODE_CALENDAR: return s.carouselCalendar;
#endif
#if WITH_HA
    case MODE_HA:     return s.carouselHa;
#endif
#if WITH_THEME
    case MODE_THEME:  return s.carouselTheme;
#endif
    default:          return true;
  }
}

class Carousel {
 public:
  constexpr Carousel(DisplayMode* const* modes, size_t count) : modes_(modes), count_(count) {}

  // Every loop pass in MODE_CAROUSEL: rotates when the page's time is up, or
  // when its tick was taken away, and returns the page to run (nullptr when no
  // mode is compiled in).
  DisplayMode* service(const Settings& s, uint32_t now) {
    if (count_ == 0) return nullptr;
    if (since_ == 0) since_ = now;
    if (!carouselHas(s, modes_[idx_])) {          // settings changed
      next(s);
      since_ = now;        // the incoming page starts a full slice, and nothing
      return modes_[idx_];  // else moves this pass (no double advance)
    }
    // paused_: the button froze the rotation on the current page
    if (!paused_ && now - since_ >= (uint32_t)s.carouselSec * 1000UL) {
      since_ = now;
      // A mode with internal pages (the HA screens) gives each its own slice
      // before the carousel moves on to the next mode.
      if (!modes_[idx_]->carouselNextPage(s)) next(s);
    }
    return modes_[idx_];
  }

  // The button's Home action: the first ticked page, with a full slice.
  void home(const Settings& s, uint32_t now) {
    if (count_ == 0) return;
    if (idx_ != 0) modes_[idx_]->freeForRequest();   // outgoing page, as in next()
    idx_ = 0;
    since_ = now;
    if (!carouselHas(s, modes_[0])) next(s);         // 0 not ticked -> first ticked
    else {                                           // entering: first internal page too
      modes_[0]->wake(s);
      modes_[0]->carouselFirstPage(s);
    }
  }

  // The button's Next action: manual navigation stops the auto-rotation.
  // It walks the current mode's internal pages first (the HA screens), then
  // moves to the next mode.
  void step(const Settings& s, uint32_t now) {
    if (count_ == 0) return;
    paused_ = true;
    since_ = now;
    if (!modes_[idx_]->carouselNextPage(s)) next(s);
  }

  // Back to the normal rotation after step().
  void resume() { paused_ = false; }

  // An overlay takes the screen: the current page gives back what it can
  // rebuild, as at a switch. Does not rotate.
  void release() { if (idx_ < count_) modes_[idx_]->freeForRequest(); }

  // The overlay is gone after `ms`: the page gets that time back.
  void credit(uint32_t ms) { if (since_) since_ += ms; }

 private:
  // Advance to the next ticked mode (stays put if none other is ticked).
  void next(const Settings& s) {
    for (size_t hop = 1; hop <= count_; hop++) {
      size_t cand = (idx_ + hop) % count_;
      if (!carouselHas(s, modes_[cand])) continue;
      if (cand != idx_) {
        // The outgoing mode stops being serviced: let it give back what its
        // next service() call can rebuild (the rain mode's city cache),
        // so the incoming mode has the heap for its own fetch (TLS).
        modes_[idx_]->freeForRequest();
        idx_ = cand;
        modes_[cand]->wake(s);
        modes_[cand]->carouselFirstPage(s);   // internal pages start at the first
      }
      return;
    }
  }

  DisplayMode* const* modes_;
  size_t   count_;
  size_t   idx_ = 0;
  uint32_t since_ = 0;       // when the current page's slice began (0: not started)
  bool     paused_ = false;  // button paused the auto-rotation (stays put)
};

}  // namespace smalltv
