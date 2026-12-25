#pragma once
#include <stddef.h>
#include <stdio.h>
#include <string.h>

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
  double value = price;
  double magnitude = value < 0 ? -value : value;
  if (marketTextWidth(text) <= width && (price == 0 || magnitude >= 0.000001)) return;
  const char* units[] = {"", "k", "M", "B", "T"};
  unsigned unit = 0;
  while (magnitude >= 1000 && unit < 4) {
    value /= 1000;
    magnitude /= 1000;
    ++unit;
  }
  // Round before choosing the suffix. Never print a nonzero price as zero.
  for (int places = magnitude < 1 ? 8 : 5; places >= 0; --places) {
    int len = snprintf(text, n, "%s%.*f%s", currency, places, value, units[unit]);
    if (len < 0 || size_t(len) >= n) continue;
    const char* number = text + strlen(currency);
    if (*number == '-') ++number;
    if (unit < 4 && strncmp(number, "1000", 4) == 0) {
      value = value < 0 ? -1 : 1;
      ++unit;
      places = 1;
      continue;
    }
    if (price != 0 && !strpbrk(number, "123456789")) break;
    if (marketTextWidth(text) <= width) return;
  }
  if (price > 0 && magnitude < 1 && !unit) {
    // An upper bound is more useful than a zero or an exponent.
    double limit = 0.0000001;
    for (int places = 7; places >= 0; --places, limit *= 10) {
      if (price >= limit) continue;
      int len = snprintf(text, n, "%s<%.*f", currency, places, limit);
      if (len > 0 && size_t(len) < n && marketTextWidth(text) <= width) return;
    }
  }
  snprintf(text, n, "--");
}
}  // namespace smalltv
