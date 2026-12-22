// CalMode.cpp — see CalMode.h.
#include "config.h"
#if WITH_CALENDAR
#include "CalMode.h"
#include "CalClient.h"
#include "CalRtl.h"
#include "CalText.h"
#include "Clock.h"
#include "Gfx.h"
#include "Utf8Font.h"
#include "features/theme/Languages.h"
#include <Arduino_GFX_Library.h>
#include <time.h>
#include <new>

CalMode g_calMode;

// ---- layout ----------------------------------------------------------------
// 240x240. Header (date, clock); a card for the next event (a coloured edge,
// the "when" in a pill, the title large, time and place after an icon, a
// progress bar while it runs); the two after it as a list, the time in a
// column on the left, the title on two lines. Messages are centred under a
// calendar icon.
#define CAL_ARROW    0x1A        // '→' in the font

#define CARD_X   6
#define CARD_Y   30
#define CARD_W   228
#define CARD_H   128
#define IN_X     20              // text inside the card
#define IN_W     206
#define ICON_W   18              // an icon before the range and the place
#define ROW_X    6               // list: time column, six characters
#define ROW_TX   82              // list: title column
#define ROW_TW   156

enum Region : uint8_t {
  R_CARD = 0,                    // the card itself: painted before what is in it
  R_DATE, R_CLOCK, R_STATUS,
  R_PILL, R_TITLE1, R_TITLE2, R_RANGE, R_WHERE, R_PROGRESS,
  R_ROW1_TIME, R_ROW1_DAY, R_ROW1_TITLE, R_ROW1_TITLE2, R_ROW_SEP,
  R_ROW2_TIME, R_ROW2_DAY, R_ROW2_TITLE, R_ROW2_TITLE2,
  R_ICON, R_MSG1, R_MSG2, R_MSG3,
  R_COUNT
};

// How a region is drawn.
enum Kind : uint8_t { K_TEXT = 0, K_CARD, K_PILL, K_BAR, K_DOT, K_ICON };
enum Icon : uint8_t { I_NONE = 0, I_CLOCK, I_PIN, I_DAYS };

struct RegionDef { uint8_t x, y, w, h, kind; };
static const RegionDef kRegions[R_COUNT] PROGMEM = {
  {CARD_X, CARD_Y, CARD_W, CARD_H, K_CARD},
  {10, 8, 140, 16, K_TEXT},               // R_DATE      size 2, grey
  {170, 8, 60, 16, K_TEXT},               // R_CLOCK     size 2, right aligned
  {152, 10, 12, 12, K_DOT},               // R_STATUS    red dot: the last fetch failed
  {IN_X, 37, IN_W, 22, K_PILL},           // R_PILL      "in 25 min", dark on colour
  {IN_X, 64, IN_W, 24, K_TEXT},           // R_TITLE1    size 3 (or 2)
  {IN_X, 90, IN_W, 24, K_TEXT},           // R_TITLE2
  {IN_X, 117, IN_W, 16, K_TEXT},          // R_RANGE     size 2, after an icon
  {IN_X, 136, IN_W, 16, K_TEXT},          // R_WHERE     size 2, grey, after a pin
  {IN_X, 153, IN_W, 3, K_BAR},            // R_PROGRESS  while it runs
  {ROW_X, 164, 72, 16, K_TEXT},           // R_ROW1_TIME size 2, colour, 6 chars
  {ROW_X, 184, 72, 8, K_TEXT},            // R_ROW1_DAY  size 1, grey
  {ROW_TX, 164, ROW_TW, 16, K_TEXT},      // R_ROW1_TITLE size 2
  {ROW_TX, 182, ROW_TW, 16, K_TEXT},      // R_ROW1_TITLE2 the title's second line
  {10, 202, 224, 1, K_BAR},               // R_ROW_SEP   a line between the rows
  {ROW_X, 205, 72, 16, K_TEXT},           // R_ROW2_TIME
  {ROW_X, 225, 72, 8, K_TEXT},            // R_ROW2_DAY
  {ROW_TX, 205, ROW_TW, 16, K_TEXT},      // R_ROW2_TITLE
  {ROW_TX, 223, ROW_TW, 16, K_TEXT},      // R_ROW2_TITLE2
  {96, 56, 48, 48, K_ICON},               // R_ICON      a calendar, above a message
  {6, 120, 228, 16, K_TEXT},              // R_MSG1      size 2, centred
  {6, 142, 228, 16, K_TEXT},              // R_MSG2
  {0, 168, 240, 8, K_TEXT},               // R_MSG3      size 1, grey (the reason)
};

