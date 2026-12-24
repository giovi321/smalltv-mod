#pragma once
#include <stddef.h>
#include <stdio.h>

namespace smalltv {
// Built-in 5x8 font at 2x: a full glyph occupies ten pixels, with a one-
// pixel gap. A decimal dot occupies glyph columns 2 and 3, and a space
// has no ink, so they can use narrower cells without shrinking the text.
inline int marketCellAdvance(char c) {
  return (c == '.' || c == ' ') ? 5 : 11;
}
inline int marketGlyphOffset(char c) {
  return c == '.' ? -4 : 0;
}
inline int marketTextWidth(const char* text) {
  int width = 0;
  for (; *text; ++text) width += marketCellAdvance(*text);
  return width;
}

// Preserve the normal price formatting (including currency and precision)
// whenever it fits. Very large outliers get a compact significant-digit
// format instead of smaller glyphs or overlapping the percentage.
inline void fitMarketPrice(char* text, size_t n, const char* currency,
                           float price, int width) {
  if (marketTextWidth(text) <= width) return;
  double value = price;
  const char* suffix = "";
  double magnitude = value < 0 ? -value : value;
  if (magnitude >= 1e12) { value /= 1e12; suffix = "T"; }
  else if (magnitude >= 1e9) { value /= 1e9; suffix = "B"; }
  else if (magnitude >= 1e6) { value /= 1e6; suffix = "M"; }
  else if (magnitude >= 1e3) { value /= 1e3; suffix = "k"; }
  for (int digits = 7; digits >= 3; --digits) {
    snprintf(text, n, "%s%.*g%s", currency, digits, value, suffix);
    if (marketTextWidth(text) <= width) return;
  }
  snprintf(text, n, "--");
}
}  // namespace smalltv
