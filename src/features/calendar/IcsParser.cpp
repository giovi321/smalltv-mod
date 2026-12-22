// IcsParser.cpp — see IcsParser.h for the contract.
#include "IcsParser.h"
#include "Utf8Font.h"
#include <pgmspace.h>
#include <stdlib.h>
#include <string.h>
#include <new>
#ifdef ARDUINO
#include <Arduino.h>
#define ICS_YIELD() yield()   // a long rule walk feeds the ESP8266 watchdog
#else
#define ICS_YIELD() ((void)0)
#endif

// ===========================================================================
// Calendar arithmetic (proleptic Gregorian, H. Hinnant's algorithms)
// ===========================================================================
int32_t icsDaysFromCivil(int y, int m, int d) {
  y -= m <= 2;
  const int32_t era = (y >= 0 ? y : y - 399) / 400;
  const int32_t yoe = y - era * 400;
  const int32_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const int32_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
}

void icsCivilFromDays(int32_t z, int& y, int& m, int& d) {
  z += 719468;
  const int32_t era = (z >= 0 ? z : z - 146096) / 146097;
  const int32_t doe = z - era * 146097;
  const int32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const int32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const int32_t mp = (5 * doy + 2) / 153;
  d = doy - (153 * mp + 2) / 5 + 1;
  m = mp < 10 ? mp + 3 : mp - 9;
  y = yoe + era * 400 + (m <= 2);
}

static int64_t floorDiv(int64_t a, int64_t b) {
  int64_t q = a / b;
  if ((a % b != 0) && ((a < 0) != (b < 0))) q--;
  return q;
}

// Day numbers (days since 1970-01-01) are int32 in the recurrence walk: they
// fit until the year 5.8 million, and 64-bit arithmetic is costly in code on
// the device.
static int32_t floorDiv32(int32_t a, int32_t b) {
  int32_t q = a / b;
  if ((a % b != 0) && ((a < 0) != (b < 0))) q--;
  return q;
}

// 0 = Monday .. 6 = Sunday (RFC 5545 weekday order with WKST=MO).
static int weekdayMo(int32_t days) { return ((days % 7) + 7 + 3) % 7; }

static bool isLeap(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }
static int daysInMonth(int y, int m) {
  static const uint8_t k[12] PROGMEM = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  return (m == 2 && isLeap(y)) ? 29 : pgm_read_byte(&k[m - 1]);
}

// ===========================================================================
// Working state
// ===========================================================================
namespace {

// A DATE or DATE-TIME value as written, before any zone is applied.
struct DateVal {
  int16_t y = 0;
  int8_t  mo = 0, d = 0, h = 0, mi = 0, s = 0;
  bool    dateOnly = false;
  bool    utc = false;        // trailing Z or a UTC TZID; else device-local
};

struct Cand {
  int64_t  start, end;
  int64_t  orig;              // instance start before any override (series instances)
  uint32_t uid;
  bool     allDay;
  bool     isOverride;        // came from a RECURRENCE-ID VEVENT
  char     title[ICS_TITLE_MAX];
  char     where[ICS_WHERE_MAX];
};

struct Override {
  int64_t  orig;
  uint32_t uid;
};

// RRULE, parsed.
struct Rule {
  uint8_t  freq = 0;          // 0 none, 1 daily, 2 weekly, 3 monthly, 4 yearly
  uint16_t interval = 1;
  uint32_t count = 0;         // 0 = no COUNT
  bool     hasUntil = false;
  DateVal  until;
  uint8_t  wkst = 0;          // 0 = MO
  uint8_t  nDay = 0;
  int8_t   dayOrd[16];        // 0 = every such weekday in the period
  uint8_t  dayWd[16];         // 0 = MO .. 6 = SU
  uint8_t  nMday = 0;
  int8_t   mday[16];
  uint16_t months = 0;        // bit (m-1) set: BYMONTH has m
  bool     unsupported = false;
};

struct EventScratch {
  bool     hasStart, hasEnd, hasDur, hasRid, cancelled, hasRule;
  DateVal  start, end, rid;
  int64_t  dur;
  uint32_t uid;
  uint8_t  nEx;
  int64_t  ex[ICS_EXDATES];
  char     rrule[ICS_LINE_MAX];
  char     title[ICS_TITLE_MAX];
  char     where[ICS_WHERE_MAX];
};

}  // namespace