struct Text {
  char     s[40];
  uint8_t  size;
  uint8_t  align;             // 0 left, 1 centre, 2 right
  uint8_t  icon;              // Icon, drawn before the text
  uint16_t color565;          // untinted
  uint16_t bg;                // what the region is cleared to
};

// What is on the panel, region by region: on the heap while the screen is in
// use (freeForRequest gives it back; the next render repaints all).
static Text*    g_shown = nullptr;
static bool     g_primed = false;     // the background is painted
static uint32_t g_lastBuildMs = 0;

#define COL_TEXT   0xFFFF
#define COL_GREY   0xA514        // #A0A0A0
#define COL_DIM    0x6B4D        // #686868
#define COL_CARD   0x2104        // #202020
#define COL_TRACK  0x4208        // #404040
#define COL_ACCENT 0xFCE1        // amber: upcoming
#define COL_NOW    0x362B        // green: running now
#define COL_ERR    0xF800

// ---- text helpers ------------------------------------------------------------
static void word(const Settings& s, uint8_t w, char* out, size_t cap) {
  calWord(smalltv::languageFromCode(s.clock.lang.c_str()), w, out, cap);
}

static void cat(char* dst, size_t cap, const char* src) {
  size_t n = strlen(dst);
  while (*src && n + 1 < cap) dst[n++] = *src++;
  dst[n] = 0;
}

static void hhmm(const struct tm& t, char* out, size_t cap) {
  snprintf_P(out, cap, PSTR("%02d:%02d"), t.tm_hour, t.tm_min);
}

static int32_t localDay(const struct tm& t) {
  return icsDaysFromCivil(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday);
}

static void localTm(int64_t t, struct tm& out) {
  time_t tt = (time_t)t;
  localtime_r(&tt, &out);
}

// "Thu 11 Dec"
static void dateLabel(const Settings& s, const struct tm& t, char* out, size_t cap) {
  char d[12], m[12];
  word(s, CW_DAY0 + t.tm_wday, d, sizeof d);
  word(s, CW_MON0 + t.tm_mon, m, sizeof m);
  snprintf_P(out, cap, PSTR("%s %d %s"), d, t.tm_mday, m);
}

// "Today", "Tomorrow" or "Thu 11 Dec"
static void dayLabel(const Settings& s, const struct tm& t, int32_t today, char* out, size_t cap) {
  int32_t d = localDay(t);
  if (d == today) word(s, CW_TODAY, out, cap);
  else if (d == today + 1) word(s, CW_TOMORROW, out, cap);
  else dateLabel(s, t, out, cap);
}

// Cuts `s` to what fits in `maxW` px at `size`, ending in ".." when cut.
static void fitLine(char* s, uint8_t size, int maxW) {
  size_t n = strlen(s);
  const int cw = GFX_FONT_W * size;
  size_t fit = (size_t)(maxW / cw);
  if (n <= fit) return;
  if (fit < 3) { s[fit] = 0; return; }
  s[fit - 2] = '.'; s[fit - 1] = '.'; s[fit] = 0;
}

// Splits `src` over two lines of `perLine` chars at a space when it can.
// False when it needs more than two lines (the second is then cut).
static bool wrap2(const char* src, size_t perLine, char* l1, char* l2, size_t cap) {
  size_t n = strlen(src);
  l1[0] = l2[0] = 0;
  if (n <= perLine) { strncpy(l1, src, cap - 1); l1[cap - 1] = 0; return true; }
  size_t cut = perLine;
  while (cut > 0 && src[cut] != ' ') cut--;
  if (cut == 0) cut = perLine;                       // one long word: hard cut
  size_t a = cut < cap - 1 ? cut : cap - 1;
  memcpy(l1, src, a); l1[a] = 0;
  const char* rest = src + cut;
  while (*rest == ' ') rest++;
  strncpy(l2, rest, cap - 1); l2[cap - 1] = 0;
  return strlen(l2) <= perLine;
}

