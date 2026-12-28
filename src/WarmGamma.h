// WarmGamma.h - the warm night tint, done in the ST7789 itself.
//
// Pure logic: no Arduino headers, so the native tests can run it. Gfx.cpp
// sends what it produces over the display bus.
//
// The ST7789V has a digital gamma stage (datasheet: DGMEN 0xBA, DGMLUTR 0xE2,
// DGMLUTB 0xE3): a 64-entry table each for red and blue maps the 6-bit level
// of a pixel to the 8-bit level the panel drives. Green has no table. With the
// stage on and a blue table scaled down, every pixel is warmer on the glass,
// images included, with no redraw and no per-pixel work on the CPU. With it
// off (DGMEN 0x00, the chip's reset value) the tables are not used at all, so
// switching off puts back exactly what the panel showed before.
//
// The stage works on the pixel as the firmware sent it, before the colour order
// (MADCTL BGR) and the inversion. So the tables need not know those two Display
// settings: once they are right for the panel, the blue of the pixel is the blue
// on the glass, and that is what gets cut. With a setting that is wrong for the
// panel the colours are already wrong, and the tint then cuts the channel that is
// shown in place of blue. Do not swap or mirror the tables to "fix" that case: it
// would cut the red on the panels that need the setting.
#pragma once
#include <stdint.h>

namespace smalltv {

static const uint8_t WARM_CMD_DGMEN  = 0xBA;   // digital gamma enable
static const uint8_t WARM_CMD_LUTR   = 0xE2;   // red table, 64 bytes
static const uint8_t WARM_CMD_LUTB   = 0xE3;   // blue table, 64 bytes
static const uint8_t WARM_DGMEN_ON   = 0x04;   // DGMEN is bit 2 of the parameter
static const uint8_t WARM_LUT_SIZE   = 64;
// Blue keeps 55 % of its level.
static const uint8_t WARM_BLUE_PCT   = 55;

// The tint is on only while night mode is active and the setting is on.
inline bool warmWanted(bool setting, bool nightActive) { return setting && nightActive; }

// Red table: the identity. A 6-bit input i maps to i * 255 / 63, rounded, so
// 0 -> 0 and 63 -> 255 (an identity of i would be a quarter of the level).
inline uint8_t warmRed(uint8_t i) { return (uint8_t)((i * 255u + 31u) / 63u); }
// Blue table: the identity scaled by WARM_BLUE_PCT, rounded.
inline uint8_t warmBlue(uint8_t i) { return (uint8_t)((warmRed(i) * (unsigned)WARM_BLUE_PCT + 50u) / 100u); }

// What the panel was last sent. Unknown after a panel init, so the first
// set() always writes. Sends only on a change: the loop calls it every pass.
// Bus needs cmd(uint8_t) and data(uint8_t).
class WarmGamma {
 public:
  // The panel was (re)initialised: what it holds is no longer known.
  void forget() { known_ = false; }
  // Whether set(on) would write anything.
  bool changes(bool on) const { return !known_ || on != on_; }

  // Returns true when it wrote to the panel.
  template <class Bus>
  bool set(Bus& bus, bool on) {
    if (!changes(on)) return false;
    if (on) {
      // The tables go first, so the stage never runs with stale ones.
      bus.cmd(WARM_CMD_LUTR);
      for (uint8_t i = 0; i < WARM_LUT_SIZE; i++) bus.data(warmRed(i));
      bus.cmd(WARM_CMD_LUTB);
      for (uint8_t i = 0; i < WARM_LUT_SIZE; i++) bus.data(warmBlue(i));
    }
    bus.cmd(WARM_CMD_DGMEN);
    bus.data(on ? WARM_DGMEN_ON : 0x00);
    known_ = true;
    on_ = on;
    return true;
  }

 private:
  bool known_ = false;
  bool on_ = false;
};

}  // namespace smalltv
