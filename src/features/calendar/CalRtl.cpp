// CalRtl.cpp — see CalRtl.h.
#include "CalRtl.h"
#include "Utf8Font.h"
#include <pgmspace.h>
#include <string.h>

// 5x7 letters in the 6x8 cell, alef (U+05D0) to tav (U+05EA): five columns
// each, bit 0 at the top. The body is six pixels high under an empty row, the
// lamed rises into it, and the final letters and the qof go down to the last.
static const uint8_t kHebrew[UTF8_HEBREW_COUNT][5] PROGMEM = {
  {0x72, 0x0C, 0x08, 0x18, 0x66},  // alef
  {0x42, 0x42, 0x42, 0x7E, 0x40},  // bet
  {0x40, 0x22, 0x1E, 0x70, 0x00},  // gimel
  {0x02, 0x02, 0x02, 0x7E, 0x02},  // dalet
  {0x72, 0x02, 0x02, 0x02, 0x7C},  // he
  {0x00, 0x02, 0x7E, 0x00, 0x00},  // vav
  {0x00, 0x02, 0x7E, 0x02, 0x00},  // zayin
  {0x7E, 0x02, 0x02, 0x02, 0x7E},  // het
  {0x3E, 0x40, 0x44, 0x42, 0x3E},  // tet
  {0x00, 0x02, 0x0E, 0x00, 0x00},  // yod
  {0x02, 0x02, 0x02, 0xFE, 0x00},  // final kaf
  {0x42, 0x42, 0x42, 0x42, 0x3C},  // kaf
  {0x07, 0x04, 0x44, 0x24, 0x1C},  // lamed
  {0x7E, 0x42, 0x42, 0x42, 0x7E},  // final mem
  {0x7A, 0x04, 0x42, 0x42, 0x7C},  // mem
  {0x00, 0x02, 0xFE, 0x00, 0x00},  // final nun
  {0x00, 0x40, 0x42, 0x7E, 0x00},  // nun
  {0x1E, 0x22, 0x42, 0x22, 0x1E},  // samekh
  {0x46, 0x58, 0x20, 0x10, 0x0E},  // ayin
  {0x0E, 0x0A, 0x02, 0x02, 0xFC},  // final pe
  {0x4E, 0x4A, 0x42, 0x42, 0x3C},  // pe
  {0x00, 0xFE, 0x10, 0x08, 0x06},  // final tsadi
  {0x42, 0x44, 0x48, 0x58, 0x66},  // tsadi
  {0xFA, 0x02, 0x22, 0x12, 0x0E},  // qof
  {0x02, 0x02, 0x02, 0x02, 0x7C},  // resh
  {0x7E, 0x40, 0x7E, 0x40, 0x3E},  // shin
  {0x42, 0x7E, 0x02, 0x02, 0x7C},  // tav
};

static bool isHebrew(uint8_t b) {
  return b >= UTF8_HEBREW_FIRST && b < UTF8_HEBREW_FIRST + UTF8_HEBREW_COUNT;
}

uint8_t calHebrewCol(uint8_t b, uint8_t col) {
  if (!isHebrew(b) || col >= 5) return 0;
  return pgm_read_byte(&kHebrew[b - UTF8_HEBREW_FIRST][col]);
}

// The bidirectional classes the font's characters fall in.
enum Bidi : uint8_t { B_L, B_R, B_EN, B_ES, B_CS, B_ET, B_WS, B_ON };

static uint8_t bidiClass(uint8_t b) {
  if (isHebrew(b)) return B_R;
  if (b >= '0' && b <= '9') return B_EN;
  if ((b >= 'A' && b <= 'Z') || (b >= 'a' && b <= 'z')) return B_L;
  if (b == ' ') return B_WS;
  if (b == '+' || b == '-') return B_ES;
  if (b == ',' || b == '.' || b == '/' || b == ':') return B_CS;
  if (b == '#' || b == '$' || b == '%') return B_ET;
  if (b < 0x80) return B_ON;
  // cent, pound, yen, degree, plus-minus
  if ((b >= 0x9B && b <= 0x9D) || b == 0xF8 || b == 0xF1) return B_ET;
  // the accented letters, the ordinals, sharp s, micro
  if (b <= 0x9A || (b >= 0xA0 && b <= 0xA7) || b == 0xE1 || b == 0xE6) return B_L;
  return B_ON;
}

static char mirrored(char c) {
  switch (c) {
    case '(': return ')';
    case ')': return '(';
    case '[': return ']';
    case ']': return '[';
    case '{': return '}';
    case '}': return '{';
    case '<': return '>';
    case '>': return '<';
    case (char)0xAE: return (char)0xAF;   // guillemets
    case (char)0xAF: return (char)0xAE;
    default:  return c;
  }
}

bool calIsRtl(const char* s) {
  for (; *s; s++) {
    uint8_t c = bidiClass((uint8_t)*s);
    if (c == B_L || c == B_R) return c == B_R;
  }
  return false;
}

#define LINE_MAX_BYTES 47

// A strong direction for the neutral rules: a number counts as right to left.
static uint8_t strongOf(uint8_t c) { return c == B_EN ? (uint8_t)B_R : c; }

// Marks on the class of a bracket while the pairs are worked out: in the byte
// itself, because the loop stack of the ESP8266 has no room for more arrays.
enum : uint8_t { M_CLASS = 0x0F, M_WAITING = 0x10, M_OPEN = 0x20, M_CLOSE = 0x40 };