// ---- regions ---------------------------------------------------------------
static RegionDef region(uint8_t r) {
  RegionDef d;
  memcpy_P(&d, &kRegions[r], sizeof d);
  return d;
}

// Text cut to the region's width (less the icon), `size` 1..3.
static void setText(Text* next, Region r, const char* s, uint8_t size, uint16_t color,
                    uint8_t align = 0, uint8_t icon = I_NONE) {
  Text& t = next[r];
  strncpy(t.s, s, sizeof t.s - 1);
  t.s[sizeof t.s - 1] = 0;
  RegionDef d = region(r);
  int w = d.w - (icon ? ICON_W : 0);
  if (d.kind == K_PILL) w -= 12;
  fitLine(t.s, size, w);
  t.size = size; t.color565 = color; t.align = align; t.icon = icon;
}

// A text of the event: a right-to-left one starts at the right edge. `rtl` is
// the direction of the whole text, which both lines of a title share.
static void setEventText(Text* next, Region r, const char* s, uint8_t size, uint16_t color,
                         bool rtl, uint8_t icon = I_NONE) {
  setText(next, r, s, size, color, rtl ? 2 : 0, icon);
  calVisual(next[r].s, rtl);
}

static void clearRegion(uint8_t r, uint16_t bg) {
  RegionDef d = region(r);
  gfxDev()->fillRect(d.x, d.y, d.w, d.h, gfxTint(bg));
}

static bool overlap(uint8_t a, uint8_t b) {
  RegionDef p = region(a), q = region(b);
  return p.x < q.x + q.w && q.x < p.x + p.w && p.y < q.y + q.h && q.y < p.y + p.h;
}

// The small icons, in a 14x14 box at (x, y).
static void drawIcon(Arduino_GFX* g, uint8_t icon, int x, int y, uint16_t c, uint16_t bg) {
  if (icon == I_CLOCK) {
    g->drawCircle(x + 7, y + 7, 6, c);
    g->drawCircle(x + 7, y + 7, 5, c);
    g->drawFastVLine(x + 7, y + 3, 5, c);
    g->drawFastHLine(x + 7, y + 7, 4, c);
  } else if (icon == I_PIN) {
    g->fillCircle(x + 7, y + 5, 5, c);
    g->fillTriangle(x + 3, y + 8, x + 11, y + 8, x + 7, y + 14, c);
    g->fillCircle(x + 7, y + 5, 2, bg);
  } else if (icon == I_DAYS) {
    g->drawRect(x + 1, y + 2, 12, 12, c);
    g->fillRect(x + 1, y + 2, 12, 4, c);
    g->fillRect(x + 4, y + 8, 2, 2, c);
    g->fillRect(x + 8, y + 8, 2, 2, c);
  }
}

// Text at (x, y), the Hebrew letters from our own glyphs.
static void drawText(Arduino_GFX* g, const char* s, int x, int y, uint8_t size, uint16_t c) {
  g->setTextSize(size);
  g->setTextColor(c);
  for (; *s; s++, x += GFX_FONT_W * size) {
    const uint8_t b = (uint8_t)*s;
    if (b < UTF8_HEBREW_FIRST || b >= UTF8_HEBREW_FIRST + UTF8_HEBREW_COUNT) {
      g->setCursor(x, y);
      g->write(b);
      continue;
    }
    for (uint8_t col = 0; col < 5; col++) {
      const uint8_t bits = calHebrewCol(b, col);
      for (uint8_t r = 0; r < 8; ) {
        if (!(bits & (1 << r))) { r++; continue; }
        uint8_t e = r;
        while (e < 8 && (bits & (1 << e))) e++;
        g->fillRect(x + col * size, y + r * size, size, (e - r) * size, c);
        r = e;
      }
    }
  }
}

