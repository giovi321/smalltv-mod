// The calendar download (CalClient.cpp's device side) against a scripted
// server on a fake clock (tests/calendar/device): a feed read whole, a feed
// cut short (closed, or quiet, before its end), and a download dropped when
// the screen is left. Built with ARDUINO defined for CalClient.cpp only (see
// run.sh).
#include <ESP8266WiFi.h>
#include <LittleFS.h>
#include "Settings.h"
#include "CalClient.h"
#include "device/FakeNet.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

FSClass LittleFS;
EspClass ESP;
uint32_t g_ms = 1000;
FakeServer g_srv;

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

static std::string utc(int64_t t) {
  time_t tt = (time_t)t;
  struct tm g;
  gmtime_r(&tt, &g);
  char b[24];
  strftime(b, sizeof b, "%Y%m%dT%H%M%SZ", &g);
  return b;
}

static std::string event(int64_t start, const char* title) {
  return "BEGIN:VEVENT\r\nUID:" + std::string(title) + "\r\nDTSTART:" + utc(start) +
         "\r\nDTEND:" + utc(start + 1800) + "\r\nSUMMARY:" + title + "\r\nEND:VEVENT\r\n";
}

// Three events in the next hours, and enough padding between them that the
// feed takes several loop steps (CAL_READ_PER_STEP bytes each).
static std::string feed(int64_t now, const char* a, const char* b, const char* c) {
  std::string pad;
  for (int i = 0; i < 40; i++) pad += "X-PAD:" + std::string(90, 'p') + "\r\n";
  return "BEGIN:VCALENDAR\r\nVERSION:2.0\r\n" + pad + event(now + 3600, a) + pad +
         event(now + 7200, b) + pad + event(now + 10800, c) + "END:VCALENDAR\r\n";
}

// A new answer for the next GET: `arrive` bytes of it there (all by default).
static void serve(const std::string& body, size_t arrive = std::string::npos, bool closed = true,
                  long length = -2) {
  g_srv.body = body;
  g_srv.arrived = arrive == std::string::npos ? body.size() : arrive;
  g_srv.closed = closed;
  g_srv.length = length;
  g_srv.code = 200;
  g_srv.restAtMs = 0;
}

// Loop ticks, 5 ms apart as in main.cpp, until the download ends (or `max`).
static void run(const Settings& s, int max = 400) {
  for (int i = 0; i < max; i++) {
    calService(s);
    g_ms += 5;
    if (!calFetching() && i > 0) return;
  }
}

static std::string titles() {
  uint8_t n = 0;
  const IcsEvent* ev = calEvents(n);
  std::string r;
  for (uint8_t i = 0; i < n; i++) { if (i) r += ","; r += ev[i].title; }
  return r;
}

static void refresh(const Settings& s) { calForceRefresh(); calService(s); }

