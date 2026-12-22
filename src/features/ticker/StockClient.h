// StockClient.h — fetches ticker data from the configured source
// (Yahoo Finance, cash.ch, or a custom webhook)
#pragma once
#include <Arduino.h>
#include "Settings.h"
#include "StockData.h"

void  stocksInit(const Settings& s);        // (re)build list from settings
void  stocksService(const Settings& s);     // call often; self-times the polling
void  stocksForceRefresh();                 // poll ASAP (e.g. after config save)

// Why the ticker is not as set, or nullptr: "ticker: no memory" when it is in
// use but its price block could not be taken (retried on the next service
// tick). Shown on the screen and in /api/status.
const char*      stocksProblem();

uint8_t          stocksCount();
const StockData& stockAt(uint8_t i);
bool             stocksAnyValid();

// Seconds until symbol i is fetched again (0 = due now). Each symbol keeps its
// own schedule, so a failed one retries on a short backoff while the rest stay
// on the poll interval; the web UI shows this next to a failing ticker.
uint32_t stockRetryInSec(uint8_t i);

// Effective change for display. With ticker.changeOnRange it is the move over
// the charted timeframe (live price vs the first spark point) so the sign
// agrees with the chart; otherwise (or without chart data) it is the
// provider's 1-day change. Returns false when neither is available.
// onRange (optional) reports which basis was actually used.
bool stockDisplayChange(const StockData& d, const TickerSettings& t,
                        float& chg, float& pct, bool* onRange = nullptr);

// #254 diagnostics (diag build): the last YAHOO_DIAG_N Yahoo fetches, and a
// heap sample every 10 s independent of the TLS gate. ESP8266 only.
struct YahooDiag {
  uint32_t up = 0;        // uptime (s) at the start of the fetch
  uint32_t ip = 0;        // address DNS gives for the host used, after the fetch
  int16_t  code = 0;      // HTTP code or HTTPClient error; 0 = no GET (gate skip)
  uint16_t rx = 0;        // receive buffer used
  uint16_t ms = 0, getMs = 0;
  uint16_t free0 = 0, blk0 = 0, freeProbe = 0, freeGet = 0, freeEnd = 0, blkEnd = 0;
  uint8_t  flags = 0;     // 1 MFLN on after, 2 probed, 4 gate skip, 8 MFLN reset, 16 mirror, 32 ok
  uint8_t  connFails = 0;
  uint8_t  aborted = 0;   // closing TLS connections aborted after a failed fetch
};
#define YAHOO_DIAG_N 12
#define HEAP_DIAG_N 30
struct HeapSample { uint32_t up; uint16_t free, blk; };
const YahooDiag*  yahooDiagEntries(uint8_t& next);
const HeapSample* heapDiagSamples(uint8_t& next);
void heapDiagTick();      // call from loop(); samples every 10 s
