// Host tests for the streaming iCalendar reader (src/features/calendar/IcsParser.cpp).
//
//   test_ics                       the unit checks below
//   test_ics --cli FILE NOW HOR    reads FILE (an .ics), prints what the parser
//                                  keeps: "start end allDay|title|where", one
//                                  per line. Used by diff_rrule.py against a
//                                  dateutil reference. Times are Unix seconds,
//                                  the zone is $TZ.
#include "IcsParser.h"
#include "Utf8Font.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <time.h>
#include <vector>

static int g_fail = 0, g_pass = 0;
#define CHECK(c) do { if (c) g_pass++; else { g_fail++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECK_EQ(a, b) do { long long _a = (long long)(a), _b = (long long)(b); if (_a == _b) g_pass++; else { g_fail++; fprintf(stderr, "FAIL %s:%d: %s == %s (%lld vs %lld)\n", __FILE__, __LINE__, #a, #b, _a, _b); } } while (0)
#define CHECK_STR(a, b) do { if (!strcmp((a), (b))) g_pass++; else { g_fail++; fprintf(stderr, "FAIL %s:%d: \"%s\" vs \"%s\"\n", __FILE__, __LINE__, (a), (b)); } } while (0)

// Device-local wall time, as the firmware does it (mktime in $TZ).
static bool hostLocal(int y, int mo, int d, int h, int mi, int s, int64_t& out) {
  struct tm t = {};
  t.tm_year = y - 1900; t.tm_mon = mo - 1; t.tm_mday = d;
  t.tm_hour = h; t.tm_min = mi; t.tm_sec = s; t.tm_isdst = -1;
  time_t r = mktime(&t);
  if (r == (time_t)-1) return false;
  out = (int64_t)r;
  return true;
}

static int64_t utc(int y, int mo, int d, int h = 0, int mi = 0, int s = 0) {
  return (int64_t)icsDaysFromCivil(y, mo, d) * 86400 + h * 3600 + mi * 60 + s;
}
static int64_t local(int y, int mo, int d, int h = 0, int mi = 0, int s = 0) {
  int64_t t = 0;
  hostLocal(y, mo, d, h, mi, s, t);
  return t;
}

struct Result {
  uint8_t n = 0;
  IcsEvent ev[8];
  IcsStats st;
};

// Feeds `ics` in chunks of `chunk` bytes (0: all at once).
static Result run(const std::string& ics, int64_t now, int64_t horizon, size_t chunk = 0, uint8_t max = 3) {
  Result r;
  IcsParser p;
  if (!p.begin(now, horizon, hostLocal)) { fprintf(stderr, "alloc\n"); exit(2); }
  if (!chunk) chunk = ics.size() ? ics.size() : 1;
  for (size_t i = 0; i < ics.size(); i += chunk)
    p.feed(ics.data() + i, (ics.size() - i < chunk) ? ics.size() - i : chunk);
  r.n = p.finish(r.ev, max);
  r.st = p.stats();
  p.end();
  return r;
}

static std::string cal(const std::string& body) {
  return "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//test//EN\r\n" + body + "END:VCALENDAR\r\n";
}
static std::string ev(const std::string& props) {
  return "BEGIN:VEVENT\r\n" + props + "END:VEVENT\r\n";
}

static bool sameResult(const Result& a, const Result& b) {
  if (a.n != b.n) return false;
  for (uint8_t i = 0; i < a.n; i++) {
    if (a.ev[i].start != b.ev[i].start || a.ev[i].end != b.ev[i].end ||
        a.ev[i].allDay != b.ev[i].allDay || strcmp(a.ev[i].title, b.ev[i].title) ||
        strcmp(a.ev[i].where, b.ev[i].where)) return false;
  }
  return true;
}

// ---------------------------------------------------------------------------
static void testCivil() {
  CHECK_EQ(icsDaysFromCivil(1970, 1, 1), 0);
  CHECK_EQ(icsDaysFromCivil(2000, 3, 1), 11017);
  CHECK_EQ(icsDaysFromCivil(1969, 12, 31), -1);
  for (int32_t z = -800000; z < 800000; z += 997) {
    int y, m, d;
    icsCivilFromDays(z, y, m, d);
    CHECK_EQ(icsDaysFromCivil(y, m, d), z);
  }
}

