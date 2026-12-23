// CalClient.cpp — see CalClient.h.
#include "config.h"
#if WITH_CALENDAR
#include "CalClient.h"
#include "Utf8Font.h"
#include <pgmspace.h>
#include <ArduinoJson.h>
#include <memory>
#include <time.h>
#include <stdio.h>
#include <string.h>
#ifdef ARDUINO
#include "Platform.h"
#include "TlsGate.h"
#include "TlsCost.h"
#include "Clock.h"
#endif

// ---- webhook (host-testable) ----------------------------------------------
// "2026-12-09T10:00:00Z", "...+01:00", "...T10:00:00" (device time),
// "2026-12-09" (all day). False when malformed.
// The value of `n` decimal digits at p, else -1 (stops at the first
// non-digit, so never reads past a string's end).
static int num(const char* p, int n) {
  int v = 0;
  for (int i = 0; i < n; i++) {
    if (p[i] < '0' || p[i] > '9') return -1;
    v = v * 10 + (p[i] - '0');
  }
  return v;
}

static bool parseIso(const char* s, IcsLocalToEpoch toLocal, int64_t& out, bool& allDay) {
  int y, mo, d, h, mi, sec = 0;
  if ((y = num(s, 4)) < 0 || s[4] != '-' || (mo = num(s + 5, 2)) < 1 || mo > 12 ||
      s[7] != '-' || (d = num(s + 8, 2)) < 1 || d > 31) return false;
  const char* p = s + 10;
  allDay = (*p == 0);
  if (allDay) return toLocal(y, mo, d, 0, 0, 0, out);
  if (*p != 'T' && *p != ' ') return false;
  p++;
  if ((h = num(p, 2)) < 0 || p[2] != ':' || (mi = num(p + 3, 2)) < 0) return false;
  p += 5;
  if (*p == ':') {
    if ((sec = num(p + 1, 2)) < 0) return false;
    p += 3;
    if (*p == '.') { p++; while (*p >= '0' && *p <= '9') p++; }   // fractions
  }
  if (h > 23 || mi > 59 || sec > 59) return false;
  if (*p == 0) return toLocal(y, mo, d, h, mi, sec, out);
  int64_t base = (int64_t)icsDaysFromCivil(y, mo, d) * 86400 + h * 3600 + mi * 60 + sec;
  if (*p == 'Z' || *p == 'z') { out = base; return p[1] == 0; }
  if (*p != '+' && *p != '-') return false;
  // +01:00 or +0100
  const char* q = p + 1;
  int oh = num(q, 2);
  if (oh < 0) return false;
  q += 2;
  if (*q == ':') q++;
  int om = num(q, 2);
  if (om < 0 || q[2]) return false;
  int32_t off = oh * 3600 + om * 60;
  out = (*p == '+') ? base - off : base + off;
  return true;
}

static bool jsonTime(JsonVariantConst v, IcsLocalToEpoch toLocal, int64_t& out, bool& allDay) {
  allDay = false;
  if (v.is<uint32_t>()) {                     // whole Unix seconds, to 2096
    out = (int64_t)v.as<uint32_t>();
    return true;
  }
  const char* s = v.as<const char*>();
  return s && parseIso(s, toLocal, out, allDay);
}

