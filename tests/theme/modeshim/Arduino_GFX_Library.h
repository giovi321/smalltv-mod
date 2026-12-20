// The one drawing call ThemeMode.cpp's panel makes, counted by
// tests/theme/test_mode_flow.cpp. The rows are also written into a 240 x 240
// picture, so a test can tell what is on the screen (a hash of the picture) and
// not only that something was drawn.
#pragma once
#include <cstdint>
struct Arduino_GFX {
  unsigned rows = 0;
  uint16_t picture[240 * 240] = {};
  void draw16bitRGBBitmap(int x, int y, uint16_t* pixels, int w, int h) {
    ++rows;
    for (int row = 0; row < h; ++row)
      for (int col = 0; col < w; ++col)
        if (x + col >= 0 && x + col < 240 && y + row >= 0 && y + row < 240) picture[(y + row) * 240 + x + col] = pixels[row * w + col];
  }
  // FNV-1a of the whole picture.
  uint64_t hash() const {
    uint64_t h = 1469598103934665603ull;
    for (uint16_t p : picture) h = (h ^ p) * 1099511628211ull;
    return h;
  }
  void clearPicture() {
    for (uint16_t& p : picture) p = 0;
  }
};
