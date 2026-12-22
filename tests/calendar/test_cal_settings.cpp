// Calendar settings (defaults, limits, the JSON round trip, the secret
// address) and the webhook contract (CalClient.cpp's calParseWebhook).
// Built with the stand-in core headers of the fuzz target (see run.sh).
#include <ESP8266WiFi.h>
#include <LittleFS.h>
#include "Settings.h"
#include "CalClient.h"
#include "CalText.h"
#include "Utf8Font.h"
#include <ArduinoJson.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

FSClass LittleFS;
EspClass ESP;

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

static void apply(Settings& s, const char* json) {
  JsonDocument doc;
  if (deserializeJson(doc, json)) { printf("bad test json: %s\n", json); exit(2); }
  settingsApplyJson(s, doc.as<JsonObjectConst>());
}

// The /api/config text (secrets left out) or the file text (with them).
static void dump(const Settings& s, bool secrets, char* out, size_t cap) {
  JsonDocument doc;
  settingsToJson(s, doc.to<JsonObject>(), secrets);
  serializeJson(doc, out, cap);
}

static void testSettings() {
  Settings s;
  s.setDefaults();
  CHECK(s.calendar.source == CAL_SOURCE_ICS && s.calendar.url.length() == 0, "defaults: ics, no address");
  CHECK(s.calendar.pollSec == DEFAULT_CAL_POLL_SEC && s.calendar.days == DEFAULT_CAL_DAYS, "defaults: poll, days");
  CHECK(s.calendar.showAllDay && s.calendar.showLocation && !s.carouselCalendar, "defaults: flags");

  const char* secret = "https://user:pw@calendar.example.com/ical/abc%40group/private-0123456789abcdef/basic.ics";
  char json[512];
  snprintf(json, sizeof json,
           "{\"mode\":\"calendar\",\"carouselCalendar\":true,\"calendar\":{\"source\":0,\"url\":\"%s\","
           "\"pollSec\":600,\"days\":7,\"showAllDay\":false,\"showLocation\":false}}", secret);
  apply(s, json);
  CHECK(s.calendar.url == secret, "address stored");
  CHECK(s.carouselCalendar, "carousel flag");
  CHECK(s.calendar.pollSec == 600 && s.calendar.days == 7, "poll, days");
  CHECK(!s.calendar.showAllDay && !s.calendar.showLocation, "flags");

  // The page and the status never get the address back.
  char page[8192];
  dump(s, false, page, sizeof page);
  CHECK(!strstr(page, "private-0123456789abcdef"), "page text has no secret path");
  CHECK(!strstr(page, "user:pw"), "page text has no credentials");
  CHECK(strstr(page, "\"urlSet\":true") != nullptr, "page says an address is set");
  CHECK(strstr(page, "\"urlHost\":\"https://calendar.example.com\"") != nullptr, "page shows the host only: %s", page);
  CHECK(strstr(page, "\"mode\":\"calendar\"") != nullptr, "mode name");

  // A token in the query or the fragment stays hidden too.
  Settings q;
  q.setDefaults();
  apply(q, "{\"calendar\":{\"url\":\"http://relay.example.com?token=s3cr3t\"}}");
  dump(q, false, page, sizeof page);
  CHECK(!strstr(page, "s3cr3t") && strstr(page, "\"urlHost\":\"http://relay.example.com\""), "query cut: %s", page);
  apply(q, "{\"calendar\":{\"url\":\"http://relay.example.com#s3cr3t\"}}");
  dump(q, false, page, sizeof page);
  CHECK(!strstr(page, "s3cr3t"), "fragment cut");

  // The file keeps it, and reads back the same.
  char file[8192];
  dump(s, true, file, sizeof file);
  CHECK(strstr(file, "private-0123456789abcdef") != nullptr, "file text keeps the address");
  Settings t;
  t.setDefaults();
  apply(t, file);
  CHECK(t.calendar.url == secret && t.calendar.pollSec == 600 && t.calendar.days == 7 &&
        !t.calendar.showAllDay && !t.calendar.showLocation && t.carouselCalendar, "round trip");

  // Saving the page back (no address in it, or a blank one) keeps it.
  apply(t, page);
  CHECK(t.calendar.url == secret, "page save keeps the address");
  apply(t, "{\"calendar\":{\"url\":\"   \"}}");
  CHECK(t.calendar.url == secret, "blank keeps the address");
  apply(t, "{\"calendar\":{\"urlClear\":true}}");
  CHECK(t.calendar.url.length() == 0, "urlClear clears it");

  // Limits.
  apply(t, "{\"calendar\":{\"pollSec\":5,\"days\":0,\"source\":9}}");
  CHECK(t.calendar.pollSec == 300 && t.calendar.days == 1 && t.calendar.source == 1, "low limits");
  apply(t, "{\"calendar\":{\"pollSec\":99999,\"days\":500}}");
  CHECK(t.calendar.pollSec == 3600 && t.calendar.days == 60, "high limits");
  String longUrl = "https://example.com/";
  while (longUrl.length() <= CAL_URL_MAX) longUrl += "x";
  JsonDocument d;
  d["calendar"]["url"] = longUrl;
  apply(t, "{\"calendar\":{\"url\":\"http://ok.example.com/a.ics\"}}");
  settingsApplyJson(t, d.as<JsonObjectConst>());
  CHECK(t.calendar.url == "http://ok.example.com/a.ics", "too long an address is refused");
}

