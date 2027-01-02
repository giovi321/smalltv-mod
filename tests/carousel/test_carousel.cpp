// The carousel's rules (src/Carousel.h), run with stand-in modes that write
// down what is asked of them: "-radar" is freeForRequest() on the radar page,
// "+radar" is wake(). Built with the stand-in core headers of the fuzz target
// (see tests/carousel/run.sh).
#include <ESP8266WiFi.h>
#include <LittleFS.h>
#include "Carousel.h"
#include <stdio.h>
#include <initializer_list>
#include <string>

FSClass LittleFS;
EspClass ESP;

static int g_failed = 0, g_checks = 0;
#define CHECK(cond)                                              \
  do {                                                           \
    g_checks++;                                                  \
    if (!(cond)) {                                               \
      g_failed++;                                                \
      printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);     \
    }                                                            \
  } while (0)

static std::string g_calls;
static std::string calls() { std::string c = g_calls; g_calls.clear(); return c; }

// Mirrors HaMode's carouselDriven() predicate (src/features/ha/HaMode.cpp):
// carousel mode, Home Assistant ticked, and the ha.carouselScreens option on.
static bool subPagesOn(const Settings& s) {
  return s.mode == MODE_CAROUSEL && s.carouselHa && s.ha.carouselScreens;
}

struct Page : DisplayMode {
  Page(const char* name, uint8_t mode) : name_(name), mode_(mode) {}
  const char* id() const override { return name_; }
  uint8_t modeConst() const override { return mode_; }
  void invalidate(const Settings&) override { g_calls += std::string("!") + name_ + " "; }
  void wake(const Settings&) override { g_calls += std::string("+") + name_ + " "; }
  void freeForRequest() override { g_calls += std::string("-") + name_ + " "; }
  // Internal pages (the HA screens with the carousel option on): ">name<n>"
  // is carouselNextPage() landing on page n, "^name" is carouselFirstPage().
  // Gated like the real HaMode, so the option off means no sub-pages at all.
  bool carouselNextPage(const Settings& s) override {
    if (!subPagesOn(s) || pages_ < 2) return false;
    pageIdx_ = (pageIdx_ + 1) % pages_;
    g_calls += std::string(">") + name_ + char('0' + pageIdx_) + " ";
    return pageIdx_ != 0;
  }
  void carouselFirstPage(const Settings& s) override {
    if (!subPagesOn(s) || pages_ < 2) return;
    pageIdx_ = 0;
    g_calls += std::string("^") + name_ + " ";
  }
  const char* name_;
  uint8_t mode_;
  uint8_t pages_ = 1, pageIdx_ = 0;
};
static Page ticker("ticker", MODE_STOCKS), usage("usage", MODE_USAGE), radar("radar", MODE_RADAR),
            rain("rain", MODE_RAIN), calendar("calendar", MODE_CALENDAR), ha("ha", MODE_HA),
            theme("theme", MODE_THEME);
// In main.cpp's order.
static DisplayMode* const ALL[] = {&ticker, &usage, &radar, &rain, &calendar, &ha, &theme};
static const size_t N = sizeof(ALL) / sizeof(ALL[0]);

static const uint32_t SEC = 10, SLICE = SEC * 1000;

// Settings with these pages ticked, and SEC seconds a page.
static Settings ticked(std::initializer_list<const Page*> pages) {
  Settings s;
  s.setDefaults();
  s.mode = MODE_CAROUSEL;
  s.carouselSec = SEC;
  bool on[16] = {};
  for (const Page* p : pages) on[p->mode_] = true;
  s.carouselTicker = on[MODE_STOCKS];
  s.carouselUsage = on[MODE_USAGE];
  s.carouselRadar = on[MODE_RADAR];
  s.carouselRain = on[MODE_RAIN];
  s.carouselCalendar = on[MODE_CALENDAR];
  s.carouselHa = on[MODE_HA];
  s.carouselTheme = on[MODE_THEME];
  return s;
}

// Each page answers to its own tick and no other.
static void testTicks() {
  for (size_t i = 0; i < N; i++) {
    const Settings s = ticked({static_cast<const Page*>(ALL[i])});
    for (size_t k = 0; k < N; k++) CHECK(smalltv::carouselHas(s, ALL[k]) == (i == k));
  }
}

