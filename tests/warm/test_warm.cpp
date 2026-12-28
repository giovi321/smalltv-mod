// The warm night tint (src/WarmGamma.h): the two gamma tables, byte for byte,
// and what reaches the panel across a night: boot, night start, settings saves,
// a panel init during the night, night end and a restart.
// c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc tests/warm/test_warm.cpp -o /tmp/smalltv-warm-tests
#include "WarmGamma.h"
#include <stdio.h>
#include <vector>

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

using namespace smalltv;

// round(i * 255 / 63), worked out apart from the firmware's integer formula.
static const uint8_t kRed[64] = {
    0,   4,   8,  12,  16,  20,  24,  28,  32,  36,  40,  45,  49,  53,  57,  61,
   65,  69,  73,  77,  81,  85,  89,  93,  97, 101, 105, 109, 113, 117, 121, 125,
  130, 134, 138, 142, 146, 150, 154, 158, 162, 166, 170, 174, 178, 182, 186, 190,
  194, 198, 202, 206, 210, 215, 219, 223, 227, 231, 235, 239, 243, 247, 251, 255,
};
// round(kRed[i] * 0.55)
static const uint8_t kBlue[64] = {
    0,   2,   4,   7,   9,  11,  13,  15,  18,  20,  22,  25,  27,  29,  31,  34,
   36,  38,  40,  42,  45,  47,  49,  51,  53,  56,  58,  60,  62,  64,  67,  69,
   72,  74,  76,  78,  80,  83,  85,  87,  89,  91,  94,  96,  98, 100, 102, 105,
  107, 109, 111, 113, 116, 118, 120, 123, 125, 127, 129, 131, 134, 136, 138, 140,
};

// Records what would go over the display bus: one entry per command, with
// the data bytes that followed it.
struct Sent { uint8_t cmd; std::vector<uint8_t> data; };
struct RecBus {
  std::vector<Sent> log;
  void cmd(uint8_t c) { log.push_back(Sent{c, {}}); }
  void data(uint8_t d) {
    if (log.empty()) { g_failed++; printf("FAIL data before any command\n"); return; }
    log.back().data.push_back(d);
  }
};

static void testTables() {
  for (int i = 0; i < 64; i++) {
    CHECK(warmRed((uint8_t)i) == kRed[i], "red[%d] = %d, want %d", i, warmRed((uint8_t)i), kRed[i]);
    CHECK(warmBlue((uint8_t)i) == kBlue[i], "blue[%d] = %d, want %d", i, warmBlue((uint8_t)i), kBlue[i]);
  }
  CHECK(warmRed(0) == 0 && warmRed(63) == 255, "red spans 0..255");
  CHECK(warmBlue(63) == 140, "full blue drops to 140: %d", warmBlue(63));
  for (int i = 1; i < 64; i++) {
    CHECK(warmRed((uint8_t)i) > warmRed((uint8_t)(i - 1)), "red rises at %d", i);
    CHECK(warmBlue((uint8_t)i) >= warmBlue((uint8_t)(i - 1)), "blue never falls at %d", i);
    CHECK(warmBlue((uint8_t)i) < warmRed((uint8_t)i), "blue below red at %d", i);
  }
}

static void testWanted() {
  CHECK(!warmWanted(false, false), "off by day with the setting off");
  CHECK(!warmWanted(false, true), "off at night with the setting off (the default)");
  CHECK(!warmWanted(true, false), "off by day with the setting on");
  CHECK(warmWanted(true, true), "on at night with the setting on");
}

static bool isOffOnly(const std::vector<Sent>& log) {
  return log.size() == 1 && log[0].cmd == WARM_CMD_DGMEN && log[0].data.size() == 1 && log[0].data[0] == 0x00;
}
// The full switch-on: the red table, the blue table, then the enable bit.
static bool isOnSequence(const std::vector<Sent>& log) {
  if (log.size() != 3) return false;
  if (log[0].cmd != WARM_CMD_LUTR || log[0].data.size() != 64) return false;
  if (log[1].cmd != WARM_CMD_LUTB || log[1].data.size() != 64) return false;
  if (log[2].cmd != WARM_CMD_DGMEN || log[2].data.size() != 1 || log[2].data[0] != WARM_DGMEN_ON) return false;
  for (int i = 0; i < 64; i++)
    if (log[0].data[i] != kRed[i] || log[1].data[i] != kBlue[i]) return false;
  return true;
}

// One pass of the main loop, as src/main.cpp runs it.
static std::vector<Sent> tick(WarmGamma& w, bool setting, bool nightActive) {
  RecBus b;
  w.set(b, warmWanted(setting, nightActive));
  return b.log;
}
// gfxBegin(): forget what the panel holds, then switch the stage off.
static std::vector<Sent> panelInit(WarmGamma& w) {
  RecBus b;
  w.forget();
  w.set(b, false);
  return b.log;
}