// Draws a region already cleared to its background.
static void paint(uint8_t r, const Text& t) {
  Arduino_GFX* g = gfxDev();
  RegionDef d = region(r);
  if (!t.s[0]) return;
  uint16_t c = gfxTint(t.color565);
  switch (d.kind) {
    case K_CARD:
      // the colour as a left edge, the card over the rest of it
      g->fillRoundRect(d.x, d.y, d.w, d.h, 10, c);
      g->fillRoundRect(d.x + 5, d.y, d.w - 5, d.h, 10, gfxTint(COL_CARD));
      g->fillRect(d.x + 5, d.y, 10, d.h, gfxTint(COL_CARD));
      return;
    case K_DOT:
      g->fillCircle(d.x + 6, d.y + 6, 4, c);
      return;
    case K_BAR: {
      int pct = atoi(t.s);
      g->fillRoundRect(d.x, d.y, d.w, d.h, 1, gfxTint(COL_TRACK));
      g->fillRoundRect(d.x, d.y, d.w * pct / 100 > 2 ? d.w * pct / 100 : 2, d.h, 1, c);
      return;
    }
    case K_ICON: {
      // a calendar page: two rings, the header band, a few days
      const int x = d.x + 4, y = d.y + 6, w = 40, h = 38;
      g->fillRoundRect(x, y, w, h, 6, c);
      g->fillRoundRect(x + 3, y + 12, w - 6, h - 15, 3, gfxTint(t.bg));
      g->fillRect(x + 9, y - 5, 4, 10, c);
      g->fillRect(x + w - 13, y - 5, 4, 10, c);
      for (int i = 0; i < 3; i++)
        for (int j = 0; j < 2; j++) g->fillRect(x + 8 + i * 10, y + 18 + j * 9, 5, 5, c);
      return;
    }
    default: break;
  }
  int x = d.x, ty = d.y;
  int w = gfxTextW(t.s, t.size);
  if (d.kind == K_PILL) {
    // dark text on a rounded block of the colour, as wide as the text
    g->fillRoundRect(d.x, d.y, w + 12, d.h, d.h / 2, c);
    x += 6;
    ty += (d.h - 8 * t.size) / 2;
    c = gfxTint(COL_CARD);
  } else {
    // the icon on the side the text starts from
    const int iconW = t.icon ? ICON_W : 0;
    if (t.icon) drawIcon(g, t.icon, t.align == 2 ? d.x + d.w - 14 : x, d.y + 1, gfxTint(COL_GREY), gfxTint(t.bg));
    if (t.align == 1) x = d.x + (d.w - w) / 2;
    else if (t.align == 2) x = d.x + d.w - iconW - w;
    else x += iconW;
  }
  drawText(g, t.s, x, ty, t.size, c);
}

static bool sameText(const Text& a, const Text& b) {
  return a.size == b.size && a.color565 == b.color565 && a.align == b.align && a.icon == b.icon &&
         a.bg == b.bg && !strcmp(a.s, b.s);
}

// ---- building the screen --------------------------------------------------
// The message, centred under the calendar icon, wrapped over two lines of
// 18 characters; the reason below in small.
static void buildMessage(Text* next, const char* msg, const char* reason, uint16_t iconColor) {
  char l1[40], l2[40];
  wrap2(msg, 228 / (GFX_FONT_W * 2), l1, l2, sizeof l1);
  setText(next, R_ICON, "1", 1, iconColor);
  setText(next, R_MSG1, l1, 2, COL_TEXT, 1);
  setText(next, R_MSG2, l2, 2, COL_TEXT, 1);
  setText(next, R_MSG3, reason, 1, COL_GREY, 1);
}