static void testRotation() {
  smalltv::Carousel c(ALL, N);
  const Settings s = ticked({&ticker, &radar, &theme});
  CHECK(c.service(s, 5000) == &ticker);
  CHECK(c.service(s, 5000 + SLICE - 1) == &ticker);   // a full slice, from the first pass
  CHECK(calls() == "");
  CHECK(c.service(s, 5000 + SLICE) == &radar);        // usage is not ticked
  CHECK(calls() == "-ticker +radar ");                // the outgoing page frees first
  CHECK(c.service(s, 5000 + 2 * SLICE - 1) == &radar);
  CHECK(c.service(s, 5000 + 2 * SLICE) == &theme);    // over three pages that are not ticked
  CHECK(c.service(s, 5000 + 3 * SLICE) == &ticker);   // and round
  CHECK(calls() == "-radar +theme -theme +ticker ");
}

static void testLatePassStartsAFullSlice() {
  smalltv::Carousel c(ALL, N);
  const Settings s = ticked({&ticker, &usage, &radar});
  c.service(s, 1000);
  const uint32_t late = 1000 + 5 * SLICE;             // a loop pass that waited on the network
  CHECK(c.service(s, late) == &usage);                // one page on, not five
  CHECK(c.service(s, late + SLICE - 1) == &usage);
  CHECK(c.service(s, late + SLICE) == &radar);
}

static void testClockWrap() {
  smalltv::Carousel c(ALL, N);
  const Settings s = ticked({&ticker, &usage});
  const uint32_t start = 0u - 4000u;                  // millis() wraps 4 s into the slice
  CHECK(c.service(s, start) == &ticker);
  CHECK(c.service(s, start + SLICE - 1) == &ticker);
  CHECK(c.service(s, start + SLICE) == &usage);
}

static void testOnePage() {
  smalltv::Carousel c(ALL, N);
  const Settings s = ticked({&ticker});
  c.service(s, 1000);
  CHECK(c.service(s, 1000 + SLICE) == &ticker);
  CHECK(calls() == "");                               // no switch: no repaint
}

static void testNoPageTicked() {
  smalltv::Carousel c(ALL, N);
  const Settings s = ticked({});
  CHECK(c.service(s, 1000) == &ticker);               // StockClient's stocksWanted() counts on it
  CHECK(c.service(s, 1000 + SLICE) == &ticker);
  c.home(s, 2000);
  c.step(s, 3000);
  CHECK(c.service(s, 3000) == &ticker);
  CHECK(calls() == "");
}

static void testFirstPageNotTicked() {
  smalltv::Carousel c(ALL, N);
  CHECK(c.service(ticked({&radar, &theme}), 1000) == &radar);
  CHECK(calls() == "-ticker +radar ");
}

static void testTickTakenAway() {
  smalltv::Carousel c(ALL, N);
  c.service(ticked({&ticker, &usage, &radar}), 1000);
  CHECK(c.service(ticked({&usage, &radar}), 1001) == &usage);   // at once, not at the end of the slice
  CHECK(calls() == "-ticker +usage ");
  c.step(ticked({&usage, &radar}), 1002);                       // paused on the radar
  calls();
  CHECK(c.service(ticked({&usage}), 1003) == &usage);           // also when paused
  CHECK(calls() == "-radar +usage ");
}

static void testStepPauses() {
  smalltv::Carousel c(ALL, N);
  const Settings s = ticked({&ticker, &usage, &radar});
  c.service(s, 1000);
  c.step(s, 2000);
  CHECK(calls() == "-ticker +usage ");
  CHECK(c.service(s, 2000 + 100 * SLICE) == &usage);            // stays put
  c.step(s, 3000);
  CHECK(c.service(s, 3000) == &radar);                          // each press is one page
  c.resume();
  CHECK(c.service(s, 3000 + SLICE - 1) == &radar);              // resumed: its slice began at the press
  CHECK(c.service(s, 3000 + SLICE) == &ticker);
}