struct IcsWork {
  // line assembly
  char     line[ICS_LINE_MAX];
  uint16_t len;
  bool     pendingLf;         // a line ended; the next byte tells if it continues
  uint8_t  bom;               // bytes of a leading UTF-8 BOM skipped so far
  bool     nameDone;          // the property name has been read
  bool     skip;              // the rest of this line is not wanted
  bool     cut;               // the line was longer than ICS_LINE_MAX
  // components
  bool     inEvent;
  uint8_t  nest;              // components open inside the VEVENT (VALARM)
  EventScratch ev;
  // result
  uint8_t  nCand;
  Cand     cand[ICS_CANDIDATES];
  uint8_t  nOv;
  Override ov[ICS_OVERRIDES];
  // context
  int64_t  now, horizon;
  IcsLocalToEpoch toLocal;
  bool     allDay;            // keep all-day events
};

// ===========================================================================
// Value parsing
// ===========================================================================
static bool digits(const char* p, int n, int& out) {
  int v = 0;
  for (int i = 0; i < n; i++) {
    if (p[i] < '0' || p[i] > '9') return false;
    v = v * 10 + (p[i] - '0');
  }
  out = v;
  return true;
}

// The second string of ieq/ieqn/param is always a name of the format, in
// flash (PSTR): on the ESP8266 a plain literal would take RAM.
static bool ieq(const char* a, const char* b) {
  for (;; a++, b++) {
    char x = *a, y = (char)pgm_read_byte(b);
    if (!x || !y) return x == y;
    if (x >= 'a' && x <= 'z') x -= 32;
    if (y >= 'a' && y <= 'z') y -= 32;
    if (x != y) return false;
  }
}

static bool ieqn(const char* a, const char* b, size_t n) {
  for (size_t i = 0; i < n; i++) {
    char x = a[i], y = (char)pgm_read_byte(b + i);
    if (x >= 'a' && x <= 'z') x -= 32;
    if (y >= 'a' && y <= 'z') y -= 32;
    if (x != y) return false;
    if (!x) return true;
  }
  return true;
}

// Finds `key` (e.g. "TZID") in a ";A=B;C=D" parameter list; copies its value
// (quotes removed) into out. False when absent.
static bool param(const char* params, const char* key, char* out, size_t cap) {
  size_t kl = 0;
  while (pgm_read_byte(key + kl)) kl++;
  const char* p = params;
  while (p && *p) {
    if (*p == ';') p++;
    if (ieqn(p, key, kl) && p[kl] == '=') {
      p += kl + 1;
      bool q = (*p == '"');
      if (q) p++;
      size_t n = 0;
      while (*p && (q ? *p != '"' : *p != ';') && n + 1 < cap) out[n++] = *p++;
      out[n] = 0;
      return true;
    }
    // next parameter (skip quoted sections)
    bool q = false;
    while (*p && (q || *p != ';')) { if (*p == '"') q = !q; p++; }
  }
  return false;
}

static bool utcZone(const char* tz) {
  return ieq(tz, PSTR("UTC")) || ieq(tz, PSTR("GMT")) || ieq(tz, PSTR("Z")) || ieq(tz, PSTR("Etc/UTC")) ||
         ieq(tz, PSTR("Etc/GMT")) || ieq(tz, PSTR("Universal")) || ieq(tz, PSTR("Zulu")) || ieq(tz, PSTR("Etc/Zulu"));
}

// "20261209", "20261209T093000", "20261209T093000Z". `params` may say
// VALUE=DATE or carry a TZID.
static bool parseDate(const char* params, const char* v, DateVal& out) {
  while (*v == ' ') v++;
  int y, mo, d;
  if (!digits(v, 4, y) || !digits(v + 4, 2, mo) || !digits(v + 6, 2, d)) return false;
  if (mo < 1 || mo > 12 || d < 1 || d > daysInMonth(y, mo)) return false;
  out = DateVal();
  out.y = (int16_t)y; out.mo = (int8_t)mo; out.d = (int8_t)d;
  if (v[8] != 'T' && v[8] != 't') {
    out.dateOnly = true;
    return true;
  }
  int h, mi, s;
  if (!digits(v + 9, 2, h) || !digits(v + 11, 2, mi) || !digits(v + 13, 2, s)) return false;
  if (h > 23 || mi > 59 || s > 60) return false;
  out.h = (int8_t)h; out.mi = (int8_t)mi; out.s = (int8_t)(s > 59 ? 59 : s);
  out.utc = (v[15] == 'Z' || v[15] == 'z');
  char tz[40];
  if (!out.utc && params && param(params, PSTR("TZID"), tz, sizeof tz) && utcZone(tz)) out.utc = true;
  return true;
}

