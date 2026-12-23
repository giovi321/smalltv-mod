// TlsCost.h - diagnostic build only: what one HTTPS fetch costs in heap on the
// ESP8266, to check the TLS gate's constants (TlsGate.h, #135, #239).
//
// On with -D TLS_COST_DIAG in an ESP8266 env (platformio.ini, env:smalltv and
// the envs that extend it). Without it every hook below is an empty inline
// function, so the host tests and the ESP32 targets build as before.
//
// A fetch is a window: tlsCostBegin() right before the TLS client is made
// (after the gate, after any theme release), tlsCostCode() once the request
// has an answer (the client and its buffers are still up), tlsCostEnd() once
// the client is destroyed. Meanwhile the 100 ms sampler in Platform.cpp
// (lowsTick) reads the free heap, the largest block and the BearSSL stack
// thunk on every tick. With UMM_STATS_FULL the allocator's own low-water mark
// is reset at the start and read at the end: it sees the lows inside the
// handshake math too, where no tick can run.
//
// Fetches run one at a time on the loop, so one window is enough. A begin
// while a window is open drops the open one and counts it in `overlaps`.
// The windows change nothing in the fetch itself.
#pragma once
#include <stdint.h>

enum TlsCostKind : uint8_t {
  TC_YAHOO, TC_CASH_QUOTE, TC_CASH_CHART, TC_GH_QUOTE, TC_TICKER_HOOK,
  TC_THEME, TC_CALENDAR, TC_USAGE, TC_UPDATE, TC_RADAR, TC_MFLN,
  TC_KINDS
};

#if defined(TLS_COST_DIAG) && defined(SMALLTV_ESP8266)
#define TLS_COST_ON 1

// The last fetches, newest last in /api/status.
static const uint8_t TLS_COST_RING = 8;

enum : uint8_t {
  TC_SESSION = 1,   // the client had a session: `cipher` and `resumed` are known
  TC_RESUMED = 2,   // the server took the stored session (abbreviated handshake)
};

// One fetch. Heap values in bytes; 0xFFFF where a value did not fit.
struct TlsCostRec {
  uint8_t kind = 0, flags = 0, ticks = 0;
  int16_t code = 0;          // HTTP code, negative HTTPClient error; MFLN probe: 1 yes, 0 no
  uint16_t rx = 0;           // receive buffer asked for; 0 is the core's default (16 KB records)
  uint16_t before = 0, beforeBlk = 0;   // free heap and largest block right before the client
  uint16_t low = 0;          // lowest free heap during the fetch: the allocator's mark (UMM_STATS_FULL)
  uint16_t lowTick = 0;      // the same from the 100 ms ticks and the explicit samples only
  uint16_t lowBlk = 0;       // lowest largest block, ticks and samples
  uint16_t after = 0;        // free heap once the client is destroyed
  uint16_t thunk = 0;        // stack thunk bytes used by this fetch (0: never seen allocated)
  uint16_t cipher = 0;       // negotiated suite, from the session (TC_SESSION only)
  uint16_t maxAlloc = 0;     // the allocator's largest request since boot, when this fetch raised it
  uint32_t ms = 0;
};

struct TlsCostKindStats {
  uint16_t n = 0;
  uint16_t maxFull = 0;      // largest before - low over full handshakes (and fetches without a session)
  uint16_t maxResumed = 0;   // the same over resumed handshakes
  uint16_t minLowBlk = 0xFFFF;
};

struct TlsCostStats {
  TlsCostKindStats kinds[TC_KINDS];
  TlsCostRec ring[TLS_COST_RING];
  uint8_t head = 0, used = 0;
  uint16_t overlaps = 0;
  uint32_t thunkMax = 0;     // stack_thunk_get_max_usage() high-water since boot
  uint32_t thunkSize = 0;    // the thunk's size, read while it was allocated
};

void tlsCostBegin(uint8_t kind, uint16_t rx, const void* session = nullptr);   // session: a BearSSL::Session
void tlsCostCode(int code);
void tlsCostEnd();
void tlsCostTick();          // Platform.cpp, from the 100 ms sampler
// probeMaxFragmentLength() inside a window of its own (TC_MFLN).
bool tlsCostProbe(const char* host, uint16_t len);
const TlsCostStats& tlsCostStats();
const char* tlsCostKindName(uint8_t kind);   // PSTR
const char* tlsCostKx(uint16_t suite);       // PSTR: "ecdhe-ecdsa", "ecdhe-rsa", "rsa", "other"
uint32_t tlsCostMaxAlloc();  // 0 without UMM_STATS_FULL

#define TLS_PROBE_MFLN(host, len) tlsCostProbe((host), (len))
#else
#define TLS_COST_ON 0
inline void tlsCostBegin(uint8_t, uint16_t, const void* = nullptr) {}
inline void tlsCostCode(int) {}
inline void tlsCostEnd() {}
#define TLS_PROBE_MFLN(host, len) BearSSL::WiFiClientSecure::probeMaxFragmentLength((host), 443, (len))
#endif

// A window that ends when it goes out of scope. Declare it before the client,
// so the client is destroyed first and `after` sees the heap without it.
struct TlsCostScope {
  bool open = false;
  void begin(uint8_t kind, uint16_t rx, const void* session = nullptr) {
    tlsCostBegin(kind, rx, session);
    open = true;
  }
  ~TlsCostScope() { if (open) tlsCostEnd(); }
};
