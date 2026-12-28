// Host test for Hebrew on the calendar screen (CalRtl.cpp, Utf8Font.cpp):
// the letters are kept, a line is put in display order, every letter has a
// glyph. With "-" as argument it reads "<base> <text>" lines instead (base: L,
// R or A for the text's own) and prints each in display order, for a
// comparison with another implementation.
#include <stdio.h>
#include <string.h>
#include <string>
#include "CalRtl.h"
#include "IcsParser.h"
#include "Utf8Font.h"

static int g_fail = 0;

static std::string toUtf8(const char* s) {
  std::string o;
  for (; *s; s++) {
    uint8_t b = (uint8_t)*s;
    uint16_t cp = fontByteCp(b);
    if (b >= UTF8_HEBREW_FIRST && b < UTF8_HEBREW_FIRST + UTF8_HEBREW_COUNT) cp = 0x05D0 + (b - UTF8_HEBREW_FIRST);
    if (cp < 0x80) o += (char)cp;
    else { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 0x3F)); }
  }
  return o;
}

static std::string visual(const char* utf8, char base) {
  char b[48];
  utf8ToFont(utf8, b, sizeof b, (size_t)-1, true);
  calVisual(b, base == 'A' ? calIsRtl(b) : base == 'R');
  return toUtf8(b);
}

static void check(const char* what, const std::string& got, const std::string& want) {
  if (got == want) return;
  printf("FAIL %s: got [%s], want [%s]\n", what, got.c_str(), want.c_str());
  g_fail++;
}

int main(int argc, char** argv) {
  if (argc > 1 && !strcmp(argv[1], "-")) {
    char line[512];
    while (fgets(line, sizeof line, stdin)) {
      line[strcspn(line, "\n")] = 0;
      puts(visual(line + 2, line[0]).c_str());
    }
    return 0;
  }

  // Letters kept only when asked for: the Home Assistant screens print with
  // the built-in font, which has box drawing on these bytes.
  char b[48];
  check("dropped by default", (utf8ToFont("a\xD7\xA9z", b, sizeof b), b), "az");
  check("kept", (utf8ToFont("שלום", b, sizeof b, (size_t)-1, true), toUtf8(b)), "שלום");
  check("points dropped", (utf8ToFont("שָׁלוֹם", b, sizeof b, (size_t)-1, true), toUtf8(b)), "שלום");
  check("hyphen and quotes", (utf8ToFont("ב־3 צה״ל ג׳", b, sizeof b, (size_t)-1, true), toUtf8(b)), "ב-3 צה\"ל ג'");
  check("half a letter at the cut", (utf8ToFont("של", b, sizeof b, 3, true), toUtf8(b)), "ש");
  char feed[] = "רופא\\, שיניים ";
  icsTextToFont(feed, b, sizeof b);
  check("from a feed", toUtf8(b), "רופא, שיניים");

  // No accent of the font shares a byte with a letter.
  for (uint16_t cp = 0xA0; cp <= 0xFF; cp++) {
    uint8_t f = utf8FontByte(cp);
    if (f >= UTF8_HEBREW_FIRST && f < UTF8_HEBREW_FIRST + UTF8_HEBREW_COUNT) { printf("FAIL byte %02X taken\n", f); g_fail++; }
  }

  struct { const char* in; char base; const char* out; } cases[] = {
    {"Dentist (10:30)", 'A', "Dentist (10:30)"},          // nothing to do
    {"Café à 10h", 'A', "Café à 10h"},
    {"שלום", 'A', "םולש"},
    {"פגישה עם דנה", 'A', "הנד םע השיגפ"},
    {"פגישה 10:30", 'A', "10:30 השיגפ"},                  // a number keeps its order
    {"הנחה 50% היום", 'A', "םויה 50% החנה"},
    {"תור 1/2/2027", 'A', "1/2/2027 רות"},
    {"שיחת Zoom עם דנה", 'A', "הנד םע Zoom תחיש"},        // so does a Latin word
    {"פגישה (Zoom)", 'A', "(Zoom) השיגפ"},                // brackets face the text
    {"Call דנה כהן", 'A', "Call ןהכ הנד"},                // an English title
    {"Dentist רופא 10:30", 'A', "Dentist 10:30 אפור"},
    {"Call דנה (רון) now", 'A', "Call (ןור) הנד now"},
    {"10:30 פגישה", 'A', "השיגפ 10:30"},                  // digits have no direction
    {"יום הולדת..", 'A', "..תדלוה םוי"},                  // the cut mark
    {"Zoom..", 'R', "..Zoom"},                            // second line of a Hebrew title
    {"", 'R', ""},
  };
  for (auto& c : cases) check(c.in, visual(c.in, c.base), c.out);

  // Too long for a line: left alone, not cut.
  char longLine[60];
  memset(longLine, UTF8_HEBREW_FIRST, sizeof longLine - 1);
  longLine[0] = 'a'; longLine[sizeof longLine - 1] = 0;
  calVisual(longLine, true);
  if (longLine[0] != 'a' || strlen(longLine) != sizeof longLine - 1) { puts("FAIL long line"); g_fail++; }

  // Every letter has its own glyph; other bytes have none.
  for (int i = 0; i < 256; i++) {
    const bool heb = i >= UTF8_HEBREW_FIRST && i < UTF8_HEBREW_FIRST + UTF8_HEBREW_COUNT;
    int ink = 0;
    for (uint8_t c = 0; c < 6; c++) ink += calHebrewCol((uint8_t)i, c) != 0;
    if (heb != (ink > 0)) { printf("FAIL glyph %02X\n", i); g_fail++; }
    for (int j = UTF8_HEBREW_FIRST; heb && j < i; j++) {
      bool same = true;
      for (uint8_t c = 0; c < 5; c++) same = same && calHebrewCol((uint8_t)i, c) == calHebrewCol((uint8_t)j, c);
      if (same) { printf("FAIL glyphs %02X and %02X are the same\n", i, j); g_fail++; }
    }
  }
  if (!g_fail) puts("rtl: all passed");
  return g_fail ? 1 : 0;
}
