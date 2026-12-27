#pragma once
#include "NotifyPack.h"
#include <new>
#include <memory>
#ifdef ARDUINO
#include <Arduino.h>
#endif

namespace notifyPack {
// Long validation passes must leave time for WiFi and the ESP8266 watchdog.
inline void validationYield() {
#ifdef ARDUINO
  yield();
#endif
}

// The same bounded walk validates every frame before rename and renders one
// selected frame at a time. No package-controlled allocation sizes.
struct Scratch {
  uint16_t row[MaxWidth];
  uint16_t colors[17];
  union {
    struct { uint8_t lengths[96], chunk[256]; } pixel;
    struct { uint8_t glyph[MaxGlyphs][9], cells[MaxWidth/4]; } text;
  };
  void tint(uint16_t c) {
    for (unsigned i=0; i<=16; ++i)
      colors[i] = ((c >> 11)*i/16 << 11) | (((c >> 5) & 63)*i/16 << 5) | ((c & 31)*i/16);
  }
};

template<class Reader, class Output>
bool stream(Reader& f, const Header& h, int selected, uint16_t accent, Output output) {
  const size_t size = f.size();
  if (selected < -1 || selected >= h.frames || !f.seek(sizeof(Header))) return false;
  std::unique_ptr<Scratch> mem(new (std::nothrow) Scratch);
  if (!mem) return false;
  Scratch& s = *mem;
  s.tint(accent);
  const bool checking = selected == -1;
  const unsigned w = h.width(), height = h.height();
  if (h.glyphs()) {
    auto& t = s.text;
    const unsigned dict = h.glyphs()*9;
    if (static_cast<size_t>(f.read(reinterpret_cast<uint8_t*>(t.glyph), dict)) != dict) return false;
    for (unsigned i=0; i<h.glyphs(); ++i) if (t.glyph[i][0] > 16) return false;
    const unsigned rows = height/h.tileH(), stride = h.stride(), bits = h.bits();
    if (!checking && !f.seek(sizeof(Header) + dict + selected*rows*stride)) return false;
    for (unsigned r=0; r<rows*(checking ? h.frames : 1); ++r) {
      if (checking && (r % 32 == 0)) validationYield();
      if (static_cast<size_t>(f.read(t.cells, stride)) != stride) return false;
      for (unsigned y=0; y<(checking ? 1 : h.tileH()); ++y) {
        for (unsigned x=0, b=0; x<w; x+=h.tileW(), b+=bits) {
          const unsigned i = (t.cells[b/8] >> (b%8)) & ((1U<<bits)-1);
          if (i >= h.glyphs()) return false;
          if (checking) continue;
          const auto& g = t.glyph[i];
          for (unsigned j=0; j<h.tileW(); ++j)
            s.row[x+j] = (g[y+1] & (1U<<j)) ? s.colors[g[0]] : 0;
        }
        if (!checking) output(r*h.tileH()+y, s.row, w);
      }
    }
    return true;
  }
  auto& p = s.pixel;
  const unsigned table = 2*h.frames;
  if (static_cast<size_t>(f.read(p.lengths, table)) != table) return false;
  size_t end = sizeof(Header) + table, start = end;
  unsigned length = 0;
  for (int i=0; i<h.frames; ++i) {
    const unsigned n = p.lengths[2*i] | (unsigned(p.lengths[2*i+1])<<8);
    if (!n || n > MaxRuns) return false;
    if (i==selected) { start = end; length = n; }
    end += n;
  }
  if (end != size || (!checking && !f.seek(start))) return false;
  for (int frame=0; frame<(checking ? h.frames : 1); ++frame) {
    if (checking) validationYield();
    unsigned left = checking ? p.lengths[2*frame] | (unsigned(p.lengths[2*frame+1])<<8) : length;
    unsigned covered = 0, x = 0, y = 0;
    while (left) {
      const unsigned n = left < sizeof(p.chunk) ? left : sizeof(p.chunk);
      if (static_cast<size_t>(f.read(p.chunk, n)) != n) return false;
      left -= n;
      for (unsigned i=0; i<n; ++i) {
        const unsigned token = p.chunk[i];
        unsigned count = token < 128 ? token+1 : 1+((token>>4)&7);
        covered += count;
        if (covered > w*height) return false;
        if (checking) continue;
        const uint16_t color = token < 128 ? 0 : s.colors[1+(token&15)];
        while (count--) {
          s.row[x++] = color;
          if (x==w) { output(y++, s.row, w); x=0; }
        }
      }
    }
    if (covered != w*height) return false;
  }
  return true;
}
}
