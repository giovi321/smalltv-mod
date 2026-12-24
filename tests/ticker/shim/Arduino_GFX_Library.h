// A screen that draws nothing: the ticker's page code calls these and the
// test reads the texts through gfxDrawCentered() / gfxMessage() instead.
#pragma once
#include <cstdint>
struct Arduino_GFX {
  template <class... A> void fillScreen(A...) {}
  template <class... A> void fillCircle(A...) {}
  template <class... A> void fillTriangle(A...) {}
  template <class... A> void fillRect(A...) {}
  template <class... A> void drawChar(A...) {}
  template <class... A> void drawLine(A...) {}
  template <class... A> void drawFastHLine(A...) {}
  template <class... A> void setCursor(A...) {}
  template <class... A> void setTextColor(A...) {}
  template <class... A> void setTextSize(A...) {}
  template <class T> void print(T) {}
};
