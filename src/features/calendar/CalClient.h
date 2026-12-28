// CalClient.h — fetches the calendar: an iCalendar feed read as it streams
// (IcsParser), or a JSON webhook.
//
// The fetch is a small state machine stepped from calService(): one step
// connects (and, for a webhook, reads the whole short answer), then each step
// reads at most CAL_READ_PER_STEP bytes of a feed, so the screen and the web
// server stay live while a large feed downloads. Nothing is held between
// fetches but the few events kept (allocated on the first good fetch).
//
// Webhook contract (GET, JSON, at most CAL_WEBHOOK_MAX_BYTES):
//   {"events":[{"start":1765270800,"end":1765274400,"title":"Standup",
//               "location":"Room 2","allDay":false}, ...]}
// start/end: Unix seconds, or ISO 8601 text: "2026-12-09T10:00:00Z",
// "2026-12-09T10:00:00+01:00", "2026-12-09T10:00:00" (device time) or
// "2026-12-09" (all day, device time). end is optional. Any order; past
// events are dropped.
#pragma once
#include <stdint.h>
#include "Settings.h"
#include "IcsParser.h"

#define CAL_KEEP 4            // events kept: the three shown + one to move up

// Why the last fetch produced what it did (/api/status calendar.stage).
enum CalStage : uint8_t {
  CAL_IDLE = 0,       // nothing tried yet
  CAL_NO_URL,         // no address set
  CAL_NO_CLOCK,       // the clock is not set yet: "next" means nothing
  CAL_NEEDS_RELAY,    // an HTTPS feed on a board that cannot hold its TLS buffers
  CAL_LOW_HEAP,       // not enough heap for the request
  CAL_CONNECT_FAIL,   // HTTPClient error (connect, TLS, timeout)
  CAL_HTTP_ERROR,     // a status other than 200
  CAL_NOT_CALENDAR,   // the body is not an iCalendar feed / not the JSON contract
  CAL_SLOW_SERVER,    // the download did not finish within CAL_BODY_DEADLINE_MS
  CAL_CUT,            // the connection ended before the end of the feed
  CAL_LEFT,           // the screen was left during the download (not an error)
  CAL_FETCHING,       // a download is in progress
  CAL_TRUNCATED,      // a feed longer than CAL_MAX_BYTES: read up to there
  CAL_OK,
};

struct CalState {
  CalStage stage = CAL_IDLE;
  int16_t  http = 0;          // last HTTP code (<0: HTTPClient error)
  uint32_t bytes = 0;         // body bytes of the last fetch
  uint32_t fetchMs = 0;       // how long it took
  uint16_t events = 0;        // VEVENTs read
  uint16_t unsupported = 0;   // RRULEs outside the supported set
  uint32_t lastOkMs = 0;      // millis() of the last good fetch (0: never)
  uint32_t lastTryMs = 0;
  bool     error = false;     // the last fetch failed (the kept events stay)
};

void calInit(const Settings& s);            // settings changed: forget, refetch soon
void calService(const Settings& s);         // one step; call each loop while the screen is in use
void calForceRefresh();
void calAbort();                            // drop a download in progress (frees its heap); not an error, retried at the next service
bool calFetching();

const CalState& calState();
const char* calStageName(CalStage st);      // flash string on the ESP8266 (PGM_P)
// The kept events, soonest first (NULL / 0 before the first good fetch).
const IcsEvent* calEvents(uint8_t& count);
// Drops the kept events that have ended; true when one was dropped.
bool calDropEnded(int64_t now);

// Webhook parsing, exposed for the host tests: the JSON body to events.
// Returns how many were written to out (soonest first), or -1 when the body
// is not the contract (not JSON, cut short, no "events" list).
int calParseWebhook(const char* json, size_t len, int64_t now, int64_t horizon, bool allDay,
                    IcsLocalToEpoch toLocal, IcsEvent* out, uint8_t max);