// Wall time at day `days` + h:m:s in the value's zone.
static bool wallToEpoch(const IcsWork* w, const DateVal& zone, int32_t days,
                        int h, int mi, int s, int64_t& out) {
  if (zone.utc) {
    out = (int64_t)days * 86400 + h * 3600 + mi * 60 + s;
    return true;
  }
  int y, mo, d;
  icsCivilFromDays(days, y, mo, d);
  return w->toLocal(y, mo, d, h, mi, s, out);
}

static bool toEpoch(const IcsWork* w, const DateVal& v, int64_t& out) {
  return wallToEpoch(w, v, icsDaysFromCivil(v.y, v.mo, v.d), v.h, v.mi, v.s, out);
}

// "P1W", "PT1H30M", "-P2D", "P1DT12H". Seconds; false when malformed.
static bool parseDuration(const char* v, int64_t& out) {
  while (*v == ' ') v++;
  int sign = 1;
  if (*v == '+') v++;
  else if (*v == '-') { sign = -1; v++; }
  if (*v != 'P' && *v != 'p') return false;
  v++;
  bool timePart = false, any = false;
  int64_t total = 0;
  while (*v) {
    if (*v == 'T' || *v == 't') { timePart = true; v++; continue; }
    if (*v < '0' || *v > '9') return false;
    int64_t n = 0;
    while (*v >= '0' && *v <= '9') { n = n * 10 + (*v - '0'); if (n > 100000000) return false; v++; }
    char u = *v++;
    if (u >= 'a' && u <= 'z') u -= 32;
    if (u == 'W' && !timePart)      total += n * 604800;
    else if (u == 'D' && !timePart) total += n * 86400;
    else if (u == 'H' && timePart)  total += n * 3600;
    else if (u == 'M' && timePart)  total += n * 60;
    else if (u == 'S' && timePart)  total += n;
    else return false;
    any = true;
  }
  if (!any) return false;
  out = sign * total;
  return true;
}

static uint32_t fnv1a(const char* s) {
  uint32_t h = 2166136261u;
  for (; *s; s++) { h ^= (uint8_t)*s; h *= 16777619u; }
  return h;
}

// Unescapes TEXT in place (RFC 5545 §3.3.11).
static void unescapeText(char* s) {
  char* o = s;
  for (char* p = s; *p; p++) {
    if (*p == '\\' && p[1]) {
      p++;
      *o++ = (*p == 'n' || *p == 'N') ? ' ' : *p;   // one line on screen
    } else {
      *o++ = *p;
    }
  }
  *o = 0;
}

void icsTextToFont(char* src, char* dst, size_t cap) {
  unescapeText(src);
  utf8ToFont(src, dst, cap, (size_t)-1, true);
  // trim the spaces the cut or the source left at either end
  size_t L = strlen(dst);
  while (L && dst[L - 1] == ' ') dst[--L] = 0;
  size_t lead = 0;
  while (dst[lead] == ' ') lead++;
  if (lead) memmove(dst, dst + lead, L - lead + 1);
}

static const char kWd[] PROGMEM = "MOTUWETHFRSASU";

static int parseWeekday(const char* p) {
  for (int i = 0; i < 7; i++) if (ieqn(p, kWd + 2 * i, 2)) return i;
  return -1;
}

// Integers list "1,-1,15" into out (at most cap). False on a bad entry.
static bool parseIntList(const char* v, int lo, int hi, int8_t* out, uint8_t& n, uint8_t cap) {
  n = 0;
  while (*v) {
    char* end;
    long x = strtol(v, &end, 10);
    if (end == v || x < lo || x > hi || x == 0) return false;
    if (n < cap) out[n++] = (int8_t)x;
    v = end;
    if (*v == ',') v++;
    else if (*v) return false;
  }
  return n > 0;
}

