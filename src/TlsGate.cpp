#include "TlsGate.h"
#include "Platform.h"
#include "TcpOrphans.h"

// main.cpp: frees a theme the carousel keeps loaded, when the heap is short.
extern void appReleaseForTls(uint32_t needFree, uint32_t needBlock);

static TlsGateStats g_stats;

bool tlsHeapReady(uint32_t rxBuf, uint32_t needBlock) {
  // Every fetch also needs the blocks its connect takes up front (TlsGate.h).
  if (needBlock < tlsHandshakeBlock(rxBuf)) needBlock = tlsHandshakeBlock(rxBuf);
  const uint32_t needFree = rxBuf + TLS_HANDSHAKE_COST + WifiReserveFreeHeap;
  // First what a connect that got no answer left in lwIP, about 1 KB each
  // (#254): cheaper to give back than the theme, and the retry on the mirror
  // host comes right after the failure.
  tcpAbortDeadOrphans();
  appReleaseForTls(needFree, needBlock);
  g_stats.free = ESP.getFreeHeap();
  g_stats.block = platformMaxFreeBlock();
  if (g_stats.free >= needFree && g_stats.block >= needBlock) return true;
  if (g_stats.skipped < 0xFFFF) g_stats.skipped++;
  return false;
}

const TlsGateStats& tlsGateStats() { return g_stats; }
