// CalMode.h — the calendar screen: the next event large (when, title, time,
// place) and the two after it below, in the device language.
//
// The screen is cut in text regions; each region is repainted only when its
// text changes (the countdown once a minute, the clock in the header), so
// nothing flashes. When the next event ends, the list moves up from the
// events kept (CAL_KEEP) without a new download.
#pragma once
#include "Mode.h"
#include "config.h"

class CalMode : public DisplayMode {
 public:
  const char* id() const override { return "calendar"; }
  uint8_t     modeConst() const override { return MODE_CALENDAR; }

  void begin(const Settings& s) override;
  void service(const Settings& s) override;
  void invalidate(const Settings& s) override;
  void wake(const Settings& s) override;
  // Leaving the screen, or a web request that needs the heap: a download in
  // progress is dropped (it starts again when the calendar is next serviced).
  void freeForRequest() override;
};

extern CalMode g_calMode;