__attribute__((noinline)) int calParseWebhook(const char* json, size_t len, int64_t now, int64_t horizon, bool keepAllDay,
                        IcsLocalToEpoch toLocal, IcsEvent* out, uint8_t max) {
  // Read as bytes: the parser the firmware already has for byte buffers (the
  // Home Assistant screens), rather than a second copy for char.
  const uint8_t* bytes = reinterpret_cast<const uint8_t*>(json);
  JsonDocument doc;
#if CAL_WEBHOOK_FILTER
  // The ESP8266 is short of heap: keep only the fields read below.
  JsonDocument filter;
  JsonObject fe = filter[F("events")].add<JsonObject>();
  fe[F("start")] = true; fe[F("end")] = true; fe[F("title")] = true;
  fe[F("location")] = true; fe[F("allDay")] = true;
  if (deserializeJson(doc, bytes, len, DeserializationOption::Filter(filter))) return -1;
#else
  // The ESP32 has the heap for the whole (at most 4 KB) answer, and is short
  // of flash: no filtered parser just for this.
  if (deserializeJson(doc, bytes, len)) return -1;
#endif
  JsonArrayConst arr = doc[F("events")].as<JsonArrayConst>();
  if (arr.isNull()) return -1;
  uint8_t n = 0;
  for (JsonObjectConst e : arr) {
    IcsEvent ev;
    bool dateOnly = false, endDateOnly = false;
    if (!jsonTime(e[F("start")], toLocal, ev.start, dateOnly)) continue;
    ev.allDay = (e[F("allDay")] | false) || dateOnly;
    // A missing or unreadable end (jsonTime is false for null) or one not after
    // the start: an all-day event lasts the day, a timed one is a moment.
    if (!jsonTime(e[F("end")], toLocal, ev.end, endDateOnly) || ev.end <= ev.start)
      ev.end = ev.allDay ? ev.start + 86400 : ev.start + 1;
    if (ev.allDay && !keepAllDay) continue;
    if (ev.end <= now || ev.start >= horizon) continue;
    // UTF-8 to font bytes, as the feed's text
    utf8ToFont(e[F("title")] | "", ev.title, sizeof ev.title, (size_t)-1, true);
    utf8ToFont(e[F("location")] | "", ev.where, sizeof ev.where, (size_t)-1, true);
    // insert by start, keep the soonest `max`
    uint8_t pos = n;
    while (pos > 0 && out[pos - 1].start > ev.start) pos--;
    if (pos >= max) continue;
    uint8_t last = n < max ? n : max - 1;
    for (uint8_t k = last; k > pos; k--) out[k] = out[k - 1];
    out[pos] = ev;
    if (n < max) n++;
  }
  return n;
}

// ===========================================================================
// Device side
// ===========================================================================
#ifdef ARDUINO

static CalState   g_state;
static IcsEvent*  g_events = nullptr;    // CAL_KEEP, allocated on the first good fetch
static uint8_t    g_count = 0;
static uint32_t   g_nextPollMs = 0;
static bool       g_inited = false;

// The download in progress (heap, from connect to the end of the read).
struct Fetch {
  std::unique_ptr<NetClient> client;
  HTTPClient http;
  IcsParser  parser;
  uint32_t   startMs = 0, lastByteMs = 0;
  int32_t    length = -1;               // Content-Length, -1 when not sent
  uint32_t   closedMs = 0;              // when the connection first looked closed, 0 = open
  bool       tls = false;
};
static Fetch* g_fetch = nullptr;

// The connection is closed and nothing is left to read. Believed only once it
// has looked so for CAL_CLOSE_GRACE_MS: on a SmallTV Ultra a 322-byte webhook
// answer that the server sent whole was read as 0 bytes, the read having
// stopped at once on a closed-looking connection. connected() is false on the
// ESP8266 once the server has closed, even with bytes still to read, so
// available() is asked first.
static bool closedFor(Fetch& f, NetClient& st) {
  if (st.available() > 0 || st.connected()) { f.closedMs = 0; return false; }
  if (!f.closedMs) { f.closedMs = millis() | 1; return false; }
  return millis() - f.closedMs >= CAL_CLOSE_GRACE_MS;
}

static bool deviceLocal(int y, int mo, int d, int h, int mi, int s, int64_t& out) {
  struct tm t = {};
  t.tm_year = y - 1900; t.tm_mon = mo - 1; t.tm_mday = d;
  t.tm_hour = h; t.tm_min = mi; t.tm_sec = s; t.tm_isdst = -1;
  time_t r = mktime(&t);
  if (r == (time_t)-1) return false;
  out = (int64_t)r;
  return true;
}

