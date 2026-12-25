#pragma once
#include <cstdint>
#include <string>

// Record the visible operations so a row refresh can be distinguished from
// a full repaint without emulating the display driver.
class Arduino_GFX {
 public:
  int clears = 0, dots = 0, bands = 0, lastY = -1, stale = 0;
  std::string printed, glyphs;

  void fillScreen(uint16_t) { ++clears; }
  void fillCircle(int, int, int, uint16_t) { ++dots; }
  template <class... A> void fillTriangle(A...) {}
  void fillRect(int x, int y, int w, int h, uint16_t) {
    if (x == 0 && w == 240 && h == 30) { ++bands; lastY = y; }
    if (w == 12 && h == 2) ++stale;
  }
  void drawChar(int, int, unsigned char c, uint16_t, uint16_t) { glyphs += char(c); }
  template <class... A> void drawLine(A...) {}
  template <class... A> void drawFastHLine(A...) {}
  template <class... A> void setCursor(A...) {}
  template <class... A> void setTextColor(A...) {}
  template <class... A> void setTextSize(A...) {}
  void print(const char* text) { printed += text; }
};