static void parseRule(char* r, Rule& rule) {
  rule = Rule();
  char* save = r;
  while (save && *save) {
    char* part = save;
    char* semi = strchr(part, ';');
    if (semi) { *semi = 0; save = semi + 1; } else save = nullptr;
    char* eq = strchr(part, '=');
    if (!eq) continue;
    *eq = 0;
    const char* k = part;
    const char* v = eq + 1;
    if (ieq(k, PSTR("FREQ"))) {
      if (ieq(v, PSTR("DAILY"))) rule.freq = 1;
      else if (ieq(v, PSTR("WEEKLY"))) rule.freq = 2;
      else if (ieq(v, PSTR("MONTHLY"))) rule.freq = 3;
      else if (ieq(v, PSTR("YEARLY"))) rule.freq = 4;
      else rule.unsupported = true;                 // SECONDLY..HOURLY
    } else if (ieq(k, PSTR("INTERVAL"))) {
      long n = strtol(v, nullptr, 10);
      if (n < 1 || n > 1000) rule.unsupported = true; else rule.interval = (uint16_t)n;
    } else if (ieq(k, PSTR("COUNT"))) {
      long n = strtol(v, nullptr, 10);
      if (n < 1) rule.unsupported = true; else rule.count = (uint32_t)n;
    } else if (ieq(k, PSTR("UNTIL"))) {
      if (parseDate(nullptr, v, rule.until)) rule.hasUntil = true;
      else rule.unsupported = true;
    } else if (ieq(k, PSTR("WKST"))) {
      int wd = parseWeekday(v);
      if (wd < 0) rule.unsupported = true; else rule.wkst = (uint8_t)wd;
    } else if (ieq(k, PSTR("BYDAY"))) {
      rule.nDay = 0;
      const char* p = v;
      while (*p) {
        char* end;
        long ord = strtol(p, &end, 10);
        // Ordinals count in a month here (MONTHLY, or YEARLY with BYMONTH: the
        // only scopes kept below), where a weekday comes at most 5 times.
        if (end != p && (ord == 0 || ord < -5 || ord > 5)) { rule.unsupported = true; break; }
        int wd = parseWeekday(end);
        if (wd < 0) { rule.unsupported = true; break; }
        if (rule.nDay < 16) { rule.dayOrd[rule.nDay] = (int8_t)ord; rule.dayWd[rule.nDay] = (uint8_t)wd; rule.nDay++; }
        p = end + 2;
        if (*p == ',') p++;
        else if (*p) { rule.unsupported = true; break; }
      }
    } else if (ieq(k, PSTR("BYMONTHDAY"))) {
      if (!parseIntList(v, -31, 31, rule.mday, rule.nMday, 16)) rule.unsupported = true;
    } else if (ieq(k, PSTR("BYMONTH"))) {
      int8_t ms[12]; uint8_t n;
      if (!parseIntList(v, 1, 12, ms, n, 12)) rule.unsupported = true;
      else for (uint8_t i = 0; i < n; i++) rule.months |= (uint16_t)(1u << (ms[i] - 1));
    } else {
      rule.unsupported = true;   // BYSETPOS, BYWEEKNO, BYYEARDAY, BYHOUR, BYMINUTE, BYSECOND, RSCALE...
    }
  }
  if (!rule.freq) rule.unsupported = true;
  // Combinations outside the supported set.
  bool ordinal = false;
  for (uint8_t i = 0; i < rule.nDay; i++) if (rule.dayOrd[i]) ordinal = true;
  if (rule.freq == 1 && (rule.nMday || ordinal)) rule.unsupported = true;
  if (rule.freq == 2 && (rule.nMday || ordinal)) rule.unsupported = true;
  if (rule.freq == 3 && rule.nMday && rule.nDay) rule.unsupported = true;
  if (rule.freq == 4 && rule.nDay && !rule.months) rule.unsupported = true;
  if (rule.freq == 4 && rule.nDay && rule.nMday) rule.unsupported = true;
}

// ===========================================================================
// Candidates
// ===========================================================================
static void offer(IcsWork* w, int64_t start, int64_t end, int64_t orig, bool isOverride) {
  const EventScratch& e = w->ev;
  if (end <= start) end = start + 1;           // zero-length: shown until it starts
  if (end <= w->now || start >= w->horizon) return;
  if (e.start.dateOnly && !w->allDay) return;
  uint8_t pos = w->nCand;
  while (pos > 0 && w->cand[pos - 1].start > start) pos--;
  if (pos >= ICS_CANDIDATES) return;           // later than everything kept
  uint8_t last = w->nCand < ICS_CANDIDATES ? w->nCand : ICS_CANDIDATES - 1;
  memmove(&w->cand[pos + 1], &w->cand[pos], (last - pos) * sizeof(Cand));
  Cand& c = w->cand[pos];
  c.start = start; c.end = end; c.orig = orig; c.uid = e.uid;
  c.allDay = e.start.dateOnly; c.isOverride = isOverride;
  memcpy(c.title, e.title, sizeof c.title);
  memcpy(c.where, e.where, sizeof c.where);
  if (w->nCand < ICS_CANDIDATES) w->nCand++;
}

static bool excluded(const IcsWork* w, int64_t t) {
  for (uint8_t i = 0; i < w->ev.nEx; i++) if (w->ev.ex[i] == t) return true;
  return false;
}