static void testHome() {
  smalltv::Carousel c(ALL, N);
  const Settings s = ticked({&ticker, &usage, &radar});
  c.service(s, 1000);
  c.step(s, 2000);
  c.step(s, 2100);
  calls();
  c.resume();
  c.home(s, 9000);
  CHECK(calls() == "-radar +ticker ");
  CHECK(c.service(s, 9000 + SLICE - 1) == &ticker);             // a full slice from the press
  CHECK(c.service(s, 9000 + SLICE) == &usage);                  // and the rotation runs again
  c.home(s, 30000);
  calls();
  c.home(s, 30001);                                             // home already: a repaint only
  CHECK(calls() == "+ticker ");
}

static void testHomeSkipsToTheFirstTicked() {
  smalltv::Carousel c(ALL, N);
  const Settings s = ticked({&usage, &radar});
  c.service(s, 1000);
  c.step(s, 2000);
  CHECK(c.service(s, 2000) == &radar);
  c.resume();
  c.home(s, 3000);
  CHECK(c.service(s, 3000) == &usage);
}

static void testOverlay() {
  smalltv::Carousel c(ALL, N);
  const Settings s = ticked({&ticker, &usage});
  c.credit(5000);                                               // before the first pass: nothing to credit
  c.service(s, 1000);
  c.release();                                                  // the overlay appears at 4 s ...
  CHECK(calls() == "-ticker ");
  c.credit(60000);                                              // ... and hid the page for 60 s
  CHECK(c.service(s, 1000 + 60000) == &ticker);
  CHECK(c.service(s, 1000 + 60000 + SLICE - 1) == &ticker);     // the rest of its slice
  CHECK(c.service(s, 1000 + 60000 + SLICE) == &usage);
}

static void testNothingCompiledIn() {
  smalltv::Carousel c(ALL, 0);
  const Settings s = ticked({&ticker});
  c.home(s, 1);
  c.step(s, 2);
  c.release();
  c.credit(3);
  CHECK(c.service(s, 4) == nullptr);
  CHECK(calls() == "");
}

// A mode with internal pages (the HA screens with the carousel option on):
// each gets a full slice, in order, then the carousel moves to the next mode.
static void testSubPages() {
  smalltv::Carousel c(ALL, N);
  ha.pages_ = 3; ha.pageIdx_ = 0;
  Settings s = ticked({&ticker, &ha, &theme});
  s.ha.carouselScreens = true;
  CHECK(c.service(s, 1000) == &ticker);
  CHECK(c.service(s, 1000 + SLICE) == &ha);         // enter HA: the first screen
  CHECK(calls() == "-ticker +ha ^ha ");
  CHECK(c.service(s, 1000 + 2 * SLICE) == &ha);     // second screen, a full slice
  CHECK(calls() == ">ha1 ");
  CHECK(c.service(s, 1000 + 3 * SLICE) == &ha);     // third screen
  CHECK(calls() == ">ha2 ");
  CHECK(c.service(s, 1000 + 4 * SLICE) == &theme);  // wrapped past the last: next mode
  CHECK(calls() == ">ha0 -ha +theme ");
  CHECK(c.service(s, 1000 + 5 * SLICE) == &ticker); // and round
  CHECK(calls() == "-theme +ticker ");
  ha.pages_ = 1; ha.pageIdx_ = 0;
}

// The button walks the internal pages first, then moves to the next mode.
static void testStepSubPages() {
  smalltv::Carousel c(ALL, N);
  ha.pages_ = 3; ha.pageIdx_ = 0;
  Settings s = ticked({&ticker, &ha, &theme});
  s.ha.carouselScreens = true;
  c.service(s, 1000);                               // on the ticker
  c.step(s, 2000);                                  // next mode: HA's first screen
  CHECK(c.service(s, 2000) == &ha);
  CHECK(calls() == "-ticker +ha ^ha ");
  c.step(s, 3000);                                  // second screen
  CHECK(c.service(s, 3000) == &ha);
  CHECK(calls() == ">ha1 ");
  c.step(s, 4000);                                  // third screen
  CHECK(calls() == ">ha2 ");
  c.step(s, 5000);                                  // wrapped: the next mode
  CHECK(c.service(s, 5000) == &theme);
  CHECK(calls() == ">ha0 -ha +theme ");
  CHECK(c.service(s, 5000 + 100 * SLICE) == &theme); // paused: stays put
  ha.pages_ = 1; ha.pageIdx_ = 0;
}

