// The one drawing call ThemeMode.cpp's panel makes, counted by
// tests/theme/test_mode_flow.cpp.
#pragma once
#include <cstdint>
struct Arduino_GFX {
  unsigned rows = 0;
  void draw16bitRGBBitmap(int, int, uint16_t*, int, int) { ++rows; }
};