// Days of one period, ascending, into out (at most cap). `p` periods of
// `interval` after the first.
static uint8_t periodDays(const Rule& r, const DateVal& ds, int32_t startDay, int32_t p,
                          int32_t* out, uint8_t cap) {
  uint8_t n = 0;
  auto add = [&](int32_t d) {
    if (n < cap) out[n++] = d;
  };
  auto monthOk = [&](int m) { return !r.months || (r.months & (1u << (m - 1))); };
  // Days of month (y, m) the rule picks with its BYMONTHDAY / BYDAY / default.
  auto monthDays = [&](int y, int m) {
    int dim = daysInMonth(y, m);
    int32_t first = icsDaysFromCivil(y, m, 1);
    if (r.nMday) {
      for (uint8_t i = 0; i < r.nMday; i++) {
        int d = r.mday[i] > 0 ? r.mday[i] : dim + r.mday[i] + 1;
        if (d >= 1 && d <= dim) add(first + d - 1);
      }
    } else if (r.nDay) {
      const int wdFirst = weekdayMo(first);
      for (uint8_t i = 0; i < r.nDay; i++) {
        int off = (r.dayWd[i] - wdFirst + 7) % 7;   // first such weekday
        int cnt = (dim - 1 - off) / 7 + 1;
        int ord = r.dayOrd[i];
        if (ord == 0) {
          for (int k = 0; k < cnt; k++) add(first + off + 7 * k);
        } else {
          int k = ord > 0 ? ord - 1 : cnt + ord;
          if (k >= 0 && k < cnt) add(first + off + 7 * k);
        }
      }
    } else if (ds.d <= dim) {
      add(first + ds.d - 1);
    }
  };

  if (r.freq == 1) {                                   // DAILY
    int32_t d = startDay + p * r.interval;
    int y, m, dd;
    icsCivilFromDays(d, y, m, dd);
    if (!monthOk(m)) return 0;
    if (r.nDay) {
      bool ok = false;
      for (uint8_t i = 0; i < r.nDay; i++) if (r.dayWd[i] == weekdayMo(d)) ok = true;
      if (!ok) return 0;
    }
    add(d);
  } else if (r.freq == 2) {                            // WEEKLY
    int32_t w0 = startDay - ((weekdayMo(startDay) - r.wkst + 7) % 7);
    int32_t ws = w0 + 7 * (int32_t)r.interval * p;
    if (r.nDay) {
      for (uint8_t i = 0; i < r.nDay; i++) add(ws + (r.dayWd[i] - r.wkst + 7) % 7);
    } else {
      add(ws + (weekdayMo(startDay) - r.wkst + 7) % 7);
    }
    if (r.months) {
      uint8_t k = 0;
      for (uint8_t i = 0; i < n; i++) {
        int y, m, dd;
        icsCivilFromDays(out[i], y, m, dd);
        if (monthOk(m)) out[k++] = out[i];
      }
      n = k;
    }
  } else if (r.freq == 3) {                            // MONTHLY
    int32_t mi = (int32_t)ds.y * 12 + (ds.mo - 1) + p * r.interval;
    int y = floorDiv32(mi, 12), m = mi - y * 12 + 1;
    if (!monthOk(m)) return 0;
    monthDays(y, m);
  } else if (r.freq == 4) {                            // YEARLY
    int y = ds.y + (int)(p * r.interval);
    if (r.months) {
      for (int m = 1; m <= 12; m++) if (r.months & (1u << (m - 1))) monthDays(y, m);
    } else if (r.nMday) {
      monthDays(y, ds.mo);
    } else if (ds.d <= daysInMonth(y, ds.mo)) {
      add(icsDaysFromCivil(y, ds.mo, ds.d));          // Feb 29: leap years only
    }
  }
  // ascending, no duplicates (BYDAY lists may be in any order)
  for (uint8_t i = 1; i < n; i++)
    for (uint8_t j = i; j > 0 && out[j - 1] > out[j]; j--) { int32_t t = out[j]; out[j] = out[j - 1]; out[j - 1] = t; }
  uint8_t k = 0;
  for (uint8_t i = 0; i < n; i++) if (!k || out[k - 1] != out[i]) out[k++] = out[i];
  return k;
}