static void testBasics() {
  const int64_t now = utc(2026, 12, 9, 8, 0);
  std::string ics = cal(
    ev("UID:a\r\nDTSTART:20261209T100000Z\r\nDTEND:20261209T110000Z\r\nSUMMARY:Second\r\nLOCATION:Room 2\r\n") +
    ev("UID:b\r\nDTSTART:20261209T090000Z\r\nDTEND:20261209T093000Z\r\nSUMMARY:First\r\n") +
    ev("UID:c\r\nDTSTART:20261208T090000Z\r\nDTEND:20261208T100000Z\r\nSUMMARY:Past\r\n") +
    ev("UID:d\r\nDTSTART:20261209T073000Z\r\nDTEND:20261209T083000Z\r\nSUMMARY:Running\r\n") +
    ev("UID:e\r\nDTSTART:20261210T090000Z\r\nDURATION:PT45M\r\nSUMMARY:Fourth\r\n"));
  Result r = run(ics, now, now + 30 * 86400);
  CHECK_EQ(r.n, 3);
  CHECK_STR(r.ev[0].title, "Running");
  CHECK_STR(r.ev[1].title, "First");
  CHECK_STR(r.ev[2].title, "Second");
  CHECK_STR(r.ev[2].where, "Room 2");
  CHECK_EQ(r.ev[2].start, utc(2026, 12, 9, 10));
  CHECK_EQ(r.ev[2].end, utc(2026, 12, 9, 11));
  CHECK_EQ(r.st.events, 5);
  CHECK(r.st.sawCalendar);
  Result r4 = run(ics, now, now + 30 * 86400, 0, 4);
  CHECK_EQ(r4.n, 4);
  CHECK_STR(r4.ev[3].title, "Fourth");
  CHECK_EQ(r4.ev[3].end - r4.ev[3].start, 45 * 60);
  // horizon
  Result h = run(ics, now, utc(2026, 12, 9, 9, 30));
  CHECK_EQ(h.n, 2);
}

static void testChunking() {
  const int64_t now = utc(2026, 12, 9, 8, 0);
  std::string ics = cal(
    ev("UID:x1\r\nDTSTART;TZID=Europe/Paris:20261209T100000\r\nDTEND;TZID=Europe/Paris:20261209T110000\r\n"
       "SUMMARY:R\xC3\xA9union d'\xC3\xA9quipe\\, salle\r\n  B12 avec un titre qui est bien trop long pour l'\xC3\xA9\r\n cran\r\n"
       "DESCRIPTION:" + std::string(3000, 'x') + "\r\n"
       "LOCATION:Caf\xC3\xA9\r\n") +
    ev("UID:x2\r\nDTSTART:20261211T120000Z\r\nDTEND:20261211T130000Z\r\nSUMMARY:Lunch\r\n"
       "BEGIN:VALARM\r\nTRIGGER:-PT15M\r\nDESCRIPTION:Reminder\r\nACTION:DISPLAY\r\nSUMMARY:Alarm\r\nEND:VALARM\r\n") +
    ev("UID:x3\r\nDTSTART;VALUE=DATE:20261212\r\nDTEND;VALUE=DATE:20261213\r\nSUMMARY:Holiday\r\n"));
  Result whole = run(ics, now, now + 30 * 86400);
  CHECK_EQ(whole.n, 3);
  CHECK_STR(whole.ev[1].title, "Lunch");          // VALARM SUMMARY ignored
  CHECK(whole.ev[2].allDay);
  CHECK_EQ(whole.ev[2].end - whole.ev[2].start, 86400);
  bool same = true;
  for (size_t c = 1; c <= 64 && same; c++) same = sameResult(whole, run(ics, now, now + 30 * 86400, c));
  CHECK(same);
  // LF only, and folds with a tab
  std::string lf;
  for (char ch : ics) if (ch != '\r') lf += ch;
  CHECK(sameResult(whole, run(lf, now, now + 30 * 86400)));
  CHECK(sameResult(whole, run(lf, now, now + 30 * 86400, 3)));
  // text: unescaped, accents to font bytes, cut to ICS_TITLE_MAX-1
  char expect[ICS_TITLE_MAX];
  utf8ToFont("R\xC3\xA9union d'\xC3\xA9quipe, salle B12 avec un titre qui est bien trop", expect, sizeof expect);
  CHECK_STR(whole.ev[0].title, expect);
  CHECK_EQ(strlen(whole.ev[0].title), ICS_TITLE_MAX - 1);
  CHECK_EQ((uint8_t)whole.ev[0].where[3], 0x82);   // é in the font
  CHECK(whole.st.linesCut >= 0);
}