// The pill: "in 25 min", "in 2 h 15", "Now → 14:30", "Tomorrow 09:00".
static uint16_t buildPill(const Settings& s, const IcsEvent& e, int64_t now, int32_t today, Text* next) {
  char out[40] = "", w[24];
  struct tm st, en;
  localTm(e.start, st);
  localTm(e.end, en);
  uint16_t color = COL_ACCENT;
  if (e.start <= now) {
    color = COL_NOW;
    if (e.allDay) word(s, CW_TODAY, out, sizeof out);
    else {
      word(s, CW_NOW, out, sizeof out);
      const char arrow[4] = {' ', (char)CAL_ARROW, ' ', 0};
      cat(out, sizeof out, arrow);
      hhmm(en, w, sizeof w);
      cat(out, sizeof out, w);
    }
  } else {
    // events are within the look-ahead (60 days at most): int32 seconds
    int32_t mins = ((int32_t)(e.start - now) + 59) / 60;
    if (!e.allDay && mins < 60) {
      word(s, CW_IN, out, sizeof out);
      snprintf_P(w, sizeof w, PSTR(" %d min"), (int)mins);
      cat(out, sizeof out, w);
    } else if (!e.allDay && mins < 12 * 60 && localDay(st) == today) {
      word(s, CW_IN, out, sizeof out);
      snprintf_P(w, sizeof w, PSTR(" %d h %02d"), (int)(mins / 60), (int)(mins % 60));
      cat(out, sizeof out, w);
    } else {
      dayLabel(s, st, today, out, sizeof out);
      if (!e.allDay) {
        cat(out, sizeof out, " ");
        hhmm(st, w, sizeof w);
        cat(out, sizeof out, w);
      }
    }
  }
  setText(next, R_PILL, out, 2, color);
  return color;
}

static void buildNext(const Settings& s, const IcsEvent& e, int64_t now, int32_t today, Text* next) {
  const uint16_t color = buildPill(s, e, now, today, next);
  setText(next, R_CARD, "1", 1, color);
  // Title: size 3 when it fits on two lines (11 chars each), else size 2.
  char l1[40], l2[40];
  const char* title = e.title[0] ? e.title : "-";
  uint8_t size = 3;
  if (!wrap2(title, IN_W / (GFX_FONT_W * 3), l1, l2, sizeof l1)) {
    size = 2;
    wrap2(title, IN_W / (GFX_FONT_W * 2), l1, l2, sizeof l1);
  }
  const bool rtl = calIsRtl(title);
  setEventText(next, R_TITLE1, l1, size, COL_TEXT, rtl);
  setEventText(next, R_TITLE2, l2, size, COL_TEXT, rtl);
  // Time range, or the days of an all-day event.
  char range[40] = "", t[24];
  struct tm st, en;
  localTm(e.start, st);
  localTm(e.allDay ? e.end - 1 : e.end, en);   // all-day ends exclusive
  uint8_t icon = I_CLOCK;
  if (e.allDay) {
    // "all day", or "→ Fri 11 Dec" for an event over several days
    icon = I_DAYS;
    if (localDay(en) != localDay(st)) {
      const char arrow[3] = {(char)CAL_ARROW, ' ', 0};
      cat(range, sizeof range, arrow);
      dateLabel(s, en, t, sizeof t);
      cat(range, sizeof range, t);
    } else {
      word(s, CW_ALL_DAY, range, sizeof range);
    }
  } else {
    hhmm(st, range, sizeof range);
    if (e.end > e.start + 1) {
      cat(range, sizeof range, " - ");
      if (localDay(en) != localDay(st)) {
        dayLabel(s, en, today, t, sizeof t);
        cat(range, sizeof range, t);
        cat(range, sizeof range, " ");
      }
      hhmm(en, t, sizeof t);
      cat(range, sizeof range, t);
    }
  }
  setText(next, R_RANGE, range, 2, COL_TEXT, 0, icon);
  if (s.calendar.showLocation && e.where[0]) setEventText(next, R_WHERE, e.where, 2, COL_GREY, calIsRtl(e.where), I_PIN);
  // How far through it is, while it runs (moves by the minute with the pill).
  if (e.start <= now && e.end > e.start) {
    char pct[8];
    const int32_t el = (int32_t)(now - e.start), len = (int32_t)(e.end - e.start);
    int p = len >= 100 ? el / (len / 100) : el * 100 / len;
    snprintf_P(pct, sizeof pct, PSTR("%d"), p > 100 ? 100 : p);
    setText(next, R_PROGRESS, pct, 1, color);
  }
}