// The first period worth looking at when the rule has no COUNT: the one
// holding `day`, or 0.
static int32_t firstPeriod(const Rule& r, const DateVal& ds, int32_t startDay, int32_t day) {
  int32_t p = 0;
  if (r.freq == 1) {
    p = floorDiv32(day - startDay, r.interval);
  } else if (r.freq == 2) {
    int32_t w0 = startDay - ((weekdayMo(startDay) - r.wkst + 7) % 7);
    p = floorDiv32(day - w0, 7 * (int32_t)r.interval);
  } else if (r.freq == 3) {
    int y, m, d;
    icsCivilFromDays(day, y, m, d);
    p = floorDiv32((y * 12 + m - 1) - (ds.y * 12 + ds.mo - 1), r.interval);
  } else if (r.freq == 4) {
    int y, m, d;
    icsCivilFromDays(day, y, m, d);
    p = floorDiv32(y - ds.y, r.interval);
  }
  return p < 0 ? 0 : p;
}

#define ICS_DAYS_PER_PERIOD 40   // instances of one period kept (a month has at most 31)
#define ICS_MAX_PERIODS 3000   // bounds the walk of one rule (sparse BYMONTH, COUNT from far back)

// Offers the next instances of the event's series (at most ICS_PER_SERIES).
// False when the rule is outside the supported set.
static bool expand(IcsWork* w, int64_t dur) {
  EventScratch& e = w->ev;
  Rule r;
  parseRule(e.rrule, r);
  if (r.unsupported) return false;
  const DateVal& ds = e.start;
  const int32_t startDay = icsDaysFromCivil(ds.y, ds.mo, ds.d);

  int64_t until = 0;
  bool hasUntil = r.hasUntil;
  if (hasUntil) {
    DateVal u = r.until;
    if (u.dateOnly) {           // a DATE UNTIL includes that whole day
      u.h = 23; u.mi = 59; u.s = 59; u.dateOnly = false; u.utc = ds.utc;
    }
    if (!toEpoch(w, u, until)) return true;
    if (until < w->now - dur) return true;   // the series is over
  }

  // Instances before `skipBefore` (a day) cannot be running now: they are
  // only counted, never converted (mktime is the costly part on the device).
  // (a DURATION of centuries clamps here rather than overflow the int32).
  int64_t sb = floorDiv(w->now - (dur > 0 ? dur : 0), 86400) - 2;
  const int32_t skipBefore = sb < -100000000 ? -100000000 : (int32_t)sb;
  const int32_t horizonDay = (int32_t)floorDiv(w->horizon, 86400) + 2;
  int32_t p = firstPeriod(r, ds, startDay, skipBefore);
  uint32_t seen = 0;
  if (r.count) {
    // A COUNT counts from the first instance. A plain DAILY or WEEKLY rule
    // has exactly one per period, so the periods jumped over are counted;
    // any other is walked from its start.
    if (r.freq <= 2 && !r.nDay && !r.months) {
      if ((uint32_t)p > r.count) p = (int32_t)r.count;
      seen = (uint32_t)p;
    } else {
      p = 0;
    }
  }
  uint8_t produced = 0;
  int32_t days[ICS_DAYS_PER_PERIOD];   // day numbers: int32 until the year 5.8 million
  for (uint32_t it = 0; it < ICS_MAX_PERIODS; it++, p++) {
    if ((it & 255) == 255) ICS_YIELD();
    uint8_t n = periodDays(r, ds, startDay, p, days, ICS_DAYS_PER_PERIOD);
    for (uint8_t i = 0; i < n; i++) {
      int32_t d = days[i];
      if (d < startDay) continue;
      if (r.count && ++seen > r.count) return true;
      if (d > horizonDay) return true;
      if (d < skipBefore) continue;
      int64_t t;
      if (!wallToEpoch(w, ds, d, ds.h, ds.mi, ds.s, t)) continue;
      if (hasUntil && t > until) return true;
      if (t >= w->horizon) return true;
      if (excluded(w, t)) continue;
      if (t + (dur > 0 ? dur : 1) <= w->now) continue;
      offer(w, t, t + dur, t, false);
      if (++produced >= ICS_PER_SERIES) return true;
    }
  }
  return true;
}

uint8_t icsMainEvent(const IcsEvent* ev, uint8_t n, int64_t now) {
  int64_t longEnd = 0;
  for (uint8_t i = 0; i < n; i++) {
    const bool isLong = ev[i].start <= now && (ev[i].allDay || ev[i].end - ev[i].start >= ICS_LONG_SEC);
    if (!isLong) return ev[i].start < longEnd ? i : 0;
    if (ev[i].end > longEnd) longEnd = ev[i].end;
  }
  return 0;
}