static void testTimezones() {
  // Europe/Paris in $TZ: a TZID time is read as device-local time.
  const int64_t now = utc(2026, 7, 1, 0, 0);
  std::string ics = cal(
    ev("UID:t1\r\nDTSTART;TZID=\"Europe/Paris\":20260701T090000\r\nDTEND;TZID=Europe/Paris:20260701T100000\r\nSUMMARY:Local\r\n") +
    ev("UID:t2\r\nDTSTART;TZID=UTC:20260701T090000\r\nDTEND;TZID=UTC:20260701T100000\r\nSUMMARY:Utc\r\n") +
    ev("UID:t3\r\nDTSTART:20260701T090000\r\nSUMMARY:Floating\r\n"));
  Result r = run(ics, now, now + 86400);
  CHECK_EQ(r.n, 3);
  CHECK_STR(r.ev[0].title, "Local");
  CHECK_EQ(r.ev[0].start, utc(2026, 7, 1, 7));     // CEST = UTC+2
  CHECK_EQ(r.ev[2].title[0], 'U');
  CHECK_EQ(r.ev[2].start, utc(2026, 7, 1, 9));
  CHECK_EQ(r.ev[1].start, utc(2026, 7, 1, 7));     // floating = local
  CHECK_EQ(r.ev[1].end, r.ev[1].start + 1);        // no end: an instant
}

