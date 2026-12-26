// LoopWatch.h: restart the device when loop() has stopped coming round.
//
// Two ESP8266 boards hung with loop() stuck in a call that still yielded to
// the SDK: the yields fed both watchdogs, Wi-Fi went on answering ping
// and mDNS, but the web server, which is served from loop(), never ran again,
// so no OTA either, for days. loop() now marks every pass (beat()), and a
// timer outside the loop (Platform.cpp: an os_timer on the ESP8266, an
// esp_timer on the ESP32 targets) asks stalled() every LOOP_WATCH_TICK_MS.
// After LOOP_STALL_MS without a pass the timer writes a crash record with the
// reason "Loop stalled" and the stage the loop was in, and restarts.
//
// What is not a stall:
// - setup(): the watch is armed by start() at its end, so the Wi-Fi connect,
//   a LittleFS format and the GitHub update at boot are never timed.
// - a firmware upload, a theme or rain map upload, and the GitHub update and
//   check: the caller passes busy, and the beat is moved on while it lasts, so
//   the 60 s count starts again when it ends.
// - a step that is bounded but may take longer than 60 s by itself asks for
//   the time first (extend()): the rain radar's tile download and each pass of
//   its tile decode (60 s budget, RAIN_DECODE_MAX_MS). The watch then waits
//   that long plus LOOP_STALL_MS, so a step that overruns its own bound is
//   still caught.
// - everything else the loop does in one pass is bounded well below 60 s: a
//   TLS handshake gives up after 15 s, an HTTP read after httpTimeout (at most
//   20 s), the ticker fetches one symbol a pass, the calendar reads its feed
//   in steps, a theme install validates a package of at most a few hundred KB.
//
// The same timer also restarts a device whose free heap has stayed under
// LOW_HEAP_FLOOR for LOW_HEAP_MS (LowHeapWatch below). An ESP8266 that ran
// out of memory over hours kept passing through loop(), so the stall check did
// not fire, but every HTTPS fetch was refused for memory, the web server could
// not accept, and the Wi-Fi SDK crashed at last with 2 KB free. The record's
// reason is "Low memory". Not counted during setup() or while busy, as above.
//
// Pure: no Arduino types. Tested on the host (tests/loopwatch/test_loopwatch.cpp).
#pragma once
#include <stdint.h>

static const uint32_t LOOP_STALL_MS      = 60000;   // no pass for this long: restart
static const uint32_t LOOP_WATCH_TICK_MS = 5000;    // how often the timer looks
static const uint32_t LOW_HEAP_FLOOR     = 4096;    // free heap under this ...
static const uint32_t LOW_HEAP_MS        = 120000;  // ... at every tick for this long: restart

// The coarse stage loop() is in, set at a few places in main.cpp, so a stall
// (and any other crash) can say where the loop was. Kept in the crash record
// (CrashRecord.h, the `where` word) and named in /api/status by
// statusStageJson() (StatusJson.h); new values go at the end.
enum LoopStage : uint8_t {
  LOOP_STAGE_NONE = 0,     // not known: before the first pass, or an older record
  LOOP_STAGE_NET,          // netLoop(): Wi-Fi state, mDNS
  LOOP_STAGE_WEB,          // webPortalLoop(): a web request, the GitHub update
  LOOP_STAGE_BUTTON,       // the touch button's action
  LOOP_STAGE_WG,           // the WireGuard tunnel
  LOOP_STAGE_MQTT,         // the Home Assistant MQTT client
  LOOP_STAGE_TCP,          // the orphaned-connection sweep
  LOOP_STAGE_CLOCK,        // night mode and brightness
  LOOP_STAGE_THEME_SAVE,   // the settings save a theme asked for
  LOOP_STAGE_NOTIFY,       // a notification overlay
  LOOP_STAGE_MODE,         // the active mode's service(): its fetch and render
  LOOP_STAGE_IDLE,         // the delay at the end of a pass
};

// The heartbeat. beat() runs on the loop, stalled() on the timer; on the
// ESP8266 the timer only runs while the loop yields, on the ESP32 in another
// task, so both fields are single aligned words.
class LoopWatch {
 public:
  // The end of setup(): from here on a missing pass counts.
  void start(uint32_t now) { beat_ = now; armed_ = true; }
  // Once per loop() pass.
  void beat(uint32_t now) { beat_ = now; }
  // A step of the current pass may take up to `ms` by itself: the beat is put
  // that far ahead, so the stall is counted from the step's own end.
  void extend(uint32_t now, uint32_t ms) { beat_ = now + ms; }
  // The timer: true when the loop has made no pass for LOOP_STALL_MS and the
  // device should restart. While `busy` (an update or an upload) the beat is
  // moved on instead (never back from an extend()), so a long upload is never
  // a stall and the count starts again when it ends. The difference is taken
  // signed: correct across the millis() wrap, and a beat ahead of `now`
  // (extend) is a negative age.
  bool stalled(uint32_t now, bool busy) {
    if (!armed_) return false;
    if (busy) {
      if (age(now) > 0) beat_ = now;
      return false;
    }
    return age(now) >= int32_t(LOOP_STALL_MS);
  }
  int32_t age(uint32_t now) const { return int32_t(now - beat_); }
  bool armed() const { return armed_; }
 private:
  volatile uint32_t beat_ = 0;
  volatile bool armed_ = false;
};

// Low memory: true once every timer tick for LOW_HEAP_MS has seen the free
// heap under LOW_HEAP_FLOOR. The heap is sampled at the ticks only (every
// LOOP_WATCH_TICK_MS), so one sample at or over the floor starts the count
// again, and so do a tick before the watch is armed and a busy one (an upload
// or an update takes heap of its own for a while). Signed difference: correct
// across the millis() wrap.
class LowHeapWatch {
 public:
  bool low(uint32_t now, uint32_t freeHeap, bool armed, bool busy) {
    if (!armed || busy || freeHeap >= LOW_HEAP_FLOOR) { under_ = false; return false; }
    if (!under_) { under_ = true; since_ = now; return false; }
    return int32_t(now - since_) >= int32_t(LOW_HEAP_MS);
  }
 private:
  uint32_t since_ = 0;   // the first tick of the run under the floor
  bool under_ = false;
};

// How many words of the loop's stack to take the trace from: from the stack
// pointer it was suspended at to the stack's end. 0 when the pointer is not in
// the stack (the loop was on the BearSSL stack, which is elsewhere) or not
// word-aligned.
static inline uintptr_t loopTraceWords(uintptr_t sp, uintptr_t lo, uintptr_t hi) {
  if (sp < lo || sp >= hi || (sp & 3)) return 0;
  return (hi - sp) / 4;
}