static void testNight() {
  WarmGamma w;
  bool setting = true;

  // Boot: the stage is switched off, whatever the panel kept.
  CHECK(isOffOnly(panelInit(w)), "boot writes DGMEN 0x00 and nothing else");
  // Day: nothing on the bus, pass after pass.
  for (int i = 0; i < 3; i++) CHECK(tick(w, setting, false).empty(), "nothing by day");
  // Night start: the tables, then the enable bit.
  CHECK(isOnSequence(tick(w, setting, true)), "night start sends red, blue, then DGMEN 0x04");
  // Through the night: nothing more.
  for (int i = 0; i < 3; i++) CHECK(tick(w, setting, true).empty(), "nothing through the night");

  // A settings save that turns the setting off during the night.
  setting = false;
  CHECK(isOffOnly(tick(w, setting, true)), "setting off at night: DGMEN 0x00 only");
  CHECK(tick(w, setting, true).empty(), "stays off, nothing sent");
  // A save that turns it back on.
  setting = true;
  CHECK(isOnSequence(tick(w, setting, true)), "setting on again: tables, then DGMEN 0x04");
  // A save that changes something else: nothing.
  CHECK(tick(w, setting, true).empty(), "an unrelated save sends nothing");
  // A save that switches night mode off: night is no longer active.
  CHECK(isOffOnly(tick(w, setting, false)), "night mode off: DGMEN 0x00");
  CHECK(isOnSequence(tick(w, setting, true)), "night mode back on: tables, then DGMEN 0x04");

  // A panel init during the night (it starts off), then the loop puts it back.
  CHECK(isOffOnly(panelInit(w)), "panel init at night writes DGMEN 0x00");
  CHECK(isOnSequence(tick(w, setting, true)), "the next pass turns it back on");

  // Night end.
  CHECK(isOffOnly(tick(w, setting, false)), "night end: DGMEN 0x00 only");
  CHECK(tick(w, setting, false).empty(), "nothing after the night ends");

  // A restart during the night: main.cpp switches the tint off first.
  CHECK(isOnSequence(tick(w, setting, true)), "on again");
  RecBus r;
  w.set(r, false);
  CHECK(isOffOnly(r.log), "restart switches it off");

  // Off by default: the setting starts false, so a night start sends nothing.
  WarmGamma d;
  panelInit(d);
  CHECK(tick(d, false, true).empty(), "default setting: nothing at night start");
  CHECK(tick(d, false, false).empty(), "default setting: nothing at night end");
}

// A panel: how its glass is wired (RGB or BGR) and whether it shows levels
// reversed (the IPS glass of these devices does, so the driver sends INVON).
// The chip: the gamma tables on the pixel as sent, then the colour order, then
// the inversion, as the photos in PR #168 show.
struct Rgb { int r, g, b; };
static Rgb glass(const std::vector<Sent>& log, Rgb c, bool bgrSet, bool invOn, bool bgrGlass, bool revGlass) {
  if (log.size() == 3) { c.r = log[0].data[c.r]; c.b = log[1].data[c.b]; }
  else { c.r = kRed[c.r]; c.b = kRed[c.b]; }
  if (bgrSet != bgrGlass) { const int t = c.r; c.r = c.b; c.b = t; }
  if (invOn != revGlass) { c.r = 255 - c.r; c.b = 255 - c.b; }
  return c;
}

// On every kind of panel, with the Display settings that show its colours
// right, the tint leaves the red alone and keeps 55 % of the blue.
static void testPanels() {
  WarmGamma w;
  RecBus b;
  w.set(b, true);
  const std::vector<Sent> none;
  int right = 0;
  for (int m = 0; m < 16; m++) {
    const bool bgrSet = m & 1, invOn = m & 2, bgrGlass = m & 4, revGlass = m & 8;
    const Rgb red = glass(none, Rgb{63, 0, 0}, bgrSet, invOn, bgrGlass, revGlass);
    const Rgb black = glass(none, Rgb{0, 0, 0}, bgrSet, invOn, bgrGlass, revGlass);
    if (red.r != 255 || red.b != 0 || black.r != 0) continue;   // wrong settings for this panel
    right++;
    for (int i = 0; i < 64; i++) {
      const Rgb c = glass(b.log, Rgb{i, 0, i}, bgrSet, invOn, bgrGlass, revGlass);
      CHECK(c.r == kRed[i], "panel %d: red %d -> %d", m, kRed[i], c.r);
      CHECK(c.b == kBlue[i], "panel %d: blue %d -> %d", m, kRed[i], c.b);
    }
  }
  CHECK(right == 4, "one right pair of settings per kind of panel: %d", right);

  // The two pairs of photos taken with settings wrong for the panel (RGB glass,
  // reversed levels): BGR loses red, the inversion gains blue.
  const Rgb white = {63, 0, 63};
  CHECK(glass(b.log, white, true, true, false, true).r == 140, "photos 4 and 5: less red");
  CHECK(glass(b.log, white, false, false, false, true).b == 115, "photos 6 and 7: more blue");
}

int main() {
  testTables();
  testPanels();
  testWanted();
  testNight();
  if (g_failed) { printf("%d of %d warm checks failed\n", g_failed, g_checks); return 1; }
  printf("warm tests passed (%d checks)\n", g_checks);
  return 0;
}