// ---- webhook -------------------------------------------------------------------
static bool hostLocal(int y, int mo, int d, int h, int mi, int s, int64_t& out) {
  struct tm t = {};
  t.tm_year = y - 1900; t.tm_mon = mo - 1; t.tm_mday = d;
  t.tm_hour = h; t.tm_min = mi; t.tm_sec = s; t.tm_isdst = -1;
  time_t r = mktime(&t);
  if (r == (time_t)-1) return false;
  out = r;
  return true;
}

static int hook(const char* json, int64_t now, IcsEvent* ev, bool allDay = true) {
  return calParseWebhook(json, strlen(json), now, now + 14 * 86400LL, allDay, hostLocal, ev, CAL_KEEP);
}

static void testWebhook() {
  // 2026-12-09 09:00:00 UTC = 10:00 in Paris
  const int64_t now = 1796806800LL;
  IcsEvent ev[CAL_KEEP];

  uint8_t n = hook("{\"events\":[]}", now, ev);
  CHECK(n == 0, "empty list");
  CHECK(hook("not json", now, ev) == -1, "garbage");
  CHECK(hook("{\"other\":1}", now, ev) == -1, "no events key");
  CHECK(hook("{\"events\":[{\"start\":1}", now, ev) == -1, "cut short");

  n = hook("{\"events\":["
           "{\"start\":1796817600,\"end\":1796821200,\"title\":\"Late\"},"
           "{\"start\":\"2026-12-09T10:30:00Z\",\"title\":\"Café\",\"location\":\"Brest\"},"
           "{\"start\":\"2026-12-09T08:00:00Z\",\"end\":\"2026-12-09T08:30:00Z\",\"title\":\"Past\"},"
           "{\"start\":\"2026-12-09T10:00:00+01:00\",\"end\":\"2026-12-09T11:00:00+01:00\",\"title\":\"Running\"},"
           "{\"start\":\"2026-12-10\",\"title\":\"Holiday\"},"
           "{\"start\":\"2026-12-09T15:00:00\",\"title\":\"Local\"},"
           "{\"start\":\"bad\",\"title\":\"Bad\"},"
           "{\"start\":\"2027-06-01T10:00:00Z\",\"title\":\"Far\"}"
           "]}", now, ev);
  CHECK(n == CAL_KEEP, "kept %d", n);
  CHECK(!strcmp(ev[0].title, "Running") && ev[0].start == now, "running first: %s", ev[0].title);
  CHECK(!strcmp(ev[1].title, "Caf\x82") && ev[1].end == ev[1].start + 1, "UTF-8 to font, end optional: %s", ev[1].title);
  CHECK(!strcmp(ev[1].where, "Brest"), "location");
  CHECK(!strcmp(ev[2].title, "Late") && ev[2].start == 1796817600LL, "epoch");
  CHECK(!strcmp(ev[3].title, "Local") && ev[3].start == 1796824800LL, "device time (Paris): %lld",
        (long long)ev[3].start);

  // All-day: midnight device time, a day long; left out when not wanted.
  n = hook("{\"events\":[{\"start\":\"2026-12-10\",\"title\":\"Holiday\"}]}", now, ev);
  CHECK(n == 1 && ev[0].allDay && ev[0].end - ev[0].start == 86400 && ev[0].start == 1796857200LL, "all day");
  n = hook("{\"events\":[{\"start\":\"2026-12-10\",\"title\":\"Holiday\"},"
           "{\"start\":1796817600,\"allDay\":true,\"title\":\"Flag\"}]}", now, ev, false);
  CHECK(n == 0, "all-day left out");

  // Malformed ISO text is skipped, not misread.
  const char* bad[] = {"2026-13-01T10:00:00Z", "2026-12-09T25:00:00Z", "2026-12-09T10:00:00+0", "2026-12-09X",
                       "2026-12-9", "2026-12-09T10:00:00Zjunk", "", "-5", "2026-12-09T10:00:00+01:0",
                       "2026-12-09T10:00:00+01:00x", "2026-12-09T10", "2026-12-09T10:0", "20261209",
                       "2026-12-09T1a:00Z", "2026-12-09T10:00:+5Z"};
  for (const char* b : bad) {
    char j[160];
    snprintf(j, sizeof j, "{\"events\":[{\"start\":\"%s\",\"title\":\"x\"}]}", b);
    CHECK(hook(j, now, ev) == 0, "rejects '%s'", b);
  }
  CHECK(hook("{\"events\":[{\"start\":-5,\"title\":\"x\"}]}", now, ev) == 0, "negative epoch");
  // Fractions and a compact offset.
  n = hook("{\"events\":[{\"start\":\"2026-12-09T11:00:00.250+0100\",\"title\":\"x\"}]}", now, ev);
  CHECK(n == 1 && ev[0].start == now + 3600, "fraction + compact offset");
  // No seconds, an offset west of UTC.
  n = hook("{\"events\":[{\"start\":\"2026-12-09T10:00-02:00\",\"title\":\"x\"}]}", now, ev);
  CHECK(n == 1 && ev[0].start == now + 3 * 3600, "no seconds + negative offset");
  // A long title is cut to the field.
  n = hook("{\"events\":[{\"start\":1796817600,\"title\":\"0123456789012345678901234567890123456789012345678901234567890123456789\"}]}", now, ev);
  CHECK(n == 1 && strlen(ev[0].title) == ICS_TITLE_MAX - 1, "title cut");
  // Hebrew is kept, in reading order: the screen turns it round (CalRtl.cpp).
  n = hook("{\"events\":[{\"start\":1796817600,\"title\":\"שלום Zoom\",\"location\":\"אב\"}]}", now, ev);
  const char F = (char)UTF8_HEBREW_FIRST;      // alef
  const char title[] = {(char)(F + 25), (char)(F + 12), (char)(F + 5), (char)(F + 13), ' ', 'Z', 'o', 'o', 'm', 0};
  const char where[] = {F, (char)(F + 1), 0};
  CHECK(n == 1 && !strcmp(ev[0].title, title) && !strcmp(ev[0].where, where), "Hebrew title and place");
}

