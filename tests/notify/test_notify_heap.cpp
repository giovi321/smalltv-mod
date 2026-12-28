// The notification items (the one on screen and the queue behind it) are taken
// from the heap when a notification is accepted and given back when the last one
// is gone. This runs the real NotifyMode.cpp and NotifyAnims.cpp on the host
// against stand-in core headers, with a heap that can be made to run out.
//
// What must hold:
//  - Idle: no block is taken, and every public call is harmless (no crash, no
//    drawing).
//  - A request that is refused as malformed takes no block.
//  - An accepted request takes ONE block for the current item and the whole
//    queue; a queued second or third request, a repeat of what is on screen and
//    a request that pre-empts it all reuse that block.
//  - The block is given back when the last item retires: by its own expiry, by
//    dismiss(), and by the next request finding a run that was never serviced.
//  - A failed allocation answers "no memory" (a result of its own, not "queue
//    full"), arms nothing, leaves nothing taken, and the next request works as
//    soon as memory is back.
//  - The items are only read while they exist. The block is plain malloc memory
//    here, so AddressSanitizer (tests/notify/run.sh) stops a read after the free.
//
// The result code is written as a number on purpose: the order of NotifyResult is
// ACCEPTED, REJECTED, QUEUE_FULL, NO_MEMORY, and a test that names the new
// enumerator would not build against the code from before it existed.
#include <Arduino.h>
#include <new>
#include <stdio.h>
#include <string.h>
#include <Arduino_GFX_Library.h>
#include "NotifyMode.h"
#include "NotifyPack.h"
#include "NotifyStream.h"
#include "NotifyAnims.h"
#include <LittleFS.h>
TestFS LittleFS;
namespace notifyPack {
static bool enough = true;
bool room() { return enough; }
}
#include "Gfx.h"

// ---- stand-ins the real sources link against --------------------------------
static uint32_t g_now = 1000;
uint32_t millis() { return g_now; }

static Arduino_GFX g_gfx;
Arduino_GFX* gfxDev() { return &g_gfx; }
uint16_t gfxTint(uint16_t rgb565) { return rgb565; }
int gfxTextW(const char* s, uint8_t size) { return (int)strlen(s) * 6 * size; }
void gfxDrawCentered(const char* s, int, uint8_t, uint16_t) {
  g_gfx.prints++;
  strncpy(g_gfx.lastText, s, sizeof g_gfx.lastText - 1);
}

// ---- a heap that can run out ---------------------------------------------------
// Only the nothrow forms count: that is the form the device code must use (the
// ESP8266 core has no exceptions, and a plain `new` that fails panics). Every
// block taken this way is listed, so "given back" can be checked, and the Nth
// one from arming can be made to fail.
struct Block { void* p; size_t n; };
static Block g_blocks[32];
static int    g_failIn = 0;      // 1 = the next one fails, 2 = the one after, ... 0 = never
static int    g_seen = 0;        // nothrow allocations tried since reset
static size_t g_firstSize = 0;   // size of the first one tried

static void* takeBlock(size_t n) {
  g_seen++;
  if (g_seen == 1) g_firstSize = n;
  if (g_failIn && --g_failIn == 0) return nullptr;
  void* p = malloc(n ? n : 1);
  if (!p) return nullptr;
  for (Block& b : g_blocks)
    if (!b.p) { b.p = p; b.n = n; return p; }
  return p;   // table full: not tracked
}
static void giveBlock(void* p) {
  if (!p) return;
  for (Block& b : g_blocks)
    if (b.p == p) { b.p = nullptr; b.n = 0; break; }
  free(p);
}
static size_t liveBytes() { size_t t = 0; for (const Block& b : g_blocks) if (b.p) t += b.n; return t; }
static int    liveBlocks() { int t = 0; for (const Block& b : g_blocks) if (b.p) t++; return t; }