static void testRecurrence() {
  // Weekly at 09:00 Paris across the October DST change: stays 09:00 local.
  int64_t now = utc(2026, 10, 20, 12);
  std::string ics = cal(ev(
    "UID:w\r\nDTSTART;TZID=Europe/Paris:20260901T090000\r\nDTEND;TZID=Europe/Paris:20260901T100000\r\n"
    "RRULE:FREQ=WEEKLY;BYDAY=TU\r\nSUMMARY:Weekly\r\n"));
  Result r = run(ics, now, now + 60 * 86400);
  CHECK_EQ(r.n, 3);
  CHECK_EQ(r.ev[0].start, local(2026, 10, 27, 9));
  CHECK_EQ(r.ev[0].start, utc(2026, 10, 27, 8));   // after the change: UTC+1
  CHECK_EQ(r.ev[1].start, local(2026, 11, 3, 9));
  CHECK_EQ(r.ev[0].end - r.ev[0].start, 3600);
  CHECK_EQ(r.st.recurring, 1);
  CHECK_EQ(r.st.unsupported, 0);

  // EXDATE and a moved instance (RECURRENCE-ID) before and after the master.
  for (int order = 0; order < 2; order++) {
    std::string master = ev(
      "UID:s\r\nDTSTART:20261201T080000Z\r\nDTEND:20261201T083000Z\r\nRRULE:FREQ=DAILY\r\n"
      "EXDATE:20261210T080000Z,20261211T080000Z\r\nSUMMARY:Standup\r\n");
    std::string moved = ev(
      "UID:s\r\nRECURRENCE-ID:20261212T080000Z\r\nDTSTART:20261212T150000Z\r\nDTEND:20261212T153000Z\r\nSUMMARY:Standup (moved)\r\n");
    std::string cancelled = ev(
      "UID:s\r\nRECURRENCE-ID:20261213T080000Z\r\nDTSTART:20261213T080000Z\r\nSTATUS:CANCELLED\r\nSUMMARY:Standup\r\n");
    std::string body = order ? moved + cancelled + master : master + moved + cancelled;
    Result s = run(cal(body), utc(2026, 12, 9, 9), utc(2027, 1, 9));
    CHECK_EQ(s.n, 3);
    CHECK_EQ(s.ev[0].start, utc(2026, 12, 12, 15));
    CHECK_STR(s.ev[0].title, "Standup (moved)");
    CHECK_EQ(s.ev[1].start, utc(2026, 12, 14, 8));
    CHECK_EQ(s.ev[2].start, utc(2026, 12, 15, 8));
  }

  // COUNT / UNTIL end a series.
  Result c = run(cal(ev("UID:c\r\nDTSTART:20261201T080000Z\r\nRRULE:FREQ=DAILY;COUNT=10\r\nSUMMARY:C\r\n")),
                 utc(2026, 12, 9, 9), utc(2027, 1, 9));
  CHECK_EQ(c.n, 1);
  CHECK_EQ(c.ev[0].start, utc(2026, 12, 10, 8));
  Result u = run(cal(ev("UID:u\r\nDTSTART:20261201T080000Z\r\nRRULE:FREQ=DAILY;UNTIL=20261209T080000Z\r\nSUMMARY:U\r\n")),
                 utc(2026, 12, 9, 9), utc(2027, 1, 9));
  CHECK_EQ(u.n, 0);

  // Monthly: second Monday, last Friday; yearly birthday from long ago.
  Result m = run(cal(
    ev("UID:m1\r\nDTSTART:20260112T180000Z\r\nRRULE:FREQ=MONTHLY;BYDAY=2MO\r\nSUMMARY:2MO\r\n") +
    ev("UID:m2\r\nDTSTART;VALUE=DATE:19850214\r\nRRULE:FREQ=YEARLY\r\nSUMMARY:Birthday\r\n") +
    ev("UID:m3\r\nDTSTART:20260130T170000Z\r\nRRULE:FREQ=MONTHLY;BYDAY=-1FR\r\nSUMMARY:LastFri\r\n")),
    utc(2026, 12, 15), utc(2027, 3, 1), 0, 6);
  CHECK_EQ(m.n, 6);
  CHECK_EQ(m.ev[0].start, utc(2026, 12, 25, 17));   // last Friday of December
  CHECK_EQ(m.ev[1].start, utc(2027, 1, 11, 18));    // second Monday of January
  CHECK_EQ(m.ev[2].start, utc(2027, 1, 29, 17));
  CHECK_EQ(m.ev[3].start, utc(2027, 2, 8, 18));
  CHECK_EQ(m.ev[4].start, local(2027, 2, 14));      // birthday, all day, local midnight
  CHECK(m.ev[4].allDay);

  // Unsupported rule part: only the first instance, counted.
  Result x = run(cal(ev("UID:x\r\nDTSTART:20261220T080000Z\r\nRRULE:FREQ=MONTHLY;BYSETPOS=-1;BYDAY=MO,TU\r\nSUMMARY:X\r\n")),
                 utc(2026, 12, 9), utc(2027, 3, 1));
  CHECK_EQ(x.n, 1);
  CHECK_EQ(x.st.unsupported, 1);
}

// Malformed input never crashes and never yields an event out of range.
static void testGarbage() {
  const int64_t now = utc(2026, 12, 9);
  const char* bits[] = {"BEGIN:VEVENT\r\n", "END:VEVENT\r\n", "DTSTART:20261210T080000Z\r\n",
                        "DTSTART:2026\r\n", "RRULE:FREQ=DAILY;INTERVAL=0\r\n", "RRULE:FREQ=WEEKLY;BYDAY=XX\r\n",
                        "RRULE:FREQ=MONTHLY;BYMONTHDAY=-31,31\r\n", "DURATION:P\r\n", "DURATION:-PT1H\r\n",
                        "SUMMARY:\xC3\r\n", "EXDATE:,,\r\n", "RECURRENCE-ID:20261210\r\n", " folded\r\n",
                        "\r\n", "BEGIN:VALARM\r\n", "END:VALARM\r\n", "UID:\r\n", ":\r\n", ";;;:\r\n",
                        "DTSTART;TZID=\"a:b\";VALUE=DATE:20261211\r\n", "RRULE:FREQ=YEARLY;BYMONTH=2;BYMONTHDAY=29\r\n"};
  srand(7);
  int bad = 0;
  for (int round = 0; round < 3000; round++) {
    std::string s;
    int n = rand() % 40;
    for (int i = 0; i < n; i++) {
      s += bits[rand() % (sizeof bits / sizeof bits[0])];
      if (rand() % 9 == 0) s += (char)(rand() % 256);
    }
    Result r = run(s, now, now + 400 * 86400, 1 + rand() % 7, 8);
    for (uint8_t i = 0; i < r.n; i++)
      if (r.ev[i].end <= now || r.ev[i].start >= now + 400 * 86400 || r.ev[i].end <= r.ev[i].start ||
          strlen(r.ev[i].title) >= ICS_TITLE_MAX) bad++;
    for (uint8_t i = 1; i < r.n; i++) if (r.ev[i].start < r.ev[i - 1].start) bad++;
  }
  CHECK_EQ(bad, 0);
}

