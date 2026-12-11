// The built-in font for the host test: not the real glyphs, but a different set
// of five columns for every character, so that a text with other characters
// draws other pixels and the test can tell two screens apart (the picture of
// the shim in Arduino_GFX_Library.h). The real glyphs do not matter here.
#pragma once
#define SMALLTV_TEST_GLYPH(c) \
  (unsigned char)((c) * 37 + 1), (unsigned char)((c) * 53 + 7), (unsigned char)((c) * 11 + 3), (unsigned char)((c) * 29 + 5), (unsigned char)((c) * 17 + 2)
#define SMALLTV_TEST_GLYPHS16(b) \
  SMALLTV_TEST_GLYPH((b) + 0), SMALLTV_TEST_GLYPH((b) + 1), SMALLTV_TEST_GLYPH((b) + 2), SMALLTV_TEST_GLYPH((b) + 3), \
  SMALLTV_TEST_GLYPH((b) + 4), SMALLTV_TEST_GLYPH((b) + 5), SMALLTV_TEST_GLYPH((b) + 6), SMALLTV_TEST_GLYPH((b) + 7), \
  SMALLTV_TEST_GLYPH((b) + 8), SMALLTV_TEST_GLYPH((b) + 9), SMALLTV_TEST_GLYPH((b) + 10), SMALLTV_TEST_GLYPH((b) + 11), \
  SMALLTV_TEST_GLYPH((b) + 12), SMALLTV_TEST_GLYPH((b) + 13), SMALLTV_TEST_GLYPH((b) + 14), SMALLTV_TEST_GLYPH((b) + 15)
static const unsigned char font[256 * 5] = {
  SMALLTV_TEST_GLYPHS16(0), SMALLTV_TEST_GLYPHS16(16), SMALLTV_TEST_GLYPHS16(32), SMALLTV_TEST_GLYPHS16(48),
  SMALLTV_TEST_GLYPHS16(64), SMALLTV_TEST_GLYPHS16(80), SMALLTV_TEST_GLYPHS16(96), SMALLTV_TEST_GLYPHS16(112),
  SMALLTV_TEST_GLYPHS16(128), SMALLTV_TEST_GLYPHS16(144), SMALLTV_TEST_GLYPHS16(160), SMALLTV_TEST_GLYPHS16(176),
  SMALLTV_TEST_GLYPHS16(192), SMALLTV_TEST_GLYPHS16(208), SMALLTV_TEST_GLYPHS16(224), SMALLTV_TEST_GLYPHS16(240),
};
