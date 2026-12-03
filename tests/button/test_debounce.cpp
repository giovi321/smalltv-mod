// The touch button's press detection (src/ButtonDebounce.h), on a PC: the
// counts a pad gives, sample by sample, as main.cpp's buttonTask feeds them
// every BTN_SAMPLE_MS. Each sample is a new touch measurement (the sensor
// gives one about every 28 ms), so a glitched measurement is one sample.
// c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc tests/button/test_debounce.cpp -o /tmp/smalltv-button-tests
#include <cstdio>
#include <vector>
#include "ButtonDebounce.h"

using namespace smalltv;

// As src/config.h has them (config.h itself needs the board headers).
static const uint8_t  CONFIRM = 3;     // BTN_CONFIRM
static const uint32_t LONG_MS = 1000;  // BTN_LONG_MS
static const uint32_t SAMPLE_MS = 30;  // BTN_SAMPLE_MS

static int g_checks = 0, g_fail = 0;
#define CHECK(c, msg) do { g_checks++; if (!(c)) { g_fail++; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, msg); } } while (0)

static const uint16_t IDLE = 1000, TOUCH = 600;   // counts: a finger lowers them
static const uint8_t  SENS = 85;                  // pressed under 850, released over 900

// A pad sampled every SAMPLE_MS, from t = 0.
struct Pad {
  ButtonDebounce db{CONFIRM, LONG_MS};
  uint32_t now = 0;
  uint8_t sens = SENS;
  std::vector<ButtonPress> presses;
  void sample(uint16_t v) {
    const ButtonPress p = db.sample(v, now, sens);
    if (p != BUTTON_NONE) presses.push_back(p);
    now += SAMPLE_MS;
  }
  void hold(uint16_t v, uint32_t ms) { for (uint32_t t = 0; t < ms; t += SAMPLE_MS) sample(v); }
  void calibrate() { hold(IDLE, ButtonDebounce::CALIB_SAMPLES * SAMPLE_MS); }
};

int main() {
  {  // Calibration from the idle counts; nothing is pressed meanwhile.
    Pad p;
    p.hold(TOUCH, (ButtonDebounce::CALIB_SAMPLES - 1) * SAMPLE_MS);
    CHECK(!p.db.calibrated() && p.presses.empty(), "no press while calibrating");
    Pad q;
    q.calibrate();
    CHECK(q.db.calibrated() && q.db.thrDown() == 850 && q.db.thrUp() == 900, "thresholds from the baseline");
  }
  {  // A tap of 150 ms: one short press, on release.
    Pad p;
    p.calibrate();
    p.hold(TOUCH, 150);
    CHECK(p.presses.empty() && p.db.down(), "pressed: nothing until the release");
    p.hold(IDLE, 100);
    CHECK(p.presses.size() == 1 && p.presses[0] == BUTTON_SHORT, "a tap is a short press");
  }
  {  // Held for LONG_MS: a long press then, while still held; once; nothing
     // on release; and the next tap is a short press again.
    Pad p;
    p.calibrate();
    p.hold(TOUCH, LONG_MS - 100);
    CHECK(p.presses.empty(), "held under LONG_MS: nothing yet");
    p.hold(TOUCH, 100 + (CONFIRM + 1) * SAMPLE_MS);
    CHECK(p.presses.size() == 1 && p.presses[0] == BUTTON_LONG && p.db.down(), "held for LONG_MS: a long press, finger still on");
    p.hold(TOUCH, 3000);
    p.hold(IDLE, 200);
    CHECK(p.presses.size() == 1 && !p.db.down(), "held on, then released: nothing more");
    p.hold(TOUCH, 150);
    p.hold(IDLE, 100);
    CHECK(p.presses.size() == 2 && p.presses[1] == BUTTON_SHORT, "then a tap is a short press");
  }
  {  // The shortest tap the debounce takes: CONFIRM samples down, then up.
    Pad p;
    p.calibrate();
    p.hold(TOUCH, CONFIRM * SAMPLE_MS);
    p.hold(IDLE, CONFIRM * SAMPLE_MS);
    CHECK(p.presses.size() == 1 && p.presses[0] == BUTTON_SHORT, "a 90 ms tap still counts");
    Pad q;
    q.calibrate();
    q.hold(TOUCH, (CONFIRM - 1) * SAMPLE_MS);
    q.hold(IDLE, 200);
    CHECK(q.presses.empty(), "a shorter burst is noise");
  }
  {  // Glitched measurements, one at a time or CONFIRM - 1 in a row, often:
     // each is that many samples, too few for a press.
    Pad p;
    p.calibrate();
    for (int i = 0; i < 50; i++) { p.sample(10); p.hold(IDLE, 2 * SAMPLE_MS); }
    for (int i = 0; i < 50; i++) { p.hold(10, (CONFIRM - 1) * SAMPLE_MS); p.sample(IDLE); }
    CHECK(p.presses.empty() && !p.db.down(), "glitched measurements are ignored");
  }
  {  // Hysteresis: a count between the thresholds keeps the state it has.
    Pad p;
    p.calibrate();
    p.hold(870, 300);
    CHECK(p.presses.empty() && !p.db.down(), "between the thresholds: stays released");
    p.hold(TOUCH, 100);
    p.hold(870, 300);
    CHECK(p.db.down() && p.presses.empty(), "between the thresholds: stays pressed");
    p.hold(IDLE, CONFIRM * SAMPLE_MS);
    CHECK(p.presses.size() == 1, "released over the upper threshold");
  }
  {  // A new sensitivity calibrates again, from the next samples.
    Pad p;
    p.calibrate();
    p.sens = 70;
    p.hold(IDLE, 2 * SAMPLE_MS);
    CHECK(!p.db.calibrated(), "recalibrating after a change");
    p.hold(IDLE, (ButtonDebounce::CALIB_SAMPLES - 2) * SAMPLE_MS);
    CHECK(p.db.calibrated() && p.db.thrDown() == 700 && p.db.thrUp() == 750, "thresholds for the new setting");
    p.hold(800, 200);   // under the old threshold, over the new one
    CHECK(!p.db.down(), "the new threshold applies");
  }
  {  // The case of #167: taps while the loop is held for seconds. The task
     // samples on its own, so each comes out as a press; before, sampling
     // once per pass, an 8 s pass saw at most one sample of the whole tap.
    Pad p;
    p.calibrate();
    for (int i = 0; i < 3; i++) { p.hold(IDLE, 2000); p.hold(TOUCH, 120); }
    p.hold(IDLE, 2000);
    CHECK(p.presses.size() == 3, "three taps in one 8 s pass: three presses");
  }

  std::printf("button tests: %d checks, %d failed\n", g_checks, g_fail);
  return g_fail ? 1 : 0;
}
