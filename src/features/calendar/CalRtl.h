// CalRtl.h — Hebrew on the calendar screen: the letters the built-in font
// lacks, and the right-to-left order of a line.
//
// Event texts are kept in reading order, one font byte per letter
// (Utf8Font.h, UTF8_HEBREW_*). A line is put in display order once it is cut
// to its width, so the wrapping and the ".." work on the text as it is read.
// Host-testable: no Arduino dependency beyond pgmspace.h.
#pragma once
#include <stdint.h>
#include <stddef.h>

// Whether a text reads right to left: its first letter is Hebrew.
bool calIsRtl(const char* s);
// Puts one line (font bytes, 47 at most) in display order, left to right: the
// Unicode bidirectional algorithm (UAX #9) for the characters the font has,
// with no embeddings. `rtl` is the direction of the whole text, which a line
// cut out of it keeps. A line with nothing to reorder is left as it is.
void calVisual(char* line, bool rtl);
// Column `col` (0..4, left to right) of a Hebrew font byte, bit 0 at the top,
// as the built-in font has them. 0 for any other byte.
uint8_t calHebrewCol(uint8_t b, uint8_t col);