// The screen's words fit their places in every language: a message wraps on
// two lines of 18 characters (text size 2, cut at a space), "Tomorrow 09:00"
// and "Wed 30 Sep 09:00" fit one.
static bool fitsTwoLines(const char* t, size_t per) {
  size_t n = strlen(t);
  if (n <= per) return true;
  size_t cut = per;
  while (cut > 0 && t[cut] != ' ') cut--;
  if (cut == 0) cut = per;
  const char* rest = t + cut;
  while (*rest == ' ') rest++;
  return strlen(rest) <= per;
}

static void testWords() {
  for (uint8_t lang = 0; lang < 6; lang++) {
    char w[64];
    for (uint8_t id = 0; id < CW_COUNT; id++) {
      calWord(lang, id, w, sizeof w);
      CHECK(w[0] != 0, "lang %d word %d is empty", lang, id);
      CHECK(!strchr(w, '|'), "lang %d word %d", lang, id);
    }
    for (uint8_t id = CW_NO_EVENTS; id <= CW_LOADING; id++) {
      calWord(lang, id, w, sizeof w);
      CHECK(fitsTwoLines(w, 18), "lang %d message '%s' takes more than two lines", lang, w);
    }
    char t[64];
    calWord(lang, CW_TODAY, t, sizeof t);
    CHECK(strlen(t) + 6 <= 18, "lang %d '%s 09:00'", lang, t);
    calWord(lang, CW_TOMORROW, t, sizeof t);
    CHECK(strlen(t) + 6 <= 18, "lang %d '%s 09:00'", lang, t);
    calWord(lang, CW_NOW, t, sizeof t);
    CHECK(strlen(t) + 8 <= 18, "lang %d '%s -> 14:30'", lang, t);
    calWord(lang, CW_IN, t, sizeof t);
    CHECK(strlen(t) + 8 <= 18, "lang %d '%s 11 h 59'", lang, t);
    calWord(lang, CW_ALL_DAY, t, sizeof t);
    CHECK(strlen(t) <= 18, "lang %d '%s'", lang, t);
    for (uint8_t d = 0; d < 7; d++)
      for (uint8_t m = 0; m < 12; m++) {
        char dn[16], mn[16];
        calWord(lang, CW_DAY0 + d, dn, sizeof dn);
        calWord(lang, CW_MON0 + m, mn, sizeof mn);
        // "Wed 30 Sep 09:00", the longest day label with a time
        CHECK(strlen(dn) + strlen(mn) + 4 + 6 <= 18, "lang %d '%s 30 %s 09:00'", lang, dn, mn);
      }
  }
  // Accents become font bytes: "Déc" is D, 0x82, c.
  char w[16];
  calWord(3, CW_MON0 + 11, w, sizeof w);
  CHECK(!strcmp(w, "D\x82" "c"), "French December: %s", w);
  calWord(9, CW_TODAY, w, sizeof w);
  CHECK(!strcmp(w, "Today"), "unknown language falls back to English");
}