// Points of the maintainer's review of the calendar PR.
static void testReview() {
  const int64_t now = utc(2026, 12, 9, 9, 0), hor = now + 14 * 86400LL;

  // An ordinal over 5 counts in a month: unsupported (the rule shows its
  // first date), not a walk of 3,000 years x 12 months x 16 entries. Many
  // such events in one feed stay fast.
  std::string bad;
  for (int i = 0; i < 40; i++)
    bad += ev("UID:w" + std::to_string(i) + "\r\nDTSTART:20200106T090000Z\r\nSUMMARY:W\r\n"
              "RRULE:FREQ=YEARLY;BYMONTH=1,2,3,4,5,6,7,8,9,10,11,12;"
              "BYDAY=53MO,53TU,53WE,53TH,53FR,53SA,53SU,-53MO,-53TU,-53WE,-53TH,-53FR,-53SA,-53SU,52MO,52TU\r\n");
  clock_t c0 = clock();
  Result r = run(cal(bad), now, hor, 97);
  double ms = 1000.0 * (double)(clock() - c0) / CLOCKS_PER_SEC;
  CHECK_EQ(r.st.unsupported, 40);
  CHECK_EQ(r.n, 0);
  CHECK(ms < 2000);
  r = run(cal(ev("UID:m5\r\nDTSTART:20261130T090000Z\r\nSUMMARY:Fifth Monday\r\nRRULE:FREQ=MONTHLY;BYDAY=5MO\r\n")), now, now + 120 * 86400LL);
  CHECK_EQ(r.st.unsupported, 0);
  CHECK_EQ(r.n, 1);
  CHECK_EQ(r.ev[0].start, utc(2027, 3, 29, 9, 0));   // after Nov 30: Mar 29 2027 (Dec, Jan, Feb have 4)
  r = run(cal(ev("UID:m6\r\nDTSTART:20261130T090000Z\r\nSUMMARY:X\r\nRRULE:FREQ=MONTHLY;BYDAY=6MO\r\n")), now, hor);
  CHECK_EQ(r.st.unsupported, 1);

  // A UTF-8 byte order mark before BEGIN:VCALENDAR, fed at every chunk size.
  const std::string bom = "\xEF\xBB\xBF" + cal(ev("UID:b\r\nDTSTART:20261209T100000Z\r\nSUMMARY:Bom\r\n"));
  for (size_t chunk = 1; chunk <= 5; chunk++) {
    r = run(bom, now, hor, chunk);
    CHECK(r.st.sawCalendar);
    CHECK_EQ(r.n, 1);
  }

  // A DURATION of centuries: no overflow, the event running now is shown.
  r = run(cal(ev("UID:d\r\nDTSTART:20200101T000000Z\r\nDURATION:P99999999W\r\nSUMMARY:Long\r\n"
                 "RRULE:FREQ=YEARLY\r\n")), now, hor);
  CHECK(r.n >= 1);

  // COUNT rules that started long ago: a plain DAILY or WEEKLY rule jumps
  // to today (counting the days it jumps over), past the 3,000-period walk.
  r = run(cal(ev("UID:c1\r\nDTSTART:20160101T080000Z\r\nSUMMARY:Pill\r\nRRULE:FREQ=DAILY;COUNT=5000\r\n")), now, hor);
  CHECK_EQ(r.n, 3);
  CHECK_EQ(r.ev[0].start, utc(2026, 12, 10, 8, 0));   // today's 08:00 is over (no length)
  r = run(cal(ev("UID:c2\r\nDTSTART:20160101T080000Z\r\nSUMMARY:Pill\r\nRRULE:FREQ=DAILY;COUNT=3000\r\n")), now, hor);
  CHECK_EQ(r.n, 0);                                               // ended in March 2024
  r = run(cal(ev("UID:c3\r\nDTSTART:20160101T080000Z\r\nSUMMARY:Pill\r\nRRULE:FREQ=DAILY;INTERVAL=2;COUNT=2000\r\n")), now, hor);
  CHECK_EQ(r.n, 2);                                               // Dec 10 and Dec 12, the last
  CHECK_EQ(r.ev[0].start, utc(2026, 12, 10, 8, 0));
  r = run(cal(ev("UID:c4\r\nDTSTART:20000103T080000Z\r\nSUMMARY:W\r\nRRULE:FREQ=WEEKLY;COUNT=1410\r\n")), now, hor);
  CHECK_EQ(r.n, 2);                                               // Dec 14 and Dec 21 (python-dateutil)
}

