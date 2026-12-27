// The loop watch's decision (src/LoopWatch.h): when a missing loop() pass
// means a restart. Native, no libraries.
// c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc tests/loopwatch/test_loopwatch.cpp -o /tmp/smalltv-loopwatch-tests && /tmp/smalltv-loopwatch-tests
#include "LoopWatch.h"
#include <cstdio>

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

int main() {
  // The limits: 60 s, looked at every 5 s, so a stall restarts within 65 s.
  CHECK(LOOP_STALL_MS == 60000);
  CHECK(LOOP_WATCH_TICK_MS > 0 && LOOP_WATCH_TICK_MS < LOOP_STALL_MS / 4);

  {  // not armed (setup() still running): never a stall, however long
    LoopWatch w;
    CHECK(!w.armed());
    CHECK(!w.stalled(0, false));
    CHECK(!w.stalled(10 * LOOP_STALL_MS, false));
    CHECK(!w.stalled(0xFFFFFFFFu, false));
  }
  {  // armed: a stall only from LOOP_STALL_MS without a pass
    LoopWatch w;
    w.start(1000);
    CHECK(w.armed());
    CHECK(!w.stalled(1000, false));
    CHECK(!w.stalled(1000 + LOOP_STALL_MS - 1, false));
    CHECK(w.stalled(1000 + LOOP_STALL_MS, false));
    CHECK(w.age(1000 + LOOP_STALL_MS) == int32_t(LOOP_STALL_MS));
    // a pass starts the count again
    w.beat(50000);
    CHECK(!w.stalled(50000 + LOOP_STALL_MS - 1, false));
    CHECK(w.stalled(50000 + LOOP_STALL_MS, false));
  }
  {  // a loop that keeps passing is never a stall, ticks or not
    LoopWatch w;
    w.start(0);
    bool any = false;
    for (uint32_t t = 0; t < 10u * LOOP_STALL_MS; t += 100) {
      w.beat(t);
      if (t % LOOP_WATCH_TICK_MS == 0) any |= w.stalled(t + 50, false);
    }
    CHECK(!any);
  }
  {  // busy (an update or an upload): never a stall, and the count starts again when it ends
    LoopWatch w;
    w.start(0);
    for (uint32_t t = LOOP_WATCH_TICK_MS; t <= 5 * LOOP_STALL_MS; t += LOOP_WATCH_TICK_MS)
      CHECK(!w.stalled(t, true));
    const uint32_t end = 5 * LOOP_STALL_MS;   // the last busy tick
    CHECK(!w.stalled(end + LOOP_WATCH_TICK_MS, false));
    CHECK(!w.stalled(end + LOOP_STALL_MS - 1, false));
    CHECK(w.stalled(end + LOOP_STALL_MS, false));
  }
  {  // an upload that ends after a long pass is not a stall at once
    LoopWatch w;
    w.start(0);
    CHECK(!w.stalled(LOOP_STALL_MS * 2, true));   // the upload is still running at 120 s
    CHECK(!w.stalled(LOOP_STALL_MS * 2 + LOOP_WATCH_TICK_MS, false));
  }
  {  // the millis() wrap (49.7 days): the age is the unsigned difference
    LoopWatch w;
    w.start(0xFFFFFFFFu - 1000);
    CHECK(!w.stalled(0xFFFFFFFFu, false));
    CHECK(!w.stalled(LOOP_STALL_MS - 1002, false));   // 59,999 ms after the beat, past the wrap
    CHECK(w.stalled(LOOP_STALL_MS - 1001, false));    // 60,000 ms
    CHECK(w.age(5000) == 6001);
    w.beat(0xFFFFFFF0u);
    CHECK(!w.stalled(0x10, false));
    // busy across the wrap
    CHECK(!w.stalled(0x20, true));
    CHECK(!w.stalled(0x20 + LOOP_STALL_MS - 1, false));
    CHECK(w.stalled(0x20 + LOOP_STALL_MS, false));
  }
  {  // extend(): a bounded long step (the rain decode) gets its time plus the 60 s
    LoopWatch w;
    w.start(0);
    w.extend(10000, 60000);   // a 60 s step starts at 10 s
    CHECK(w.age(10000) < 0);
    CHECK(!w.stalled(70000, false));                      // the step's own budget
    CHECK(!w.stalled(70000 + LOOP_STALL_MS - 1, false));  // then the usual 60 s
    CHECK(w.stalled(70000 + LOOP_STALL_MS, false));       // a step past its bound is still caught
    // busy during an extension does not shorten it
    w.extend(200000, 60000);
    CHECK(!w.stalled(210000, true));
    CHECK(!w.stalled(260000 + LOOP_STALL_MS - 1, false));
    CHECK(w.stalled(260000 + LOOP_STALL_MS, false));
    // a pass after the step ends the extension
    w.extend(400000, 60000);
    w.beat(405000);
    CHECK(w.stalled(405000 + LOOP_STALL_MS, false));
    // across the wrap
    w.extend(0xFFFFF000u, 60000);
    CHECK(!w.stalled(0x1000, false));
    CHECK(!w.stalled(0xFFFFF000u + 60000 + LOOP_STALL_MS - 1, false));
    CHECK(w.stalled(0xFFFFF000u + 60000 + LOOP_STALL_MS, false));
  }
  {  // start() again (a second call) re-arms from now
    LoopWatch w;
    w.start(0);
    w.start(100000);
    CHECK(!w.stalled(100000 + LOOP_STALL_MS - 1, false));
  }

  // Low memory: under the floor at every tick for LOW_HEAP_MS.
  CHECK(LOW_HEAP_FLOOR == 4096 && LOW_HEAP_MS == 120000);
  {
    LowHeapWatch h;
    // never before the watch is armed (setup())
    for (uint32_t t = 0; t <= 3 * LOW_HEAP_MS; t += LOOP_WATCH_TICK_MS) CHECK(!h.low(t, 100, false, false));
    // the floor itself is not under it
    for (uint32_t t = 0; t <= 3 * LOW_HEAP_MS; t += LOOP_WATCH_TICK_MS) CHECK(!h.low(t, LOW_HEAP_FLOOR, true, false));
  }
  {  // 120 s under the floor, counted from the first tick under it
    LowHeapWatch h;
    CHECK(!h.low(1000, 2000, true, false));
    CHECK(!h.low(1000 + LOW_HEAP_MS - 1, 2000, true, false));
    CHECK(h.low(1000 + LOW_HEAP_MS, 2000, true, false));
  }
  {  // one sample at or over the floor starts the count again
    LowHeapWatch h;
    uint32_t t = 0;
    for (; t < LOW_HEAP_MS - LOOP_WATCH_TICK_MS; t += LOOP_WATCH_TICK_MS) CHECK(!h.low(t, 1976, true, false));
    CHECK(!h.low(t, LOW_HEAP_FLOOR, true, false));   // one tick back at the floor
    const uint32_t restart = t + LOOP_WATCH_TICK_MS;
    for (t = restart; t < restart + LOW_HEAP_MS; t += LOOP_WATCH_TICK_MS) CHECK(!h.low(t, 1976, true, false));
    CHECK(h.low(restart + LOW_HEAP_MS, 1976, true, false));
  }
  {  // busy (an upload, an update): not counted, and the count starts again after it
    LowHeapWatch h;
    CHECK(!h.low(0, 1000, true, false));
    CHECK(!h.low(LOW_HEAP_MS - 5000, 1000, true, true));
    CHECK(!h.low(LOW_HEAP_MS, 1000, true, false));             // a new run starts here
    CHECK(!h.low(2 * LOW_HEAP_MS - 1, 1000, true, false));
    CHECK(h.low(2 * LOW_HEAP_MS, 1000, true, false));
  }
  {  // across the millis() wrap
    LowHeapWatch h;
    const uint32_t start = 0xFFFFFFFFu - 50000;
    CHECK(!h.low(start, 1000, true, false));
    CHECK(!h.low(start + 60000, 1000, true, false));           // past the wrap
    CHECK(!h.low(start + LOW_HEAP_MS - 1, 1000, true, false));
    CHECK(h.low(start + LOW_HEAP_MS, 1000, true, false));
  }

  // The trace span: from the saved stack pointer to the stack's end, in words;
  // nothing when the pointer is outside the loop's stack or not aligned.
  CHECK(loopTraceWords(0x3fffe000, 0x3fffe000, 0x3ffff000) == 0x1000 / 4);
  CHECK(loopTraceWords(0x3fffefc0, 0x3fffe000, 0x3ffff000) == 0x40 / 4);
  CHECK(loopTraceWords(0x3ffff000, 0x3fffe000, 0x3ffff000) == 0);   // at the end: nothing left
  CHECK(loopTraceWords(0x3fffdffc, 0x3fffe000, 0x3ffff000) == 0);   // below: another stack (BearSSL)
  CHECK(loopTraceWords(0x3fff8000, 0x3fffe000, 0x3ffff000) == 0);
  CHECK(loopTraceWords(0x3fffe002, 0x3fffe000, 0x3ffff000) == 0);   // not aligned
  CHECK(loopTraceWords(0, 0x3fffe000, 0x3ffff000) == 0);            // never suspended

  // The stages keep their numbers: they are stored in crash records that
  // outlive an update (CrashRecord.h, `where`).
  CHECK(LOOP_STAGE_NONE == 0 && LOOP_STAGE_NET == 1 && LOOP_STAGE_WEB == 2 && LOOP_STAGE_MODE == 10 &&
        LOOP_STAGE_IDLE == 11);

  if (failures) { std::printf("%d loop watch check(s) failed\n", failures); return 1; }
  std::printf("loop watch tests passed\n");
  return 0;
}
