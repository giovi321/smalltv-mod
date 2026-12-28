// Utf8Font.cpp — see Utf8Font.h.
#include "Utf8Font.h"
#include <pgmspace.h>

// Table covers U+00A0..U+00FF (index = codepoint - 0xA0); 0 means "no glyph".
static const uint8_t latin1ToFont[96] PROGMEM = {
  0x20, 0xAD, 0x9B, 0x9C, 0x00, 0x9D, 0x00, 0x00,  // A0-A7: NBSP ¡ ¢ £ . ¥ . .
  0x00, 0x00, 0xA6, 0xAE, 0xAA, 0x00, 0x00, 0x00,  // A8-AF: . . ª « ¬ . . .
  0xF8, 0xF1, 0xFD, 0x00, 0x00, 0xE6, 0x00, 0xFA,  // B0-B7: ° ± ² . . µ . ·
  0x00, 0x00, 0xA7, 0xAF, 0xAC, 0xAB, 0x00, 0xA8,  // B8-BF: . . º » ¼ ½ . ¿
  0x00, 0x00, 0x00, 0x00, 0x8E, 0x8F, 0x92, 0x80,  // C0-C7: . . . . Ä Å Æ Ç
  0x00, 0x90, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,  // C8-CF: . É . . . . . .
  0x00, 0xA5, 0x00, 0x00, 0x00, 0x00, 0x99, 0x00,  // D0-D7: . Ñ . . . . Ö .
  0x00, 0x00, 0x00, 0x00, 0x9A, 0x00, 0x00, 0xE1,  // D8-DF: . . . . Ü . . ß
  0x85, 0xA0, 0x83, 0x00, 0x84, 0x86, 0x91, 0x87,  // E0-E7: à á â . ä å æ ç
  0x8A, 0x82, 0x88, 0x89, 0x8D, 0xA1, 0x8C, 0x8B,  // E8-EF: è é ê ë ì í î ï
  0x00, 0xA4, 0x95, 0xA2, 0x93, 0x00, 0x94, 0xF6,  // F0-F7: . ñ ò ó ô . ö ÷
  0x00, 0x97, 0xA3, 0x96, 0x81, 0x00, 0x00, 0x98,  // F8-FF: . ù ú û ü . . ÿ
};

uint8_t utf8FontByte(uint16_t cp) {
  if (cp < 0xA0 || cp > 0xFF) return 0;
  return pgm_read_byte(&latin1ToFont[cp - 0xA0]);
}

uint16_t fontByteCp(uint8_t b) {
  if (b < 0x80) return b;
  for (uint16_t cp = 0xA0; cp <= 0xFF; cp++)
    if (pgm_read_byte(&latin1ToFont[cp - 0xA0]) == b) return cp;
  return 0;
}

static uint8_t hebrewFontByte(uint16_t cp) {
  if (cp >= 0x05D0 && cp < 0x05D0 + UTF8_HEBREW_COUNT) return (uint8_t)(UTF8_HEBREW_FIRST + (cp - 0x05D0));
  if (cp == 0x05BE) return '-';    // maqaf
  if (cp == 0x05F3) return '\'';   // geresh
  if (cp == 0x05F4) return '"';    // gershayim
  return 0;
}

size_t utf8ToFont(const char* v, char* dst, size_t cap, size_t srcLen, bool hebrew) {
  if (!cap) return 0;
  size_t n = 0;
  // Bytes past srcLen read as NUL, so a sequence cut by the bound is broken.
  auto at = [&](size_t k) -> uint8_t { return k < srcLen ? (uint8_t)v[k] : 0; };
  for (size_t i = 0; at(i) && n < cap - 1; ) {
    uint8_t c = at(i++);
    if (c < 0x80) {
      if (c >= 32 && c <= 126) dst[n++] = (char)c;
    } else if ((c & 0xE0) == 0xC0 && (at(i) & 0xC0) == 0x80) {
      uint16_t cp = ((uint16_t)(c & 0x1F) << 6) | (at(i++) & 0x3F);
      uint8_t b = utf8FontByte(cp);
      if (!b && hebrew) b = hebrewFontByte(cp);
      if (b) dst[n++] = (char)b;
    } else if ((c & 0xF0) == 0xE0 && (at(i) & 0xC0) == 0x80 && (at(i + 1) & 0xC0) == 0x80) {
      i += 2;                                 // 3-byte char: no font glyph
    } else if ((c & 0xF8) == 0xF0 && (at(i) & 0xC0) == 0x80 &&
               (at(i + 1) & 0xC0) == 0x80 && (at(i + 2) & 0xC0) == 0x80) {
      i += 3;                                 // 4-byte char: no font glyph
    }
    // Anything else (lone continuation, truncated sequence) is dropped.
  }
  dst[n] = '\0';
  return n;
}