void* operator new(std::size_t n, const std::nothrow_t&) noexcept { return takeBlock(n); }
void* operator new[](std::size_t n, const std::nothrow_t&) noexcept { return takeBlock(n); }
void operator delete(void* p) noexcept { giveBlock(p); }
void operator delete[](void* p) noexcept { giveBlock(p); }
void operator delete(void* p, std::size_t) noexcept { giveBlock(p); }
void operator delete[](void* p, std::size_t) noexcept { giveBlock(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { giveBlock(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { giveBlock(p); }

// ---- checks ------------------------------------------------------------------------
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

// NotifyResult, by number (see the top of the file).
enum { R_ACCEPTED = 0, R_REJECTED = 1, R_QUEUE_FULL = 2, R_NO_MEMORY = 3 };
static int ask(const char* type, const char* label = nullptr, int prio = -1,
               uint32_t ttl = 0) {
  NotifyRequest r;
  r.type = type;
  r.label = label;
  r.prio = prio;
  r.ttlSec = ttl;
  return (int)g_notifyMode.request(r);
}

static Settings g_settings;
static void tick() { g_notifyMode.service(g_settings); }

// Move the clock and let the mode run once, as the loop does.
static void advanceMs(uint32_t ms) { g_now += ms; tick(); }

// Run the panel until nothing is left, one expiry at a time. Returns how many
// items were shown.
static int drain() {
  int shown = 0;
  for (int i = 0; i < 20 && g_notifyMode.active(); i++) {
    tick();
    shown++;
    g_now += 125 * 1000;   // past the longest hold
    tick();
  }
  return shown;
}

static const uint32_t kBlock = (uint32_t)(NOTIFY_QUEUE_DEPTH + 1) * sizeof(NotifyItem);

int main() {
  // ---- idle: nothing taken, everything harmless -----------------------------
  CHECK(liveBlocks() == 0, "idle: no block (%d)", liveBlocks());
  CHECK(g_seen == 0, "idle: nothing was even tried (%d)", g_seen);
  CHECK(sizeof(NotifyMode) < (NOTIFY_QUEUE_DEPTH + 1) * sizeof(NotifyItem),
        "the mode no longer holds the items itself: sizeof(NotifyMode) = %u, items = %u",
        (unsigned)sizeof(NotifyMode), (unsigned)kBlock);
  CHECK(!g_notifyMode.active(), "idle: not active");
  CHECK(g_notifyMode.queued() == 0, "idle: nothing queued");
  CHECK(g_notifyMode.heldMs() == 0, "idle: held 0 ms (%u)", (unsigned)g_notifyMode.heldMs());
  tick();
  g_notifyMode.dismiss();
  g_notifyMode.wake(g_settings);
  g_notifyMode.freeForRequest();
  advanceMs(5000);
  CHECK(g_gfx.prints == 0 && g_gfx.fills == 0, "idle: nothing was drawn");
  CHECK(liveBlocks() == 0 && g_seen == 0, "idle calls take nothing");

  // ---- a refused request takes no block -------------------------------------
  CHECK(ask("nonsense") == R_REJECTED, "an unknown type is refused");
  {
    NotifyRequest r;
    r.type = "info";
    r.anim = "no-such-animation";
    CHECK((int)g_notifyMode.request(r) == R_REJECTED, "an unknown animation is refused");
    r.anim = nullptr;
    r.color = "not-a-colour";
    CHECK((int)g_notifyMode.request(r) == R_REJECTED, "an unknown colour is refused");
  }
  CHECK(g_seen == 0 && liveBlocks() == 0, "refused requests took nothing (tried %d, live %d)",
        g_seen, liveBlocks());
  CHECK(!g_notifyMode.active(), "a refused request arms nothing");

  // ---- a request takes one block, of the whole queue ------------------------
  CHECK(ask("info", "first") == R_ACCEPTED, "the first request is accepted");
  CHECK(liveBlocks() == 1, "one block while shown (%d)", liveBlocks());
  CHECK(g_seen == 1, "one allocation tried (%d)", g_seen);
  CHECK(g_firstSize == kBlock, "the block holds the current item and the queue: %u B, expected %u B",
        (unsigned)g_firstSize, (unsigned)kBlock);
  CHECK(liveBytes() == kBlock, "live bytes %u", (unsigned)liveBytes());
  CHECK(g_notifyMode.active(), "the overlay owns the panel");
  tick();
  CHECK(!strcmp(g_gfx.lastText, "first"), "the label on the panel is the item: '%s'", g_gfx.lastText);

  // ---- the same block serves a repeat, a queued item and a pre-empting one ---
  g_seen = 0;
  CHECK(ask("info", "first") == R_ACCEPTED, "a repeat of what is on screen is accepted");
  CHECK(ask("done", "second", 0) == R_ACCEPTED, "a second request is queued");
  CHECK(g_notifyMode.queued() == 1, "one queued (%u)", (unsigned)g_notifyMode.queued());
#if NOTIFY_QUEUE_DEPTH >= 2
  CHECK(ask("waiting", "third", 0) == R_ACCEPTED, "a third request is queued");
  CHECK(g_notifyMode.queued() == 2, "two queued (%u)", (unsigned)g_notifyMode.queued());
  CHECK(ask("waiting", "third", 0) == R_ACCEPTED, "a repeat of a queued one is accepted");
  CHECK(g_notifyMode.queued() == 2, "still two queued (%u)", (unsigned)g_notifyMode.queued());
#endif
  CHECK(g_seen == 0, "a repeat, a queued item and a repeat of one took no new block (%d)", g_seen);
  CHECK(liveBlocks() == 1 && liveBytes() == kBlock, "still the one block (%d)", liveBlocks());
  // A request that outranks what is on screen takes the panel and drops it.
  CHECK(ask("alert", "urgent") == R_ACCEPTED, "a higher priority pre-empts");
  CHECK(g_seen == 0 && liveBlocks() == 1, "the pre-empting request reused the block (%d tried)", g_seen);
  tick();
  CHECK(!strcmp(g_gfx.lastText, "urgent"), "the pre-empting item is on the panel: '%s'", g_gfx.lastText);
  // Fill the queue with items as important as the one on screen, then ask for
  // something less important: it has nothing to displace and is refused. The
  // block is untouched.
  for (int i = 0; i < NOTIFY_QUEUE_DEPTH + 2; i++) {
    char label[16];
    snprintf(label, sizeof label, "extra%d", i);
    CHECK(ask("alert", label, NOTIFY_PRIO_MAX - 1) == R_ACCEPTED, "an equal priority is queued (%d)", i);
  }
  CHECK(g_notifyMode.queued() == NOTIFY_QUEUE_DEPTH, "the queue is full (%u)", (unsigned)g_notifyMode.queued());
  CHECK(ask("info", "too late", 0) == R_QUEUE_FULL, "a full queue answers QUEUE_FULL");
  CHECK(g_seen == 0 && liveBlocks() == 1, "a full queue took no new block (%d tried)", g_seen);

  // ---- the items are read after they were moved ------------------------------
  // The queue advances in the block: what was waiting becomes the current item.
  const unsigned queuedBefore = g_notifyMode.queued();
  g_now += 125 * 1000;   // the current item has run out
  tick();                // the next one starts (and is drawn on the next tick)
  CHECK(g_notifyMode.queued() == queuedBefore - 1, "the queue advanced by one (%u -> %u)",
        queuedBefore, (unsigned)g_notifyMode.queued());
  CHECK(g_notifyMode.active(), "the next item owns the panel");
  CHECK(liveBlocks() == 1, "the block stays while items wait (%d)", liveBlocks());
  tick();
  CHECK(!strncmp(g_gfx.lastText, "extra", 5), "the queued item is what is drawn: '%s'", g_gfx.lastText);

  // ---- the last retire gives the block back ---------------------------------
  const int shown = drain();
  CHECK(shown >= 2, "the queue was shown in turn (%d items)", shown);
  CHECK(!g_notifyMode.active(), "nothing left on the panel");
  CHECK(liveBlocks() == 0, "the last retire gave the block back (%d live)", liveBlocks());
  CHECK(g_notifyMode.queued() == 0, "nothing queued");
  CHECK(g_notifyMode.heldMs() > 0, "the run is still credited after the free (%u ms)",
        (unsigned)g_notifyMode.heldMs());
  const unsigned heldAfter = (unsigned)g_notifyMode.heldMs();
  tick();
  g_notifyMode.dismiss();
  advanceMs(1000);
  CHECK(liveBlocks() == 0, "idle again: nothing taken");
  CHECK(g_notifyMode.heldMs() == heldAfter, "the credit is frozen");

  // ---- dismiss(): the next tick retires it and gives the block back ----------
  g_seen = 0;
  CHECK(ask("info", "dismissed") == R_ACCEPTED, "a new run is accepted");
  CHECK(liveBlocks() == 1 && g_seen == 1, "a new block for a new run (live %d, tried %d)", liveBlocks(), g_seen);
  tick();
  g_notifyMode.dismiss();
  advanceMs(10);
  CHECK(!g_notifyMode.active(), "dismissed");
  CHECK(liveBlocks() == 0, "dismiss gave the block back (%d live)", liveBlocks());

  // ---- a run that expired but was never serviced -------------------------------
  // (safe mode and setup mode do not reach service()): the next request retires
  // it, which gives the block back, and takes a block of its own.
  g_seen = 0;
  CHECK(ask("info", "unserviced") == R_ACCEPTED, "accepted");
  g_now += 125 * 1000;   // expired; service() never ran
  CHECK(!g_notifyMode.active(), "expired by the clock");
  CHECK(liveBlocks() == 1, "the block is still there until something retires the run (%d)", liveBlocks());
  CHECK(ask("info", "after") == R_ACCEPTED, "a request over an expired run is accepted");
  CHECK(liveBlocks() == 1, "one block, not two (%d)", liveBlocks());
  CHECK(g_notifyMode.queued() == 0, "the expired run's queue is gone");
  tick();
  CHECK(!strcmp(g_gfx.lastText, "after"), "the new run's item is on the panel: '%s'", g_gfx.lastText);
  drain();
  CHECK(liveBlocks() == 0, "and it is given back too (%d)", liveBlocks());

  // ---- a failed allocation ----------------------------------------------------
  // Nothing armed, nothing left taken, a result of its own, and no retry loop: the
  // next request after memory is back just works.
  g_failIn = 1;
  g_seen = 0;
  const unsigned heldBeforeFail = (unsigned)g_notifyMode.heldMs();
  const unsigned printsBeforeFail = g_gfx.prints;
  CHECK(ask("info", "no room") == R_NO_MEMORY, "a failed allocation answers NO_MEMORY, not QUEUE_FULL");
  CHECK(g_seen == 1, "it tried once and did not loop (%d)", g_seen);
  g_failIn = 0;
  CHECK(!g_notifyMode.active(), "nothing armed");
  CHECK(g_notifyMode.queued() == 0, "nothing queued");
  CHECK(liveBlocks() == 0, "nothing taken (%d live)", liveBlocks());
  CHECK(g_notifyMode.heldMs() == heldBeforeFail, "the carousel credit did not change");
  tick();
  advanceMs(30 * 1000);
  CHECK(g_gfx.prints == printsBeforeFail, "nothing was drawn");
  CHECK(liveBlocks() == 0, "still nothing taken after the loop ran");
  // Memory is back.
  CHECK(ask("info", "retry") == R_ACCEPTED, "the next request works");
  CHECK(liveBlocks() == 1, "and takes its block (%d)", liveBlocks());
  tick();
  CHECK(!strcmp(g_gfx.lastText, "retry"), "the retry is on the panel, not the failed one: '%s'", g_gfx.lastText);
  drain();
  CHECK(liveBlocks() == 0, "given back at the end (%d)", liveBlocks());

  // A refusal for no memory when a finished-but-unserviced run is still there:
  // that run is retired (its block given back) and nothing half-written remains.
  CHECK(ask("info", "stale") == R_ACCEPTED, "a run");
  g_now += 125 * 1000;
  g_failIn = 1;
  CHECK(ask("info", "no room either") == R_NO_MEMORY, "NO_MEMORY over an expired run");
  g_failIn = 0;
  CHECK(!g_notifyMode.active(), "nothing armed");
  CHECK(liveBlocks() == 0, "the expired run's block was given back (%d)", liveBlocks());
  tick();
  CHECK(ask("info", "fine") == R_ACCEPTED, "and the device recovers");
  drain();
  CHECK(liveBlocks() == 0, "clean at the end (%d)", liveBlocks());

  // A failed allocation never costs a queued or running overlay: a request that
  // needs no block does not try for one, so it cannot fail.
  CHECK(ask("info", "running") == R_ACCEPTED, "a run");
  g_failIn = 1;
  g_seen = 0;
  CHECK(ask("info", "running") == R_ACCEPTED, "a repeat does not need memory");
  CHECK(ask("done", "waits", 0) == R_ACCEPTED, "a queued item does not need memory");
  CHECK(g_seen == 0, "no allocation was tried (%d)", g_seen);
  g_failIn = 0;
  CHECK(liveBlocks() == 1, "the block is untouched");
  drain();
  CHECK(liveBlocks() == 0, "given back");

  // ---- queued items sit behind the current one and come out in order -----------
  // Added after a mutation (the queue written over the current item) survived the
  // tests above: a label too long for the panel scrolls, and every scroll step
  // draws the CURRENT item, so what is printed says which item the block holds in
  // its first slot.
  {
    const char* kLong = "a long label that scrolls across the whole panel";
    CHECK(ask("info", kLong, 0) == R_ACCEPTED, "a scrolling label is accepted");
    CHECK(ask("done", "second one", 0) == R_ACCEPTED, "a second is queued");
    CHECK(ask("waiting", "third one", 0) == R_ACCEPTED, "a third is queued");
    tick();                          // the first full draw
    g_gfx.lastText[0] = '\0';
    advanceMs(NOTIFY_SCROLL_PAUSE_MS + 100);   // one scroll step
    CHECK(!strcmp(g_gfx.lastText, kLong), "the queue did not overwrite the current item: '%s'", g_gfx.lastText);
    g_notifyMode.dismiss();
    advanceMs(10);                   // the second takes the panel
    tick();
    CHECK(!strcmp(g_gfx.lastText, "second one"), "the second comes out first: '%s'", g_gfx.lastText);
    g_notifyMode.dismiss();
    advanceMs(10);
    tick();
    CHECK(!strcmp(g_gfx.lastText, "third one"), "then the third: '%s'", g_gfx.lastText);
    CHECK(g_notifyMode.queued() == 0, "nothing left behind it");
    drain();
    CHECK(liveBlocks() == 0, "given back (%d)", liveBlocks());
  }

  {
    using namespace notifyPack;
    Header h = {{'S','A','N',0}, "donut", 48, 18, {4,4}, {}};
    const size_t bytes = sizeof(Header) + 3 * MaxFrames;
    CHECK(h.valid(bytes, notifyAnimFind), "48 frames fit");
    CHECK(!h.valid(bytes - 1, notifyAnimFind), "short header payload");
    h.reserved[26] = 1;
    CHECK(!h.valid(bytes, notifyAnimFind), "reserved bytes");
    h.reserved[26] = 0;
    for (auto name : {"done","waiting","jumping","waving","info","warn","bang","pulse","", "../test", "bad id"}) {
      Header bad = h;
      strcpy(bad.id, name);
      CHECK(!bad.valid(bytes, notifyAnimFind), "reserved or invalid id %s", name);
    }
    for (int frames : {0, 49, 255}) {
      Header bad = h;
      bad.frames = frames;
      CHECK(!bad.valid(MaxBytes, notifyAnimFind), "frame cap");
    }
    for (int ticks : {0, 9, 201}) {
      Header bad = h;
      bad.ticks = ticks;
      CHECK(!bad.valid(bytes, notifyAnimFind), "timing cap");
    }
    Header bad = h;
    for (unsigned i = 0; i < sizeof(h.magic); ++i) {
      bad = h;
      bad.magic[i] = '2';
      CHECK(!bad.valid(bytes, notifyAnimFind), "invalid signature byte %u", i);
    }
    bad = h;
    memset(bad.id, 'x', sizeof(bad.id));
    CHECK(!bad.valid(bytes, notifyAnimFind), "unterminated name");
    h.frames = 2;
    memcpy(LittleFS.bytes, &h, sizeof(h));
    const uint8_t runs[] = {1,0,2,0,15,0xff,0xff};
    memcpy(LittleFS.bytes + sizeof(h), runs, sizeof(runs));
    LittleFS.len = sizeof(h) + sizeof(runs);
    g_failIn = 1;
    CHECK(!load(Path, installed) && !liveBlocks(), "validation allocation failure");
    CHECK(load(Path, installed) && !liveBlocks() && LittleFS.closed == 1, "validation closes file");
    NotifyRequest custom;
    custom.anim = "donut";
    CHECK(g_notifyMode.request(custom) == NOTIFY_ACCEPTED, "installed animation");
    g_gfx.rows = 0;
    tick();
    const int allocations = g_seen;
    advanceMs(89);
    CHECK(g_gfx.rows == 4 && liveBlocks() == 2, "one player and one queue");
    advanceMs(1);
    CHECK(g_gfx.rows == 8, "second frame");
    advanceMs(90);
    CHECK(g_gfx.rows == 12 && g_seen == allocations && LittleFS.opened == 2, "wrap without reopening or allocating");
    // main checks active() before service(), even on the first expired tick.
    g_now += 125000;
    CHECK(!g_notifyMode.active() && LittleFS.closed == 2 && liveBlocks() == 1, "expiry without service");
    tick();
    CHECK(!liveBlocks(), "retire after expiry");

    CHECK(g_notifyMode.request(custom) == NOTIFY_ACCEPTED, "custom playback");
    tick();
    CHECK(ask("info", "queued", 0) == R_ACCEPTED && g_notifyMode.queued() == 1, "queue builtin");
    CHECK(LittleFS.opened == LittleFS.closed + 1, "queueing keeps current file");
    g_notifyMode.dismiss();
    CHECK(LittleFS.opened == LittleFS.closed && liveBlocks() == 1, "dismiss releases player immediately");
    tick();
    CHECK(liveBlocks() == 1, "builtin successor needs no player");
    drain();

    CHECK(g_notifyMode.request(custom) == NOTIFY_ACCEPTED, "restart custom");
    tick();
    CHECK(g_notifyMode.request(custom) == NOTIFY_ACCEPTED && liveBlocks() == 1, "refresh releases old player");
    tick();
    CHECK(ask("alert", "urgent") == R_ACCEPTED && LittleFS.opened == LittleFS.closed, "preemption closes file");
    drain();
    CHECK(ask("info", "builtin", 0) == R_ACCEPTED, "start builtin");
    tick();
    custom.prio = NOTIFY_PRIO_MAX;
    CHECK(g_notifyMode.request(custom) == NOTIFY_ACCEPTED && liveBlocks() == 1, "custom preempts builtin lazily");
    tick();
    CHECK(liveBlocks() == 2, "custom acquired player");
    CHECK(ask("info", "next", 0) == R_ACCEPTED, "queue successor");
    advanceMs(125000);
    CHECK(liveBlocks() == 1 && LittleFS.opened == LittleFS.closed, "expiry with queued successor");
    drain();

    for (int failure = 0; failure < 4; ++failure) {
      CHECK(g_notifyMode.request(custom) == NOTIFY_ACCEPTED, "arm before failure");
      enough = failure != 0;
      if (failure == 1) g_failIn = 1;
      LittleFS.failOpen = failure == 2;
      if (failure == 3) tick();
      LittleFS.failRead = failure == 3;
      advanceMs(90);
      CHECK(!g_notifyMode.active() && LittleFS.opened == LittleFS.closed, "stop on failure %d", failure);
      tick();
      CHECK(!liveBlocks(), "no leak on failure %d", failure);
      enough = true;
      LittleFS.failOpen = LittleFS.failRead = false;
    }
    installed = Header{};
    CHECK(g_notifyMode.request(custom) == NOTIFY_REJECTED, "removed animation");
  }

  {
    using namespace notifyPack;
    struct File {
      uint8_t bytes[128] = {};
      size_t pos = 0, len = 0;
      bool seek(size_t at) { pos = at; return at <= len; }
      size_t size() const { return len; }
      size_t read(uint8_t* out, size_t n) {
        if (pos+n > len) return 0;
        memcpy(out, bytes+pos, n);
        pos += n;
        return n;
      }
    } f;
    Header h = {{'S','A','N',0}, "orbit", 2, 17, {4,4}, {}};
    uint8_t* data = f.bytes + sizeof(Header);
    f.len = sizeof(Header)+7;
    data[0] = 1; data[2] = 2;
    data[4] = 15; data[5] = 0xff; data[6] = 0xff;
    unsigned rows = 0, ink = 0;
    auto emit = [&](unsigned y, uint16_t* row, unsigned w) {
      CHECK(y == rows && w == 4, "scanline position");
      ++rows;
      for (unsigned j=0; j<w; ++j) ink += row[j] == 0x07e0;
    };
    Scratch scratch;
    auto valid = [&]() {
      return h.valid(f.len, notifyAnimFind) && stream(f,h,scratch,-1,0,emit);
    };
    CHECK(valid() && !rows && h.hold()==85, "validate both runs without drawing");
    CHECK(stream(f,h,scratch,1,0x07e0,emit) && ink==16 && rows==4, "accent and seek");
    CHECK(!stream(f,h,scratch,2,0,emit), "frame out of bounds");
    data[4] = 16;
    CHECK(!valid(), "too many pixels");
    data[4] = 14;
    CHECK(!valid(), "too few pixels");
    data[4] = 15; data[2] = 1;
    CHECK(!valid(), "trailing bytes");
    data[2] = 2;
    h.frames = 49;
    CHECK(!h.valid(f.len, notifyAnimFind), "extended frame cap");
    h.frames = 1;
    CHECK(!h.valid(MaxBytes+1, notifyAnimFind), "extended file cap");
    h.geometry[2] = h.geometry[3] = 4;
    h.geometry[4] = 1;
    f.len = sizeof(Header)+10;
    memset(data,0,10);
    data[0]=16; data[1]=5; data[4]=8;
    rows=ink=0;
    CHECK(valid() && stream(f,h,scratch,0,0x07e0,emit) && rows==4 && ink==3, "glyph mask");
    data[9]=1;
    CHECK(!valid(), "missing glyph");
    data[9]=0; data[0]=17;
    CHECK(!valid(), "invalid brightness");
    data[0]=16; h.geometry[2]=0;
    CHECK(!valid(), "zero tile width");
    h.geometry[2]=4; h.geometry[0]=5;
    CHECK(!valid(), "fractional tile");
    CHECK(liveBlocks()==0, "decoder does not allocate");
  }

  // ---- many runs, nothing leaks --------------------------------------------------
  for (int i = 0; i < 50; i++) {
    CHECK(ask("info", "loop") == R_ACCEPTED, "run %d accepted", i);
    ask("alert", "loop2");
    drain();
  }
  CHECK(liveBlocks() == 0 && liveBytes() == 0, "50 runs: nothing left taken (%d blocks, %u B)",
        liveBlocks(), (unsigned)liveBytes());

  printf("%d checks, %d failed\n", g_checks, g_failed);
  return g_failed ? 1 : 0;
}
