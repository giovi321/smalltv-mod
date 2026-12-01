// ButtonDebounce.h - the touch button's press detection, as a pure state
// machine: no Arduino headers, so tests/button runs it on a PC.
//
// main.cpp feeds it from a task of its own (buttonTask) every
// BTN_SAMPLE_MS, with three touchRead() counts per sample, whatever the
// main loop is doing: a loop pass that waits seconds on the network (#167)
// no longer swallows a tap. The loop then runs the action of each press.
//
//   calibration  the first BTN_CALIB_SAMPLES samples (and again after the
//                sensitivity changes) average an idle baseline; pressed is
//                a count under baseline * sens / 100, released one over
//                baseline * (sens + 5) / 100 (the hysteresis band)
//   median       of the three counts: ESP32 touchRead() emits isolated
//                low-going glitches, and a median rejects any single one
//   debounce     BTN_CONFIRM samples in a row must agree before the state
//                flips, so a short burst of noise is ignored too
//   press        decided on release: held >= longMs is a long press
#pragma once
#include <stdint.h>

namespace smalltv {

enum ButtonPress : uint8_t { BUTTON_NONE = 0, BUTTON_SHORT = 1, BUTTON_LONG = 2 };

class ButtonDebounce {
 public:
  static const uint8_t CALIB_SAMPLES = 16;

  // confirm: samples that must agree (>= 1); longMs: a long press.
  ButtonDebounce(uint8_t confirm, uint32_t longMs) : confirm_(confirm ? confirm : 1), longMs_(longMs) {}

  // One sample: three counts, the time (ms) and the sensitivity setting.
  // Returns the press that ended with it, if any.
  ButtonPress sample(uint16_t a, uint16_t b, uint16_t c, uint32_t nowMs, uint8_t sens) {
    const uint16_t m = median(a, b, c);
    if (sens != sens_) {   // first sample, or the setting changed: calibrate again
      sens_ = sens;
      calibN_ = 0;
      calibSum_ = 0;
      stable_ = false;
      run_ = 0;
    }
    if (calibN_ < CALIB_SAMPLES) {
      calibSum_ += m;
      if (++calibN_ == CALIB_SAMPLES) {
        const uint32_t base = calibSum_ / CALIB_SAMPLES;
        uint8_t up = sens + 5;
        if (up > 99) up = 99;
        thrDown_ = (uint16_t)(base * sens / 100);
        thrUp_ = (uint16_t)(base * up / 100);
      }
      return BUTTON_NONE;
    }
    const bool wantDown = stable_ ? (m < thrUp_) : (m < thrDown_);
    if (wantDown == stable_) { run_ = 0; return BUTTON_NONE; }
    if (++run_ < confirm_) return BUTTON_NONE;
    run_ = 0;
    stable_ = wantDown;
    if (stable_) { downAt_ = nowMs; return BUTTON_NONE; }   // press start: decide on release
    return nowMs - downAt_ >= longMs_ ? BUTTON_LONG : BUTTON_SHORT;
  }

  bool calibrated() const { return calibN_ >= CALIB_SAMPLES; }
  bool down() const { return stable_; }
  uint16_t thrDown() const { return thrDown_; }
  uint16_t thrUp() const { return thrUp_; }

  static uint16_t median(uint16_t a, uint16_t b, uint16_t c) {
    return a > b ? (b > c ? b : (a > c ? c : a)) : (a > c ? a : (b > c ? c : b));
  }

 private:
  uint8_t  confirm_;
  uint32_t longMs_;
  int      sens_ = -1;       // the sensitivity the thresholds are for (-1: none yet)
  uint8_t  calibN_ = 0;
  uint32_t calibSum_ = 0;
  uint16_t thrDown_ = 0, thrUp_ = 0;
  bool     stable_ = false;  // confirmed state
  uint8_t  run_ = 0;         // samples in a row disagreeing with stable_
  uint32_t downAt_ = 0;
};

}  // namespace smalltv