// ===========================================================================
// IcsParser
// ===========================================================================
bool IcsParser::begin(int64_t now, int64_t horizon, IcsLocalToEpoch localToEpoch, bool allDay) {
  end();
  void* mem = malloc(sizeof(IcsWork));
  if (!mem) return false;
  memset(mem, 0, sizeof(IcsWork));
  w_ = new (mem) IcsWork();
  w_->now = now;
  w_->horizon = horizon;
  w_->toLocal = localToEpoch;
  w_->allDay = allDay;
  stats_ = IcsStats();
  return true;
}

void IcsParser::end() {
  if (!w_) return;
  w_->~IcsWork();
  free(w_);
  w_ = nullptr;
}

void IcsParser::feed(const char* data, size_t len) {
  if (!w_) return;
  for (size_t i = 0; i < len; i++, stats_.bytes++) {
    // A UTF-8 byte order mark before BEGIN:VCALENDAR (some exports): skipped.
    const uint8_t c = (uint8_t)data[i];
    if (stats_.bytes < 3 && stats_.bytes == w_->bom && c == (uint8_t)"\xEF\xBB\xBF"[stats_.bytes]) {
      w_->bom++;
      continue;
    }
    putChar(data[i]);
  }
}

// Properties read inside a VEVENT; anything else is skipped as it streams.
static bool wanted(const char* n, size_t len, bool inEvent) {
  // In flash, '|' after each name; outside an event only the first two.
  static const char kNames[] PROGMEM =
    "BEGIN|END|DTSTART|DTEND|DURATION|SUMMARY|LOCATION|STATUS|UID|RRULE|EXDATE|RECURRENCE-ID|";
  size_t left = inEvent ? 12 : 2;
  const char* k = kNames;
  while (left--) {
    size_t kl = 0;
    while (pgm_read_byte(k + kl) != '|') kl++;
    if (kl == len && ieqn(n, k, len)) return true;
    k += kl + 1;
  }
  return false;
}

void IcsParser::putChar(char c) {
  IcsWork* w = w_;
  if (c == '\r') return;
  if (c == '\n') {
    if (w->pendingLf) dispatchLine();   // an empty line in between
    w->pendingLf = true;
    return;
  }
  if (w->pendingLf) {
    w->pendingLf = false;
    if (c == ' ' || c == '\t') return;  // folded: the logical line goes on
    dispatchLine();
  }
  if (w->skip) return;
  if (!w->nameDone && (c == ';' || c == ':')) {
    w->nameDone = true;
    if (!wanted(w->line, w->len, w->inEvent && w->nest == 0)) { w->skip = true; return; }
  } else if (!w->nameDone && w->len >= 16) {
    w->skip = true;                     // no property we read has a name this long
    return;
  }
  if (w->len < ICS_LINE_MAX - 1) w->line[w->len++] = c;
  else w->cut = true;
}

void IcsParser::dispatchLine() {
  IcsWork* w = w_;
  if (w->cut) stats_.linesCut++;
  if (!w->skip && w->nameDone && w->len) {
    w->line[w->len] = 0;
    char* p = w->line;
    char* name = p;
    while (*p && *p != ';' && *p != ':') p++;
    char* params = p;           // ";A=B;C=D:" up to the unquoted ':'
    bool q = false;
    while (*p && (q || *p != ':')) { if (*p == '"') q = !q; p++; }
    if (*p == ':') {
      char sep = *params;
      *p = 0;                   // ends params
      char* value = p + 1;
      if (sep == ';') { *params = 0; handleProperty(name, params + 1, value); }
      else { *params = 0; handleProperty(name, "", value); }
    }
  }
  w->len = 0;
  w->nameDone = false;
  w->skip = false;
  w->cut = false;
}

void IcsParser::beginEvent() {
  IcsWork* w = w_;
  w->inEvent = true;
  w->nest = 0;
  w->ev = EventScratch();
}

