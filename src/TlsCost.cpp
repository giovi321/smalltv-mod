// TlsCost.cpp - the diagnostic HTTPS cost windows (TlsCost.h). Built only
// with -D TLS_COST_DIAG on the ESP8266.
#include "TlsCost.h"
#if TLS_COST_ON
#include "Platform.h"
#include <StackThunk.h>
#include <umm_malloc/umm_malloc.h>
#include <string.h>

namespace {

TlsCostStats g_stats;

// The fetch under way.
struct Window {
  bool on = false;
  uint8_t kind = 0, ticks = 0;
  uint16_t rx = 0;
  int16_t code = 0;
  uint32_t startMs = 0, before = 0, beforeBlk = 0, lowTick = 0, lowBlk = 0, thunk = 0, maxAlloc = 0;
  const br_ssl_session_parameters* session = nullptr;
  uint8_t idLen = 0;
  uint8_t id[32];
};
Window g_win;

uint16_t clamp16(uint32_t v) { return v > 0xFFFF ? 0xFFFF : uint16_t(v); }

// Only while the thunk is allocated: it is freed with the last TLS client,
// and the next allocation paints it again, so its mark is per fetch.
void readThunk() {
  if (!stack_thunk_get_refcnt()) return;
  const uint32_t used = stack_thunk_get_max_usage();
  if (used > g_win.thunk) g_win.thunk = used;
  if (used > g_stats.thunkMax) g_stats.thunkMax = used;
  g_stats.thunkSize = stack_thunk_get_stack_top() - stack_thunk_get_stack_bot() + 4;
}

// The largest block needs a heap walk with interrupts off: a few hundred
// blocks, on every tick of an open window only.
void sample() {
  const uint32_t blk = ESP.getMaxFreeBlockSize();
  const uint32_t heap = ESP.getFreeHeap();
  if (heap < g_win.lowTick) g_win.lowTick = heap;
  if (blk < g_win.lowBlk) g_win.lowBlk = blk;
  readThunk();
}

}  // namespace

uint32_t tlsCostMaxAlloc() {
#if defined(UMM_STATS_FULL)
  return umm_get_max_alloc_size();
#else
  return 0;
#endif
}

void tlsCostBegin(uint8_t kind, uint16_t rx, const void* session) {
  if (g_win.on && g_stats.overlaps < 0xFFFF) g_stats.overlaps++;
  g_win = Window();
  g_win.kind = kind < TC_KINDS ? kind : TC_KINDS - 1;
  g_win.rx = rx;
  // BearSSL::Session holds one br_ssl_session_parameters and nothing else.
  g_win.session = static_cast<const br_ssl_session_parameters*>(session);
  if (g_win.session) {
    g_win.idLen = g_win.session->session_id_len <= sizeof g_win.id ? g_win.session->session_id_len : 0;
    memcpy(g_win.id, g_win.session->session_id, g_win.idLen);
  }
  g_win.beforeBlk = ESP.getMaxFreeBlockSize();
  g_win.before = ESP.getFreeHeap();
  g_win.lowTick = g_win.before;
  g_win.lowBlk = g_win.beforeBlk;
  g_win.maxAlloc = tlsCostMaxAlloc();
#if defined(UMM_STATS_FULL)
  umm_free_heap_size_min_reset();
#endif
  g_win.startMs = millis();
  g_win.on = true;
}

void tlsCostTick() {
  if (!g_win.on) return;
  if (g_win.ticks < 0xFF) g_win.ticks++;
  sample();
}

void tlsCostCode(int code) {
  if (!g_win.on) return;
  g_win.code = int16_t(code < -32768 ? -32768 : code > 32767 ? 32767 : code);
  sample();
}