int main() {
  setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
  tzset();
  Settings s;
  s.setDefaults();
  s.calendar.url = "http://relay.example.com/smalltv-calendar.ics";
  const int64_t now = (int64_t)time(nullptr);
  const std::string whole = feed(now, "A", "B", "C");
  CHECK(whole.size() > 3 * CAL_READ_PER_STEP, "the feed takes several steps (%zu B)", whole.size());
  calInit(s);

  // 1. Whole feed, the connection then closed: ok.
  serve(whole);
  run(s);
  CHECK(calState().stage == CAL_OK && !calState().error, "whole feed: ok (stage %d)", calState().stage);
  CHECK(titles() == "A,B,C", "whole feed: three events (%s)", titles().c_str());

  // 2. Closed before END:VCALENDAR, no Content-Length: cut, the events stay.
  serve(feed(now, "D", "E", "F"), whole.size() * 2 / 3, true, -1);
  refresh(s);
  run(s);
  CHECK(calState().stage == CAL_CUT && calState().error, "closed early: cut (stage %d)", calState().stage);
  CHECK(titles() == "A,B,C", "closed early: the last good events stay (%s)", titles().c_str());
  CHECK(!strcmp(calStageName(CAL_CUT), "download cut short"), "stage name: %s", calStageName(CAL_CUT));

  // 3. Closed short of the announced Content-Length, the end line missing too.
  const std::string next = feed(now, "D", "E", "F");
  serve(next, next.size() - 40, true, (long)next.size());
  refresh(s);
  run(s);
  CHECK(calState().stage == CAL_CUT, "short of Content-Length: cut (stage %d)", calState().stage);

  // 4. Quiet before the end for longer than the HTTP timeout: cut.
  serve(next, next.size() / 2, false, -1);
  refresh(s);
  for (int i = 0; i < 100 && calFetching(); i++) { calService(s); g_ms += 200; }
  CHECK(!calFetching() && calState().stage == CAL_CUT, "quiet before the end: cut (stage %d)", calState().stage);

  // 5. The whole feed, the socket then kept open and quiet (the ESP32 core):
  //    ok after the HTTP timeout, END:VCALENDAR being the last line.
  serve(next, std::string::npos, false, -1);
  refresh(s);
  for (int i = 0; i < 100 && calFetching(); i++) { calService(s); g_ms += 200; }
  CHECK(calState().stage == CAL_OK && !calState().error, "whole, socket kept: ok (stage %d)", calState().stage);
  CHECK(titles() == "D,E,F", "whole, socket kept: new events (%s)", titles().c_str());

  // 6. A Content-Length met without the end line is taken whole.
  std::string noEnd = feed(now, "G", "H", "I");
  noEnd.resize(noEnd.size() - strlen("END:VCALENDAR\r\n"));
  serve(noEnd, std::string::npos, false, (long)noEnd.size());
  refresh(s);
  run(s);
  CHECK(calState().stage == CAL_OK, "Content-Length met: ok (stage %d)", calState().stage);
  CHECK(titles() == "G,H,I", "Content-Length met: events (%s)", titles().c_str());

  // 7. Leaving the screen mid-download: dropped with its own stage, not an
  //    error, the events of the last download kept, started again at the
  //    next service.
  serve(whole, whole.size() / 3, false, -1);
  refresh(s);
  calService(s);
  CHECK(calFetching() && calState().stage == CAL_FETCHING, "downloading");
  const int gets = g_srv.gets;
  calAbort();
  CHECK(!calFetching(), "dropped");
  CHECK(calState().stage == CAL_LEFT && !calState().error, "dropped: not an error (stage %d)", calState().stage);
  CHECK(!strcmp(calStageName(CAL_LEFT), "left the screen"), "stage name: %s", calStageName(CAL_LEFT));
  CHECK(titles() == "G,H,I", "dropped: events kept (%s)", titles().c_str());
  g_ms += 60000;   // other pages of the carousel
  serve(whole);
  calService(s);
  CHECK(g_srv.gets == gets + 1, "back on screen: a new download at once (%d GETs)", g_srv.gets - gets);
  run(s);
  CHECK(calState().stage == CAL_OK && titles() == "A,B,C", "back on screen: ok (%s)", titles().c_str());

  // 8. Dropped after a failed download: still an error (the dot stays).
  serve(next, 100, true, -1);
  refresh(s);
  run(s);
  CHECK(calState().stage == CAL_CUT && calState().error, "failed first");
  serve(whole, 200, false, -1);
  refresh(s);
  calService(s);
  calAbort();
  CHECK(calState().stage == CAL_LEFT && calState().error, "dropped after a failure: still an error (stage %d)",
        calState().stage);
  calAbort();   // nothing in progress: no change
  CHECK(calState().stage == CAL_LEFT, "abort with nothing in progress");

  // 9. Webhook: read whole, the socket kept open after the answer; cut short
  //    of its Content-Length; a server that trickles: at most a few seconds.
  s.calendar.source = CAL_SOURCE_WEBHOOK;
  s.calendar.url = "http://relay.example.com/next-events";
  calInit(s);
  char json[160];
  snprintf(json, sizeof json, "{\"events\":[{\"start\":%lld,\"title\":\"Hook\"}]}", (long long)(now + 3600));
  serve(json, std::string::npos, false, -1);
  uint32_t t0 = g_ms;
  calService(s);
  CHECK(calState().stage == CAL_OK && titles() == "Hook", "webhook: ok (stage %d, %s)", calState().stage, titles().c_str());
  CHECK(g_ms - t0 <= CAL_WEBHOOK_DEADLINE_MS + 100, "webhook, socket kept: %u ms", (unsigned)(g_ms - t0));
  serve(json, strlen(json) - 5, true, (long)strlen(json));
  refresh(s);
  CHECK(calState().stage == CAL_CUT && calState().error && titles() == "Hook", "webhook cut: error, events kept (stage %d)",
        calState().stage);
  serve(json, strlen(json) - 5, false, (long)strlen(json));
  t0 = g_ms;
  refresh(s);
  CHECK(calState().stage == CAL_CUT, "webhook stalled short of its length: cut (stage %d)", calState().stage);
  CHECK(g_ms - t0 <= CAL_WEBHOOK_DEADLINE_MS + 100, "webhook stalled: %u ms", (unsigned)(g_ms - t0));
  serve(json, strlen(json) - 5, false, -1);
  refresh(s);
  CHECK(calState().stage == CAL_SLOW_SERVER, "webhook stalled, no length: too slow (stage %d)", calState().stage);
  serve("<html>login</html>");
  refresh(s);
  CHECK(calState().stage == CAL_NOT_CALENDAR && titles() == "Hook", "webhook not JSON: not a calendar (stage %d)",
        calState().stage);
  serve("{\"events\":[]}");
  refresh(s);
  CHECK(calState().stage == CAL_OK && titles() == "", "webhook empty list: ok, no events (%s)", titles().c_str());

  // 10. The close seen before the last bytes (a SmallTV Ultra, a 322-byte
  //     webhook answer read as 0 bytes): the bytes that come within the grace
  //     are read. A close with nothing after it is still cut, at once.
  serve(json, 0, true, (long)strlen(json));
  g_srv.restAtMs = g_ms + 40;
  refresh(s);
  CHECK(calState().stage == CAL_OK && titles() == "Hook", "webhook, close before the body: ok (stage %d, %s)",
        calState().stage, titles().c_str());
  serve(json, 0, true, (long)strlen(json));
  t0 = g_ms;
  refresh(s);
  CHECK(calState().stage == CAL_CUT && titles() == "Hook", "webhook closed, nothing more: cut (stage %d)", calState().stage);
  CHECK(g_ms - t0 <= CAL_CLOSE_GRACE_MS + 100, "webhook closed: given up in %u ms", (unsigned)(g_ms - t0));
  serve(json, 0, true, -1);
  g_srv.restAtMs = g_ms + 40;
  refresh(s);
  CHECK(calState().stage == CAL_OK && titles() == "Hook", "webhook, no length, close before the body: ok (stage %d)",
        calState().stage);
  s.calendar.source = CAL_SOURCE_ICS;
  s.calendar.url = "http://relay.example.com/smalltv-calendar.ics";
  calInit(s);
  const std::string small = "BEGIN:VCALENDAR\r\n" + event(now + 3600, "S") + "END:VCALENDAR\r\n";
  serve(small, 0, true, (long)small.size());
  g_srv.restAtMs = g_ms + 40;
  refresh(s);
  run(s);
  CHECK(calState().stage == CAL_OK && titles() == "S", "small feed, close before the body: ok (stage %d, %s)",
        calState().stage, titles().c_str());

  printf("calendar download: %d checks, %d failed\n", g_checks, g_failed);
  return g_failed ? 1 : 0;
}