static void fetchEnd() {
  if (!g_fetch) return;
  const bool tls = g_fetch->tls;
  g_fetch->http.end();
  g_fetch->parser.end();
  delete g_fetch;
  g_fetch = nullptr;
  if (tls) tlsCostEnd();   // diagnostic build: the client is gone (TlsCost.h)
}

static void storeEvents(const IcsEvent* ev, uint8_t n) {
  if (!g_events) {
    g_events = new (std::nothrow) IcsEvent[CAL_KEEP];
    if (!g_events) { g_count = 0; return; }
  }
  if (n > CAL_KEEP) n = CAL_KEEP;
  for (uint8_t i = 0; i < n; i++) g_events[i] = ev[i];
  g_count = n;
}

static void finishFetch(CalStage st, bool ok) {
  g_state.stage = st;
  g_state.fetchMs = g_fetch ? millis() - g_fetch->startMs : 0;
  g_state.error = !ok;
  if (ok) g_state.lastOkMs = millis();
  fetchEnd();
}

void calInit(const Settings& s) {
  (void)s;
  fetchEnd();
  delete[] g_events;      // a new address or source: the old events are not its
  g_events = nullptr;
  g_count = 0;
  g_state = CalState();
  g_nextPollMs = millis();
  g_inited = true;
}

void calForceRefresh() { if (!g_fetch) g_nextPollMs = millis(); }
bool calFetching() { return g_fetch != nullptr; }
const CalState& calState() { return g_state; }

// Leaving the screen, or a request that needs the heap. A download left
// waiting would hold the socket (its receive window full) and the reader,
// run into its deadline, or be closed by the server; it starts again from
// the beginning the next time the calendar is serviced, the outcome and the
// events of the last one unchanged.
void calAbort() {
  if (!g_fetch) return;
  fetchEnd();
  g_state.stage = CAL_LEFT;
  g_nextPollMs = millis();
}

const IcsEvent* calEvents(uint8_t& count) {
  count = g_events ? g_count : 0;
  return g_events;
}

bool calDropEnded(int64_t now) {
  if (!g_events) return false;
  uint8_t k = 0;
  for (uint8_t i = 0; i < g_count; i++) if (g_events[i].end > now) g_events[k++] = g_events[i];
  bool dropped = k != g_count;
  g_count = k;
  return dropped;
}

// One flash string, the names in CalStage order with a NUL after each (a
// switch of PSTRs would keep a table of pointers in RAM on the ESP8266).
static const char kStageNames[] PROGMEM =
  "idle\0no address set\0waiting for the clock\0HTTPS feed needs a relay on this board\0"
  "not enough memory\0can't connect\0HTTP error\0not a calendar\0server too slow\0download cut short\0"
  "left the screen\0"
  "downloading\0feed too large, read in part\0ok\0?";

const char* calStageName(CalStage st) {
  uint8_t i = (uint8_t)st <= (uint8_t)CAL_OK ? (uint8_t)st : (uint8_t)CAL_OK + 1;
  const char* p = kStageNames;
  while (i--) { while (pgm_read_byte(p)) p++; p++; }
  return p;
}

// "webcal://" is the iCalendar subscription scheme: HTTPS underneath.
static String feedUrl(const Settings& s) {
  String u = s.calendar.url;
  if (u.startsWith("webcal://") || u.startsWith("WEBCAL://")) u = "https://" + u.substring(9);
  return u;
}