void tlsCostEnd() {
  if (!g_win.on) return;
  g_win.on = false;
  readThunk();   // a client still holding it (none in this firmware)
  TlsCostRec r;
  r.kind = g_win.kind;
  r.ticks = g_win.ticks;
  r.code = g_win.code;
  r.rx = g_win.rx;
  r.before = clamp16(g_win.before);
  r.beforeBlk = clamp16(g_win.beforeBlk);
  r.lowTick = clamp16(g_win.lowTick);
  r.lowBlk = clamp16(g_win.lowBlk);
#if defined(UMM_STATS_FULL)
  const uint32_t mark = umm_free_heap_size_min();
  r.low = clamp16(mark < g_win.lowTick ? mark : g_win.lowTick);
#else
  r.low = r.lowTick;
#endif
  r.after = clamp16(ESP.getFreeHeap());
  r.thunk = clamp16(g_win.thunk);
  const uint32_t maxAlloc = tlsCostMaxAlloc();
  if (maxAlloc > g_win.maxAlloc) r.maxAlloc = clamp16(maxAlloc);
  r.ms = millis() - g_win.startMs;
  // The core stores the session at stop(), after a finished handshake. The
  // same id back means the server resumed; a failed connect leaves it as it
  // was, so it counts only with an answer.
  if (g_win.session) {
    r.flags |= TC_SESSION;
    r.cipher = g_win.session->cipher_suite;
    if (r.code > 0 && g_win.idLen && g_win.session->session_id_len == g_win.idLen &&
        memcmp(g_win.session->session_id, g_win.id, g_win.idLen) == 0)
      r.flags |= TC_RESUMED;
  }
  g_stats.ring[g_stats.head] = r;
  g_stats.head = uint8_t((g_stats.head + 1) % TLS_COST_RING);
  if (g_stats.used < TLS_COST_RING) g_stats.used++;

  TlsCostKindStats& k = g_stats.kinds[r.kind];
  if (k.n < 0xFFFF) k.n++;
  const uint16_t cost = r.before > r.low ? uint16_t(r.before - r.low) : 0;
  uint16_t& max = (r.flags & TC_RESUMED) ? k.maxResumed : k.maxFull;
  if (cost > max) max = cost;
  if (r.lowBlk < k.minLowBlk) k.minLowBlk = r.lowBlk;
}

bool tlsCostProbe(const char* host, uint16_t len) {
  tlsCostBegin(TC_MFLN, len);
  const bool ok = BearSSL::WiFiClientSecure::probeMaxFragmentLength(host, 443, len);
  tlsCostCode(ok ? 1 : 0);
  tlsCostEnd();
  return ok;
}

const TlsCostStats& tlsCostStats() { return g_stats; }

const char* tlsCostKindName(uint8_t kind) {
  switch (kind) {
    case TC_YAHOO:       return PSTR("yahoo");
    case TC_CASH_QUOTE:  return PSTR("cashQuote");
    case TC_CASH_CHART:  return PSTR("cashChart");
    case TC_GH_QUOTE:    return PSTR("githubQuote");
    case TC_TICKER_HOOK: return PSTR("tickerWebhook");
    case TC_THEME:       return PSTR("themeData");
    case TC_CALENDAR:    return PSTR("calendar");
    case TC_USAGE:       return PSTR("usage");
    case TC_UPDATE:      return PSTR("updateCheck");
    case TC_RADAR:       return PSTR("radar");
    default:             return PSTR("mfln");
  }
}

// The key exchange of a suite BearSSL's client offers (ssl_client_full.c).
const char* tlsCostKx(uint16_t s) {
  if (!s) return PSTR("");
  if ((s >= 0xC006 && s <= 0xC00A) || s == 0xC023 || s == 0xC024 || s == 0xC02B || s == 0xC02C ||
      s == 0xCCA9 || (s >= 0xC0AC && s <= 0xC0AF))
    return PSTR("ecdhe-ecdsa");
  if ((s >= 0xC010 && s <= 0xC014) || s == 0xC027 || s == 0xC028 || s == 0xC02F || s == 0xC030 || s == 0xCCA8)
    return PSTR("ecdhe-rsa");
  if (s <= 0x00FF || (s >= 0xC09C && s <= 0xC0A3)) return PSTR("rsa");
  return PSTR("other");
}

#endif