// Splits a list title over two lines at a space; a title with no space to
// cut at stays on one line, cut with "..".
static void rowWrap(const char* src, size_t perLine, char* l1, char* l2, size_t cap) {
  if (!wrap2(src, perLine, l1, l2, cap) || strlen(l1) == perLine) {
    const char* sp = strchr(src, ' ');
    if (!sp || (size_t)(sp - src) > perLine) { strncpy(l1, src, cap - 1); l1[cap - 1] = 0; l2[0] = 0; }
  }
}

// A list row. The column holds six characters at most: the start time, or the
// short weekday of an all-day event; the day under it when it is not today.
// An event that runs shows when it ends instead, in green ("→20:00", "→Fri"). The title beside, on up to two lines.
static void buildRow(const Settings& s, const IcsEvent& e, int64_t now, int32_t today,
                     Text* next, uint8_t first) {
  char a[40] = "", b[40] = "";
  struct tm st;
  localTm(e.start, st);
  const bool running = e.start <= now;
  const bool isToday = localDay(st) == today;
  if (running) {
    calRunningUntil(smalltv::languageFromCode(s.clock.lang.c_str()), e, now, a, sizeof a, b, sizeof b);
  } else if (e.allDay) {
    word(s, CW_DAY0 + st.tm_wday, a, sizeof a);
    if (!isToday) {
      char m[12];
      word(s, CW_MON0 + st.tm_mon, m, sizeof m);
      snprintf_P(b, sizeof b, PSTR("%d %s"), st.tm_mday, m);
    }
  } else {
    hhmm(st, a, sizeof a);
    if (!isToday) dayLabel(s, st, today, b, sizeof b);
  }
  const uint16_t color = running ? COL_NOW : COL_ACCENT;
  setText(next, (Region)(first), a, 2, color);
  setText(next, (Region)(first + 1), b, 1, COL_GREY);
  char l1[40], l2[40];
  rowWrap(e.title[0] ? e.title : "-", ROW_TW / (GFX_FONT_W * 2), l1, l2, sizeof l1);
  const bool rtl = calIsRtl(e.title);
  setEventText(next, (Region)(first + 2), l1, 2, COL_TEXT, rtl);
  setEventText(next, (Region)(first + 3), l2, 2, COL_TEXT, rtl);
}

