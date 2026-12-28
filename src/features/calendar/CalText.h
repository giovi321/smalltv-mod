// CalText.h — the calendar screen's words in the device languages
// (clock.lang, Languages.h order: en, pt, es, fr, de, it).
//
// One flash string per language, '|' between words, so the tables cost no
// RAM on the ESP8266. Written in UTF-8; calWord() returns font bytes
// (Utf8Font.h), so "Aujourd'hui" or "Mañana" keep their accents where the
// font has them (it has no ã: Portuguese is written without it).
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "IcsParser.h"

enum CalWord : uint8_t {
  CW_TODAY = 0,      // "Today"
  CW_TOMORROW,       // "Tomorrow"
  CW_NOW,            // "Now"
  CW_IN,             // "in" (in 25 min)
  CW_ALL_DAY,        // "all day"
  CW_NO_EVENTS,      // "No upcoming events"
  CW_UNAVAILABLE,    // "Calendar unavailable"
  CW_WAIT_CLOCK,     // "Waiting for the clock"
  CW_SET_URL,        // "Set the address in the web page"
                     // (the messages wrap over two lines of 18 characters)
  CW_LOADING,        // "Loading calendar"
  CW_DAY0,           // short weekday names, Sunday first (7 words)
  CW_MON0 = CW_DAY0 + 7,   // short month names (12 words)
  CW_COUNT = CW_MON0 + 12
};

// Font bytes of `w` in language `lang` (0 = English, also the fallback),
// NUL-terminated, cut to cap-1.
void calWord(uint8_t lang, uint8_t w, char* out, size_t cap);

// When a running event ends, for its list row: `big` (6 characters at most)
// and `small` under it (12 at most), which says the day.
//   ends today        "\x1A" "20:00"  ""
//   ends tomorrow     "\x1A" "06:00"  "Tomorrow"
//   ends later        "\x1A" "06:00"  "25 Dec"
//   all day           "\x1A" "Fri"    "25 Dec", its last day ("Today" on it);
//                     no arrow when it is a single day
// 0x1A is the arrow of the font.
void calRunningUntil(uint8_t lang, const IcsEvent& e, int64_t now,
                     char* big, size_t bigCap, char* small, size_t smallCap);
