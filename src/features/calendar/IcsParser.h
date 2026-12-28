// IcsParser.h — streaming iCalendar (RFC 5545) reader for the calendar screen.
//
// Fed the body of an .ics feed in chunks of any size, it keeps only the few
// events that start soonest (or are running now) and never holds the feed.
// What it reads of each VEVENT: DTSTART, DTEND / DURATION, SUMMARY, LOCATION,
// STATUS, UID, RRULE, EXDATE and RECURRENCE-ID. Everything else, including
// VALARM / VTIMEZONE blocks and long DESCRIPTION lines, is skipped without
// being buffered.
//
// Time zones: a time with a trailing Z (or TZID=UTC/GMT) is UTC; any other
// TZID, and a floating time, is read in the device's own zone through the
// caller's `localToEpoch` (mktime on the device, setenv("TZ") in the tests).
// VTIMEZONE definitions are not read. Recurring events are expanded in wall
// time, so a weekly 09:00 meeting stays at 09:00 across a DST change.
//
// Recurrence: DAILY / WEEKLY / MONTHLY / YEARLY with INTERVAL,
// COUNT, UNTIL, WKST, BYDAY (with ordinals for MONTHLY and YEARLY+BYMONTH),
// BYMONTHDAY and BYMONTH; EXDATE; RECURRENCE-ID overrides. A rule using a
// part outside that set yields its first instance only and is counted in
// stats().unsupported.
//
// Memory: one block of sizeof(IcsWork) (~2.3 KB) from begin() to end(),
// nothing in between. Host-testable: no Arduino dependency.
#pragma once
#include <stdint.h>
#include <string.h>
#include <stddef.h>

#ifndef ICS_TITLE_MAX
#define ICS_TITLE_MAX   48     // font bytes kept of SUMMARY, with the NUL
#endif
#ifndef ICS_WHERE_MAX
#define ICS_WHERE_MAX   32     // font bytes kept of LOCATION, with the NUL
#endif
#ifndef ICS_LINE_MAX
#define ICS_LINE_MAX    256    // longest unfolded property line kept (longer: cut)
#endif
#ifndef ICS_CANDIDATES
#define ICS_CANDIDATES  8      // soonest instances kept while reading
#endif
#ifndef ICS_OVERRIDES
#define ICS_OVERRIDES   32     // RECURRENCE-ID overrides remembered per feed
#endif
#ifndef ICS_EXDATES
#define ICS_EXDATES     24     // EXDATE values remembered per event
#endif
#ifndef ICS_PER_SERIES
#define ICS_PER_SERIES  4      // instances one recurring event may contribute
#endif

// Local wall time -> Unix time in the device's zone. Returns false when the
// time cannot be represented.
typedef bool (*IcsLocalToEpoch)(int year, int month, int day,
                                int hour, int minute, int second, int64_t& out);

struct IcsEvent {
  int64_t start;                 // Unix time
  int64_t end;                   // Unix time, > start
  bool    allDay;
  char    title[ICS_TITLE_MAX];  // font bytes (Utf8Font.h), NUL-terminated
  char    where[ICS_WHERE_MAX];
  // All zero. A constructor, not member initialisers: those make the
  // compiler keep a zero copy of the struct to copy from, in RAM on the
  // ESP8266.
  IcsEvent() : start(0), end(0), allDay(false) {
    memset(title, 0, sizeof title);
    memset(where, 0, sizeof where);
  }
};

// Which of `n` events (soonest first) goes on the card: the first one, unless
// it is a long one that has begun (all day, or ICS_LONG_SEC and more) and
// others start before it ends. Then the first of those: a "no car" from 8 to
// 20 does not hide the day's appointments.
#define ICS_LONG_SEC (8 * 3600L)
uint8_t icsMainEvent(const IcsEvent* ev, uint8_t n, int64_t now);

struct IcsStats {
  uint32_t bytes = 0;            // fed so far
  uint16_t events = 0;           // VEVENTs seen
  uint16_t recurring = 0;        // with an RRULE
  uint16_t unsupported = 0;      // RRULE parts outside the supported set
  uint16_t overridesLost = 0;    // RECURRENCE-IDs beyond ICS_OVERRIDES
  uint16_t linesCut = 0;         // property lines longer than ICS_LINE_MAX
  bool     sawCalendar = false;  // BEGIN:VCALENDAR was read
  bool     sawEnd = false;       // END:VCALENDAR was read: nothing more to come
};

struct IcsWork;   // the working state, allocated by begin()

class IcsParser {
 public:
  ~IcsParser() { end(); }

  // Keep instances that end after `now` and start before `horizon`, all-day
  // ones only when `allDay`. False when the working state cannot be allocated.
  bool begin(int64_t now, int64_t horizon, IcsLocalToEpoch localToEpoch, bool allDay = true);
  void feed(const char* data, size_t len);
  // Ends the feed and writes up to `max` events, soonest first. Returns
  // how many. The working state stays allocated until end().
  uint8_t finish(IcsEvent* out, uint8_t max);
  void end();                    // frees the working state

  const IcsStats& stats() const { return stats_; }
  bool active() const { return w_ != nullptr; }

 private:
  void putChar(char c);
  void dispatchLine();
  void handleProperty(const char* name, const char* params, char* value);
  void beginEvent();
  void endEvent();

  IcsWork* w_ = nullptr;
  IcsStats stats_;
};

// ---- helpers, exposed for the tests ----------------------------------------
// Days since 1970-01-01 of a proleptic Gregorian date (negative before).
// int32: enough for any year the parser accepts (int16).
int32_t icsDaysFromCivil(int y, int m, int d);
void    icsCivilFromDays(int32_t z, int& y, int& m, int& d);
// Decodes `\\`, `\,`, `\;`, `\n`/`\N` in place in src, then UTF-8 to
// font bytes into dst (at most cap-1 bytes, NUL-terminated, trimmed).
void    icsTextToFont(char* src, char* dst, size_t cap);