__attribute__((noinline)) static void render(const Settings& s, bool force) {
  // What is on screen, then what should be: heap (given back with the
  // screen), not 1.1 KB of the ESP8266's 4 KB loop stack.
  if (!g_shown) {
    g_shown = new (std::nothrow) Text[2 * R_COUNT];
    if (!g_shown) return;
    force = true;
  }
  Text* next = g_shown + R_COUNT;
  memset(next, 0, sizeof(Text) * R_COUNT);

  struct tm nowTm;
  const bool clock = clockNow(nowTm);
  char buf[40], why[48];
  if (clock) {
    dateLabel(s, nowTm, buf, sizeof buf);
    setText(next, R_DATE, buf, 2, COL_GREY);
    hhmm(nowTm, buf, sizeof buf);
    setText(next, R_CLOCK, buf, 2, COL_TEXT, 2);
  }

  const CalState& st = calState();
  uint8_t n = 0;
  const IcsEvent* ev = calEvents(n);
  strncpy_P(why, calStageName(st.stage), sizeof why - 1);
  why[sizeof why - 1] = 0;
  if (!s.calendar.url.length()) {
    word(s, CW_SET_URL, buf, sizeof buf);
    buildMessage(next, buf, "", COL_DIM);
  } else if (!clock) {
    word(s, CW_WAIT_CLOCK, buf, sizeof buf);
    buildMessage(next, buf, "", COL_DIM);
  } else if (!st.lastOkMs) {
    // Nothing good yet: loading, or why it failed.
    if (st.error) { word(s, CW_UNAVAILABLE, buf, sizeof buf); buildMessage(next, buf, why, COL_ERR); }
    else { word(s, CW_LOADING, buf, sizeof buf); buildMessage(next, buf, "", COL_DIM); }
  } else if (!n) {
    word(s, CW_NO_EVENTS, buf, sizeof buf);
    buildMessage(next, buf, "", COL_DIM);
  } else {
    const int64_t now = (int64_t)time(nullptr);
    const int32_t today = localDay(nowTm);
    // the card, then the others in their order
    const uint8_t m = icsMainEvent(ev, n, now);
    buildNext(s, ev[m], now, today, next);
    if (n > 1) buildRow(s, ev[m > 0 ? 0 : 1], now, today, next, R_ROW1_TIME);
    if (n > 2) {
      buildRow(s, ev[m > 1 ? 1 : 2], now, today, next, R_ROW2_TIME);
      setText(next, R_ROW_SEP, "100", 1, 0x3186);   // #303030
    }
    // what is in the card is cleared to the card's colour
    for (uint8_t r = R_PILL; r <= R_PROGRESS; r++) next[r].bg = COL_CARD;
  }
  if (st.error && st.lastOkMs) setText(next, R_STATUS, "x", 1, COL_ERR);

  Arduino_GFX* g = gfxDev();
  // Regions overlap (the messages and the event, the card and what is in
  // it): clear every changed region first, then draw, in region order (the
  // card before its content), the changed ones and any text a clear went
  // over. The card is only drawn when it changed itself.
  uint32_t cleared = 0;
  if (force || !g_primed) {
    g->fillScreen(C_BLACK);
    memset(g_shown, 0, sizeof(Text) * R_COUNT);
    g_primed = true;
    cleared = (1ul << R_COUNT) - 1;
  } else {
    for (uint8_t r = 0; r < R_COUNT; r++)
      if (!sameText(g_shown[r], next[r])) { clearRegion(r, next[r].bg); cleared |= 1ul << r; }
  }
  if (cleared) {
    for (uint8_t r = 0; r < R_COUNT; r++) {
      bool draw = cleared & (1ul << r);
      for (uint8_t o = 0; !draw && r != R_CARD && o < R_COUNT; o++)
        draw = (cleared & (1ul << o)) && overlap(r, o);
      if (draw) paint(r, next[r]);
      g_shown[r] = next[r];
    }
  }
}

// ---- DisplayMode -------------------------------------------------------------
// What the fetch depends on: a save that changes none of it keeps the events.
static uint32_t fetchKey(const Settings& s) {
  uint32_t h = 2166136261u;
  for (const char* p = s.calendar.url.c_str(); *p; p++) { h ^= (uint8_t)*p; h *= 16777619u; }
  h ^= s.calendar.source; h *= 16777619u;
  h ^= s.calendar.days; h *= 16777619u;
  h ^= s.calendar.showAllDay; h *= 16777619u;
  return h;
}
static uint32_t g_fetchKey = 0;

static bool calInUse(const Settings& s) {
  return s.mode == MODE_CALENDAR || (s.mode == MODE_CAROUSEL && s.carouselCalendar);
}

// The calendar off (neither the mode nor a carousel page): its events are
// given back too; turned on again, it starts from a new download.
void CalMode::begin(const Settings& s) { g_fetchKey = calInUse(s) ? fetchKey(s) : 0; calInit(s); g_primed = false; }

void CalMode::invalidate(const Settings& s) {
  uint32_t k = calInUse(s) ? fetchKey(s) : 0;
  if (k != g_fetchKey) { g_fetchKey = k; calInit(s); }
  g_primed = false;
}

void CalMode::wake(const Settings& s) { (void)s; g_primed = false; }

void CalMode::freeForRequest() {
  calAbort();
  delete[] g_shown;
  g_shown = nullptr;
  g_primed = false;
}

void CalMode::service(const Settings& s) {
  calService(s);
  const bool force = !g_primed;
  // An event that ended moves the list up now; otherwise the texts are
  // rebuilt once a second (the countdown and the clock move by the minute)
  // and a region is repainted only when its text changed.
  const bool moved = clockSynced() && calDropEnded((int64_t)time(nullptr));
  if (!force && !moved && millis() - g_lastBuildMs < 1000) return;
  g_lastBuildMs = millis();
  render(s, force);
}

#endif  // WITH_CALENDAR