// The column of a running event in the list: when it ends, in every language.
static void testRunningUntil() {
  // Thu 10 Dec 2026 12:00 in Paris
  const int64_t H = 3600, noon = 1796900400LL, day = noon - 12 * H;
  struct { int64_t from, to; bool allDay; const char *big, *small; } cases[] = {
    {day + 8 * H, day + 20 * H, false, "\x1A" "20:00", ""},           // a "no car"
    {day - 2 * H, day + 30 * H, false, "\x1A" "06:00", "Tomorrow"},   // over midnight
    {day - 2 * H, day + 54 * H, false, "\x1A" "06:00", "12 Dec"},
    {day + 8 * H, day + 24 * H, false, "\x1A" "00:00", "Tomorrow"},
    {day - 72 * H, day + 48 * H, true, "\x1A" "Fri", "11 Dec"},       // Mon to Fri
    {day - 72 * H, day + 24 * H, true, "\x1A" "Thu", "Today"},        // its last day
    {day, day + 24 * H, true, "Thu", "Today"},                        // a single day
    {day - 72 * H, day + 240 * H, true, "\x1A" "Sat", "19 Dec"},      // over a week
  };
  char big[40], small[40];
  for (auto& c : cases) {
    IcsEvent e;
    e.start = c.from; e.end = c.to; e.allDay = c.allDay;
    calRunningUntil(0, e, noon, big, sizeof big, small, sizeof small);
    CHECK(!strcmp(big, c.big) && !strcmp(small, c.small), "want '%s' '%s', got '%s' '%s'", c.big, c.small, big, small);
    // The column: 72 px, six characters at size 2 and twelve at size 1.
    for (uint8_t lang = 0; lang < 6; lang++)
      for (int d = 0; d < 366; d++) {
        IcsEvent f = e;
        f.start += d * 24 * H; f.end += d * 24 * H;
        calRunningUntil(lang, f, noon + d * 24 * H, big, sizeof big, small, sizeof small);
        CHECK(big[0] && strlen(big) <= 6 && strlen(small) <= 12, "lang %d '%s' '%s'", lang, big, small);
      }
  }
}

int main() {
  setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
  tzset();
  testSettings();
  testWebhook();
  testWords();
  testRunningUntil();
  printf("calendar settings+webhook: %d checks, %d failed\n", g_checks, g_failed);
  return g_failed ? 1 : 0;
}