static int cli(const char* path, long long now, long long horizon) {
  FILE* f = fopen(path, "rb");
  if (!f) { perror(path); return 2; }
  std::string s;
  char buf[4096];
  size_t n;
  while ((n = fread(buf, 1, sizeof buf, f)) > 0) s.append(buf, n);
  fclose(f);
  Result r = run(s, now, horizon, 997, 8);
  for (uint8_t i = 0; i < r.n; i++)
    printf("%lld %lld %d|%s|%s\n", (long long)r.ev[i].start, (long long)r.ev[i].end, r.ev[i].allDay ? 1 : 0,
           r.ev[i].title, r.ev[i].where);
  fprintf(stderr, "events=%u recurring=%u unsupported=%u\n", r.st.events, r.st.recurring, r.st.unsupported);
  return 0;
}

// The card: a long event that has begun leaves it to what starts before it ends.
static void testMainEvent() {
  const int64_t H = 3600, day = 1000000 * H;   // midnight of some day
  auto ev = [&](int64_t from, int64_t to, bool allDay = false) {
    IcsEvent e; e.start = day + from * H; e.end = day + to * H; e.allDay = allDay; return e;
  };
  IcsEvent a[4] = { ev(8, 20), ev(13, 14), ev(15, 22), ev(30, 31) };
  CHECK_EQ(icsMainEvent(a, 4, day + 7 * H), 0);        // the long one is next
  CHECK_EQ(icsMainEvent(a, 4, day + 9 * H), 1);        // begun: 13:00 is next
  CHECK_EQ(icsMainEvent(a, 4, day + 13 * H + 60), 1);  // and while it runs
  IcsEvent b[2] = { ev(8, 20), ev(30, 31) };
  CHECK_EQ(icsMainEvent(b, 2, day + 9 * H), 0);        // nothing before it ends
  IcsEvent c[2] = { ev(9, 16), ev(12, 13) };
  CHECK_EQ(icsMainEvent(c, 2, day + 10 * H), 0);       // 7 hours: not long
  IcsEvent d[4] = { ev(0, 24, true), ev(8, 20), ev(21, 22), ev(30, 31) };
  CHECK_EQ(icsMainEvent(d, 4, day + 9 * H), 2);        // two long ones
  IcsEvent e[2] = { ev(0, 24, true), ev(24, 48, true) };
  CHECK_EQ(icsMainEvent(e, 2, day + 9 * H), 0);
  CHECK_EQ(icsMainEvent(e, 1, day + 9 * H), 0);
  CHECK_EQ(icsMainEvent(e, 0, day), 0);
}

int main(int argc, char** argv) {
  if (!getenv("TZ")) setenv("TZ", "Europe/Paris", 1);
  tzset();
  if (argc == 5 && !strcmp(argv[1], "--cli")) return cli(argv[2], atoll(argv[3]), atoll(argv[4]));
  testCivil();
  testBasics();
  testChunking();
  testTimezones();
  testRecurrence();
  testGarbage();
  testReview();
  testMainEvent();
  printf("ics: %d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