void IcsParser::handleProperty(const char* name, const char* params, char* value) {
  IcsWork* w = w_;
  EventScratch& e = w->ev;
  if (ieq(name, PSTR("BEGIN"))) {
    if (ieq(value, PSTR("VCALENDAR"))) stats_.sawCalendar = true;
    else if (ieq(value, PSTR("VEVENT")) && !w->inEvent) beginEvent();
    else if (w->inEvent) w->nest++;
    return;
  }
  if (ieq(name, PSTR("END"))) {
    if (!w->inEvent) { if (ieq(value, PSTR("VCALENDAR"))) stats_.sawEnd = true; return; }
    if (w->nest) { w->nest--; return; }
    if (ieq(value, PSTR("VEVENT"))) endEvent();
    return;
  }
  if (!w->inEvent || w->nest) return;

  if (ieq(name, PSTR("DTSTART"))) {
    e.hasStart = parseDate(params, value, e.start);
  } else if (ieq(name, PSTR("DTEND"))) {
    e.hasEnd = parseDate(params, value, e.end);
  } else if (ieq(name, PSTR("DURATION"))) {
    e.hasDur = parseDuration(value, e.dur);
  } else if (ieq(name, PSTR("SUMMARY"))) {
    icsTextToFont(value, e.title, sizeof e.title);
  } else if (ieq(name, PSTR("LOCATION"))) {
    icsTextToFont(value, e.where, sizeof e.where);
  } else if (ieq(name, PSTR("STATUS"))) {
    e.cancelled = ieq(value, PSTR("CANCELLED"));
  } else if (ieq(name, PSTR("UID"))) {
    e.uid = fnv1a(value);
  } else if (ieq(name, PSTR("RRULE"))) {
    strncpy(e.rrule, value, sizeof e.rrule - 1);
    e.rrule[sizeof e.rrule - 1] = 0;
    e.hasRule = true;
  } else if (ieq(name, PSTR("RECURRENCE-ID"))) {
    e.hasRid = parseDate(params, value, e.rid);
  } else if (ieq(name, PSTR("EXDATE"))) {
    // One or more values, comma separated, all in the parameters' zone.
    char* v = value;
    while (v && *v) {
      char* comma = strchr(v, ',');
      if (comma) *comma = 0;
      DateVal d;
      int64_t t;
      // The instance compares in the start's form: a DATE EXDATE on a timed
      // series names the day, at the series' time of day.
      if (parseDate(params, v, d)) {
        if (d.dateOnly && e.hasStart && !e.start.dateOnly) {
          d.dateOnly = false; d.utc = e.start.utc;
          d.h = e.start.h; d.mi = e.start.mi; d.s = e.start.s;
        }
        if (toEpoch(w, d, t) && e.nEx < ICS_EXDATES) e.ex[e.nEx++] = t;
      }
      v = comma ? comma + 1 : nullptr;
    }
  }
}

void IcsParser::endEvent() {
  IcsWork* w = w_;
  EventScratch& e = w->ev;
  w->inEvent = false;
  stats_.events++;
  if (!e.hasStart) return;

  int64_t start;
  if (!toEpoch(w, e.start, start)) return;
  int64_t dur = 0;
  if (e.hasEnd) {
    int64_t endT;
    if (e.start.dateOnly && e.end.dateOnly) {
      // whole days, whatever DST does in between
      dur = (int64_t)(icsDaysFromCivil(e.end.y, e.end.mo, e.end.d) -
                      icsDaysFromCivil(e.start.y, e.start.mo, e.start.d)) * 86400;
    } else if (toEpoch(w, e.end, endT)) {
      dur = endT - start;
    }
  } else if (e.hasDur) {
    dur = e.dur;
  } else if (e.start.dateOnly) {
    dur = 86400;
  }
  if (dur < 0) dur = 0;
  if (e.start.dateOnly && dur == 0) dur = 86400;

  if (e.hasRid) {
    int64_t orig;
    if (toEpoch(w, e.rid, orig)) {
      if (w->nOv < ICS_OVERRIDES) w->ov[w->nOv++] = Override{orig, e.uid};
      else stats_.overridesLost++;
    }
    if (!e.cancelled) offer(w, start, start + dur, start, true);
    return;
  }
  if (e.cancelled) return;
  if (e.hasRule) {
    stats_.recurring++;
    if (!expand(w, dur)) {
      stats_.unsupported++;
      if (!excluded(w, start)) offer(w, start, start + dur, start, false);
    }
    return;
  }
  offer(w, start, start + dur, start, false);
}

uint8_t IcsParser::finish(IcsEvent* out, uint8_t max) {
  if (!w_) return 0;
  IcsWork* w = w_;
  if (w->pendingLf || w->len) { w->pendingLf = false; dispatchLine(); }
  uint8_t n = 0;
  for (uint8_t i = 0; i < w->nCand && n < max; i++) {
    const Cand& c = w->cand[i];
    if (!c.isOverride) {
      bool replaced = false;
      for (uint8_t k = 0; k < w->nOv; k++)
        if (w->ov[k].uid == c.uid && w->ov[k].orig == c.orig) { replaced = true; break; }
      if (replaced) continue;
    }
    IcsEvent& o = out[n++];
    o.start = c.start;
    o.end = c.end;
    o.allDay = c.allDay;
    memcpy(o.title, c.title, sizeof o.title);
    memcpy(o.where, c.where, sizeof o.where);
  }
  return n;
}