// Connects and sends the GET. False (with the stage set) when it cannot.
__attribute__((noinline)) static bool startFetch(const Settings& s) {
  String url = feedUrl(s);
  const bool https = url.startsWith("https://");
  const bool webhook = s.calendar.source == CAL_SOURCE_WEBHOOK;
  if (!https && !url.startsWith("http://")) { g_state.stage = CAL_NO_URL; return false; }
#if defined(SMALLTV_FAMILY_ESP8266)
  // A feed is read record by record: BearSSL then needs a full 16 KB record
  // buffer (Google and iCloud do not negotiate a smaller one), plus the
  // handshake. A webhook answer is small: 2 KB records, as for the usage meter.
  if (https && !webhook) { g_state.stage = CAL_NEEDS_RELAY; return false; }
#endif
  if (https && !tlsHeapReady(2048)) { g_state.stage = CAL_LOW_HEAP; return false; }

  // Diagnostic build (TlsCost.h): the window holds the fetch's own objects
  // too, as in the other clients; it ends in fetchEnd().
  if (https) tlsCostBegin(TC_CALENDAR, 2048);
  g_fetch = new (std::nothrow) Fetch();
  if (!g_fetch) { if (https) tlsCostEnd(); g_state.stage = CAL_LOW_HEAP; return false; }
  g_fetch->startMs = millis();
  g_fetch->tls = https;
  if (https) g_fetch->client.reset(platformMakeSecureClient(2048));
  else g_fetch->client.reset(new (std::nothrow) WiFiClient());
  if (!g_fetch->client) { finishFetch(CAL_LOW_HEAP, false); return false; }

  HTTPClient& http = g_fetch->http;
  http.setTimeout(s.httpTimeout);
  http.setReuse(false);
  http.useHTTP10(true);   // never chunked: the body as it is, up to the close
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);   // Google, iCloud and relays redirect
  http.setRedirectLimit(3);
  http.setUserAgent(F(CAL_USER_AGENT));
  if (!http.begin(*g_fetch->client, url)) { finishFetch(CAL_CONNECT_FAIL, false); return false; }
  http.addHeader(F("Accept"), webhook ? F("application/json") : F("text/calendar"));

  int code = http.GET();
  if (https) tlsCostCode(code);
  g_state.http = (int16_t)code;
  if (code != HTTP_CODE_OK) { finishFetch(code < 0 ? CAL_CONNECT_FAIL : CAL_HTTP_ERROR, false); return false; }
  g_fetch->length = http.getSize();
  g_fetch->lastByteMs = millis();
  return true;
}

__attribute__((noinline)) static void fetchWebhook(const Settings& s, int64_t now) {
  int32_t len = g_fetch->length;
  if (len > (int32_t)CAL_WEBHOOK_MAX_BYTES) { finishFetch(CAL_NOT_CALENDAR, false); return; }
  size_t cap = len > 0 ? (size_t)len : CAL_WEBHOOK_MAX_BYTES;
  std::unique_ptr<char[]> body(new (std::nothrow) char[cap + 1]);
  if (!body) { finishFetch(CAL_LOW_HEAP, false); return; }
  NetClient& st = g_fetch->http.getStream();
  size_t n = 0;
  const uint32_t t0 = millis();   // the headers are in: a 4 KB answer takes well under a second
  uint32_t last = t0;
  bool slow = false;
  while (n < cap) {
    int av = st.available();
    if (av > 0) {
      size_t want = (size_t)av < cap - n ? (size_t)av : cap - n;
      n += st.readBytes(body.get() + n, want);
      last = millis();
      continue;
    }
    if (len > 0 && (int32_t)n >= len) break;
    if (closedFor(*g_fetch, st)) break;
    if (millis() - last > s.httpTimeout || millis() - t0 > CAL_WEBHOOK_DEADLINE_MS) { slow = true; break; }
    delay(5);
  }
  body[n] = 0;
  g_state.bytes = n;
  IcsEvent ev[CAL_KEEP];
  const int64_t horizon = now + (int64_t)s.calendar.days * 86400;
  // An answer that is not the contract writes nothing (an empty list is
  // fine): cut short, too slow, or not the contract.
  int k = calParseWebhook(body.get(), n, now, horizon, s.calendar.showAllDay, deviceLocal, ev, CAL_KEEP);
  if (k < 0) {
    finishFetch(len > 0 && (int32_t)n < len ? CAL_CUT : slow ? CAL_SLOW_SERVER : CAL_NOT_CALENDAR, false);
    return;
  }
  g_state.events = k;
  g_state.unsupported = 0;
  storeEvents(ev, (uint8_t)k);
  finishFetch(CAL_OK, true);
}

