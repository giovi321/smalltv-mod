// A panel that remembers what was drawn on it, for tests/notify. It records the
// text of every string printed and counts the fills, so a test can tell which
// notification item the renderer read.
#pragma once
#include <cstdint>
#include <cstring>
struct Arduino_GFX {
  char     lastText[160] = {0};   // the last string printed
  unsigned prints = 0, fills = 0, rows = 0;
  void fillScreen(uint16_t) { ++fills; }
  void fillRect(int, int, int, int, uint16_t) { ++fills; }
  void draw16bitRGBBitmap(int, int, uint16_t*, int, int) { ++rows; }
  void setTextSize(uint8_t) {}
  void setTextColor(uint16_t, uint16_t = 0) {}
  void setCursor(int, int) {}
  void print(const char* s) { ++prints; strncpy(lastText, s, sizeof lastText - 1); }
};