// One live screen (or none): a single slice even with the option on.
static void testSubPagesSingle() {
  smalltv::Carousel c(ALL, N);
  ha.pages_ = 1;
  Settings s = ticked({&ticker, &ha, &theme});
  s.ha.carouselScreens = true;
  CHECK(c.service(s, 1000) == &ticker);
  CHECK(c.service(s, 1000 + SLICE) == &ha);
  CHECK(calls() == "-ticker +ha ");
  CHECK(c.service(s, 1000 + 2 * SLICE) == &theme);  // no extra slice for HA
  CHECK(calls() == "-ha +theme ");
}

// The option off: internal pages are ignored, HA is a single slice as before.
static void testSubPagesOptionOff() {
  smalltv::Carousel c(ALL, N);
  ha.pages_ = 3; ha.pageIdx_ = 0;
  const Settings s = ticked({&ticker, &ha, &theme});   // carouselScreens defaults off
  CHECK(c.service(s, 1000) == &ticker);
  CHECK(c.service(s, 1000 + SLICE) == &ha);
  CHECK(calls() == "-ticker +ha ");                    // no ^ha: gated off
  CHECK(c.service(s, 1000 + 2 * SLICE) == &theme);     // one slice only
  CHECK(calls() == "-ha +theme ");
  ha.pages_ = 1; ha.pageIdx_ = 0;
}

// A tick taken away mid-slice: the incoming page starts a FULL slice, and
// nothing else moves in the same pass (no double advance).
static void testUntickStartsFullSlice() {
  smalltv::Carousel c(ALL, N);
  const Settings s = ticked({&ticker, &usage, &radar});
  c.service(s, 1000);                                   // ticker, slice from 1000
  const Settings s2 = ticked({&usage, &radar});         // ticker unticked mid-slice
  CHECK(c.service(s2, 1000 + SLICE / 2) == &usage);     // switches at once
  CHECK(calls() == "-ticker +usage ");
  CHECK(c.service(s2, 1000 + SLICE / 2 + SLICE - 1) == &usage);  // a full slice
  CHECK(calls() == "");
  CHECK(c.service(s2, 1000 + SLICE / 2 + SLICE) == &radar);
  CHECK(calls() == "-usage +radar ");
}

// Same when the old slice had already elapsed: still exactly one switch.
static void testUntickPastDeadlineSingleAdvance() {
  smalltv::Carousel c(ALL, N);
  const Settings s = ticked({&ticker, &usage, &radar});
  c.service(s, 1000);
  const Settings s2 = ticked({&usage, &radar});
  CHECK(c.service(s2, 1000 + 5 * SLICE) == &usage);     // way past the deadline
  CHECK(calls() == "-ticker +usage ");                  // one switch, not two
  CHECK(c.service(s2, 1000 + 6 * SLICE - 1) == &usage);
  CHECK(calls() == "");
  CHECK(c.service(s2, 1000 + 6 * SLICE) == &radar);
  CHECK(calls() == "-usage +radar ");
}

int main() {
  void (*const tests[])() = {
    testTicks,
    testRotation,
    testLatePassStartsAFullSlice,
    testClockWrap,
    testOnePage,
    testNoPageTicked,
    testFirstPageNotTicked,
    testTickTakenAway,
    testStepPauses,
    testHome,
    testHomeSkipsToTheFirstTicked,
    testOverlay,
    testNothingCompiledIn,
    testSubPages,
    testStepSubPages,
    testSubPagesSingle,
    testSubPagesOptionOff,
    testUntickStartsFullSlice,
    testUntickPastDeadlineSingleAdvance,
  };
  for (void (*test)() : tests) {
    g_calls.clear();
    test();
  }
  printf("carousel: %d checks, %d failed\n", g_checks, g_failed);
  return g_failed ? 1 : 0;
}