// One step of a feed download: at most CAL_READ_PER_STEP bytes.
__attribute__((noinline)) static void readFeed(const Settings& s) {
  Fetch& f = *g_fetch;
  NetClient& st = f.http.getStream();
  char buf[256];
  size_t budget = CAL_READ_PER_STEP;
  bool done = false, cut = false;
  while (budget) {
    int av = st.available();
    if (av <= 0) break;
    size_t want = (size_t)av;
    if (want > sizeof buf) want = sizeof buf;
    if (want > budget) want = budget;
    size_t got = st.readBytes(buf, want);
    if (!got) break;
    f.parser.feed(buf, got);
    budget -= got;
    f.lastByteMs = millis();
  }
  const IcsStats& ps = f.parser.stats();
  g_state.bytes = ps.bytes;
  if (ps.sawEnd) done = true;                                    // END:VCALENDAR
  if (f.length >= 0 && (int32_t)ps.bytes >= f.length) done = true;
  if (closedFor(f, st)) done = true;
  if (ps.bytes >= CAL_MAX_BYTES) { done = true; cut = true; }
  // Some servers keep the socket after the last byte (and the ESP32's
  // connected() stays true): quiet for the HTTP timeout after data = the end.
  if (!done && ps.bytes > 0 && millis() - f.lastByteMs > s.httpTimeout) done = true;
  if (!done) {
    if (millis() - f.startMs > CAL_BODY_DEADLINE_MS || (ps.bytes == 0 && millis() - f.lastByteMs > s.httpTimeout)) {
      finishFetch(CAL_SLOW_SERVER, false);
    }
    return;
  }
  if (!ps.sawCalendar) { g_state.events = ps.events; finishFetch(CAL_NOT_CALENDAR, false); return; }
  IcsEvent ev[CAL_KEEP];
  uint8_t k = f.parser.finish(ev, CAL_KEEP);   // reads the last line too (END:VCALENDAR)
  // Closed, or quiet, before END:VCALENDAR and short of the announced length:
  // the events read are not all the feed's, so the last good ones stay.
  if (!cut && !ps.sawEnd && (f.length < 0 || (int32_t)ps.bytes < f.length)) {
    g_state.events = ps.events;
    finishFetch(CAL_CUT, false);
    return;
  }
  g_state.events = ps.events;
  g_state.unsupported = ps.unsupported;
  storeEvents(ev, k);
  finishFetch(cut ? CAL_TRUNCATED : CAL_OK, true);
}

void calService(const Settings& s) {
  if (!g_inited) calInit(s);
  if (g_fetch) {
    readFeed(s);
    if (!g_fetch) g_nextPollMs = millis() + (uint32_t)(g_state.error ? CAL_RETRY_SEC : s.calendar.pollSec) * 1000UL;
    return;
  }
  if ((int32_t)(millis() - g_nextPollMs) < 0) return;
  g_state.lastTryMs = millis();
  g_nextPollMs = millis() + CAL_RETRY_SEC * 1000UL;   // whatever happens below
  if (!s.calendar.url.length()) { g_state.stage = CAL_NO_URL; g_state.error = false; return; }
  if (!clockSynced()) { g_state.stage = CAL_NO_CLOCK; g_nextPollMs = millis() + 5000UL; return; }
  const int64_t now = (int64_t)time(nullptr);
  if (!startFetch(s)) { g_state.error = true; return; }
  if (s.calendar.source == CAL_SOURCE_WEBHOOK) {
    fetchWebhook(s, now);
  } else {
    const int64_t horizon = now + (int64_t)s.calendar.days * 86400;
    if (!g_fetch->parser.begin(now, horizon, deviceLocal, s.calendar.showAllDay)) {
      finishFetch(CAL_LOW_HEAP, false);
    } else {
      g_state.stage = CAL_FETCHING;
      return;   // read from the next step on
    }
  }
  g_nextPollMs = millis() + (uint32_t)(g_state.error ? CAL_RETRY_SEC : s.calendar.pollSec) * 1000UL;
}

#endif  // ARDUINO
#endif  // WITH_CALENDAR