// Rule N0: both brackets of a pair take one direction.
static void resolveBrackets(const char* s, uint8_t* cls, size_t n, uint8_t base) {
  // Pairs first (BD16): a closing bracket takes the last one waiting for it,
  // and drops those opened after that one.
  for (size_t i = 0; i < n; i++) {
    const char c = s[i];
    if (c == '(' || c == '[' || c == '{') cls[i] |= M_WAITING;
    else if (c == ')' || c == ']' || c == '}') {
      const char want = mirrored(c);
      size_t o = i;
      while (o > 0 && !((cls[o - 1] & M_WAITING) && s[o - 1] == want)) o--;
      if (!o) continue;                        // nothing waits for it
      o--;
      for (size_t k = o; k < i; k++) cls[k] &= (uint8_t)~M_WAITING;
      cls[o] |= M_OPEN;
      cls[i] |= M_CLOSE;
    }
  }
  for (size_t i = 0; i < n; i++) cls[i] &= (uint8_t)~M_WAITING;
  for (size_t i = 0; i < n; i++) {
    if (!(cls[i] & M_OPEN)) continue;
    // Pairs nest: this one ends where the depth is back to zero.
    bool same = false, other = false;
    size_t close = i + 1;
    for (uint8_t depth = 1; ; close++) {
      if (cls[close] & M_OPEN) depth++;
      else if ((cls[close] & M_CLOSE) && --depth == 0) break;
      const uint8_t c = strongOf(cls[close] & M_CLASS);
      if (c == base) same = true;
      else if (c == B_L || c == B_R) other = true;
    }
    cls[i] &= M_CLASS;
    cls[close] &= M_CLASS;
    if (!same && !other) continue;
    uint8_t dir = base;
    if (!same) {
      // only the other direction inside: it wins when the text before has it
      for (size_t k = i; k-- > 0; ) {
        const uint8_t c = strongOf(cls[k] & M_CLASS);
        if (c == B_L || c == B_R) { dir = c; break; }
      }
    }
    cls[i] = cls[close] = dir;
  }
}

static void reverse(char* s, size_t a, size_t b) {   // [a, b)
  while (a + 1 < b) { char t = s[a]; s[a++] = s[--b]; s[b] = t; }
}

void calVisual(char* s, bool rtl) {
  const size_t n = strlen(s);
  if (n > LINE_MAX_BYTES) return;
  bool any = rtl;
  for (size_t i = 0; i < n && !any; i++) any = isHebrew((uint8_t)s[i]);
  if (!any) return;

  const uint8_t base = rtl ? B_R : B_L;
  uint8_t cls[LINE_MAX_BYTES];
  for (size_t i = 0; i < n; i++) cls[i] = bidiClass((uint8_t)s[i]);
  // W4: one separator inside a number ("10:30", "1/2") belongs to it.
  for (size_t i = 1; i + 1 < n; i++)
    if ((cls[i] == B_ES || cls[i] == B_CS) && cls[i - 1] == B_EN && cls[i + 1] == B_EN) cls[i] = B_EN;
  // W5, W6: signs next to a number too ("50%"); the rest are neutral.
  for (size_t i = 0; i < n; ) {
    if (cls[i] != B_ET) { if (cls[i] == B_ES || cls[i] == B_CS) cls[i] = B_ON; i++; continue; }
    size_t e = i;
    while (e < n && cls[e] == B_ET) e++;
    const bool num = (i && cls[i - 1] == B_EN) || (e < n && cls[e] == B_EN);
    for (; i < e; i++) cls[i] = num ? B_EN : B_ON;
  }
  // W7: a number after left-to-right letters goes with them.
  uint8_t last = base;
  for (size_t i = 0; i < n; i++) {
    if (cls[i] == B_L || cls[i] == B_R) last = cls[i];
    else if (cls[i] == B_EN && last == B_L) cls[i] = B_L;
  }
  resolveBrackets(s, cls, n, base);
  // N1, N2: neutrals take the direction on both their sides, or the text's.
  for (size_t i = 0; i < n; ) {
    if (cls[i] != B_WS && cls[i] != B_ON) { i++; continue; }
    size_t e = i;
    while (e < n && (cls[e] == B_WS || cls[e] == B_ON)) e++;
    const uint8_t before = i ? strongOf(cls[i - 1]) : base;
    const uint8_t after = e < n ? strongOf(cls[e]) : base;
    for (; i < e; i++) cls[i] = before == after ? before : base;
  }
  // I1, I2: levels; L1: the spaces at the end keep the text's own.
  // In the same bytes, to spare the stack.
  uint8_t* const lev = cls;
  for (size_t i = 0; i < n; i++)
    lev[i] = cls[i] == B_R ? 1 : cls[i] == B_EN ? 2 : rtl ? 2 : 0;
  for (size_t i = n; i-- > 0 && s[i] == ' '; ) lev[i] = rtl ? 1 : 0;
  // L4: brackets face the other way; L2: runs reversed, the deepest first.
  for (size_t i = 0; i < n; i++) if (lev[i] == 1) s[i] = mirrored(s[i]);
  for (uint8_t v = 2; v > 0; v--)
    for (size_t i = 0; i < n; ) {
      if (lev[i] < v) { i++; continue; }
      size_t e = i;
      while (e < n && lev[e] >= v) e++;
      reverse(s, i, e);
      // Levels only differ within a run: reversing them too keeps the next
      // pass right.
      for (size_t a = i, b = e; a + 1 < b; ) { uint8_t t = lev[a]; lev[a++] = lev[--b]; lev[b] = t; }
      i = e;
    }
}
