// TlsGate.h — one heap check for every TLS handshake the ticker, the usage
// client and the update check start (#132, #134).
//
// The closed Wi-Fi SDK allocates while it handles beacons and does not check
// the result: once a handshake leaves it about 1 KB free (200 B largest block)
// it writes through NULL (exc 29, memcpy at 0x4000df64). The old gates looked
// at the total free heap only and left no room for the SDK. A handshake now
// starts only when the total covers its cost plus WifiReserveFreeHeap and the
// largest block can hold its biggest single allocation; otherwise the fetch
// is skipped and retried on its normal backoff.
#pragma once
#include <Arduino.h>
#include "Target.h"
#include "WifiReserve.h"

// Heap one HTTPS fetch takes beyond its receive buffer: the handshake, the
// request, the reply and its parse, with the SDK's own buffers meanwhile.
// Measured on a SmallTV-ultra as free heap before the fetch minus the lowest
// point during it, Yahoo at a 512 B receive buffer (standard image +
// UMM_STATS_FULL): on 3.10.0 with the theme released, largest 15,504 B over
// 39 fetches (resumption saves almost nothing); on 3.12.0 + #141 with a theme
// in the carousel, largest 16,208 B over 31 fetches of a 1d chart at 15m
// candles. 16,208 B less the buffer, rounded up. #135 has the tables.
#define TLS_HANDSHAKE_COST 15700u
// The largest single allocation of that fetch, measured on the same run: the
// 6,200 B BearSSL stack thunk, in every fetch. Plus the allocator's header,
// rounded up.
#define TLS_LARGEST_BLOCK   6400u

// The blocks the ESP8266 core takes between the gate and the first handshake
// byte (core 3.1.2, WiFiClientSecureBearSSL.cpp, StackThunk.cpp; sizes from
// sizeof with the xtensa compiler, shared_ptr control blocks included). Most
// are a plain `new` or an abort() on failure, so one that finds no block
// panics: passing the gate on the thunk's block alone does not keep a
// fragmented heap from crashing. The gate asks for one block that holds them
// all, which is enough in any allocation order. ESP8266 only; 0 elsewhere.
#define TLS_THUNK_STACK     6200u   // stack_thunk_add_ref(), malloc or abort()
#define TLS_CLIENT_OBJ        40u   // the WiFiClientSecure platformMakeSecureClient() makes
#define TLS_CLIENT_CTX       208u   // its WiFiClientSecureCtx
#define TLS_SP_CTRL           16u   // a shared_ptr control block (the context's, each iobuf's)
#define TLS_SSL_CTX         3424u   // make_shared<br_ssl_client_context> (3,408 + 16)
#define TLS_X509_CTX        1496u   // make_shared<br_x509_insecure_context> (1,480 + 16), setInsecure()
#define TLS_IOBUF_IN_OVER    325u   // setBufferSizes(): rx + 325, tx + 85
#define TLS_IOBUF_OUT_OVER    85u
// One umm_malloc allocation of `n` bytes spans n + 4 header bytes in 8-byte
// blocks; ESP.getMaxFreeBlockSize() reports a block's span less 4.
constexpr uint32_t tlsUmmSpan(uint32_t n) { return (n + 4u + 7u) & ~7u; }
constexpr uint32_t tlsHandshakeBlock(uint32_t rx, uint32_t tx = 512) {
#if defined(SMALLTV_FAMILY_ESP8266)
  return tlsUmmSpan(TLS_CLIENT_OBJ) + tlsUmmSpan(TLS_CLIENT_CTX) + tlsUmmSpan(TLS_SP_CTRL) +
         tlsUmmSpan(TLS_THUNK_STACK) + tlsUmmSpan(TLS_SSL_CTX) +
         tlsUmmSpan(rx + TLS_IOBUF_IN_OVER) + tlsUmmSpan(TLS_SP_CTRL) +
         tlsUmmSpan(tx + TLS_IOBUF_OUT_OVER) + tlsUmmSpan(TLS_SP_CTRL) +
         tlsUmmSpan(TLS_X509_CTX) - 4u;
#else
  return (void)rx, (void)tx, 0u;
#endif
}
#if defined(SMALLTV_FAMILY_ESP8266)
static_assert(tlsHandshakeBlock(512) == 12932u, "Yahoo / cash.ch at 512 B");
static_assert(tlsHandshakeBlock(2048) == 14468u, "Yahoo without MFLN, calendar, usage");
static_assert(tlsHandshakeBlock(4096) == 16516u, "the update check's largest probe");
#endif

// True when a handshake with an `rxBuf`-byte receive buffer fits and still
// leaves WifiReserveFreeHeap (WifiReserve.h), and the largest block holds
// `needBlock` (a host with a heavier handshake asks for more), and at least
// tlsHandshakeBlock(rxBuf), the blocks the connect takes up front. A theme kept
// loaded beside the caller (the carousel keeps it across pages) is released
// first when the heap is short; it reloads when its page is shown again.
// Records what it saw for /api/status.
bool tlsHeapReady(uint32_t rxBuf, uint32_t needBlock = TLS_LARGEST_BLOCK);

// What the last check saw, and how many handshakes it skipped since boot.
// `free` is 0 until the first check.
struct TlsGateStats {
  uint32_t free = 0, block = 0;
  uint16_t skipped = 0;
};
const TlsGateStats& tlsGateStats();
