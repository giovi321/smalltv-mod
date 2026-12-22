// Utf8Font.h — UTF-8 text to the bytes of the built-in 6x8 font.
//
// The GFX Library glcdfont is plain ASCII below 0x80 and CP437 above it, so
// the useful Latin-1 characters (é, à, ç, ü, °, ...) land on single bytes.
// Shared by the Home Assistant screens and the calendar.
#pragma once
#include <stdint.h>
#include <stddef.h>

// Hebrew letters, U+05D0 to U+05EA, on bytes the table above leaves unused
// (box drawing in CP437). The built-in font does not draw them: only a caller
// with its own glyphs asks for them (the calendar, CalRtl.h).
#define UTF8_HEBREW_FIRST 0xB0
#define UTF8_HEBREW_COUNT 27

// Codepoint -> font byte, 0 if the font has no glyph for it.
uint8_t utf8FontByte(uint16_t cp);
// Font byte -> codepoint, 0 if it came from no mapped character.
uint16_t fontByteCp(uint8_t b);
// UTF-8 in, font bytes out: printable ASCII passes through, Latin-1 maps via
// utf8FontByte(), anything without a glyph (control characters, 3- and 4-byte
// characters, broken sequences) is dropped. At most cap-1 bytes are written,
// always NUL-terminated (cap > 0). Returns the bytes written. `srcLen` bounds
// the read (SIZE_MAX: up to the NUL). `hebrew` keeps the Hebrew letters too, and
// the Hebrew hyphen and quote marks as the ASCII ones; vowel points are dropped.
size_t utf8ToFont(const char* src, char* dst, size_t cap, size_t srcLen = (size_t)-1,
                  bool hebrew = false);
