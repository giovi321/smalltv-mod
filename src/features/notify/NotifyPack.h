#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <strings.h>

// One installed animation, stored as glyphs or brightness runs.
namespace notifyPack {
constexpr unsigned MaxFrames = 48;
constexpr size_t MaxBytes = 192 * 1024;
constexpr unsigned MaxWidth = 224, MaxHeight = 176, MaxRuns = 6144, MaxGlyphs = 40;

struct Header {
  uint8_t magic[4];
  char id[16];
  uint8_t frames, ticks;  // 5 ms units
  uint8_t geometry[5];   // width, height, tile width, tile height, glyph count
  uint8_t reserved[27];

  unsigned width() const { return geometry[0]; }
  unsigned height() const { return geometry[1]; }
  unsigned hold() const { return ticks * 5; }
  unsigned tileW() const { return geometry[2]; }
  unsigned tileH() const { return geometry[3]; }
  unsigned glyphs() const { return geometry[4]; }
  unsigned bits() const { return glyphs() <= 4 ? 2 : glyphs() <= 16 ? 4 : 8; }
  unsigned stride() const { return (width()/tileW()*bits()+7)/8; }

  bool valid(size_t bytes, int (*builtIn)(const char*)) const {
    if (bytes > MaxBytes || !frames || hold() < 50 || hold() > 1000) return false;
    if (memcmp(magic, "SAN", sizeof(magic)) || frames > MaxFrames || !width() || !height() ||
        width() > MaxWidth || height() > MaxHeight) return false;
    for (uint8_t byte : reserved) if (byte) return false;
    if (glyphs()) {
      if (glyphs() > MaxGlyphs || tileW() < 4 || tileW() > 8 || tileH() < 4 || tileH() > 8 ||
          width() % tileW() || height() % tileH() ||
          bytes != sizeof(Header) + 9*glyphs() + frames*stride()*(height()/tileH())) return false;
    } else if (tileW() || tileH() || bytes < sizeof(Header) + 3U*frames) return false;
    if (!id[0] || id[15]) return false;
    bool ended = false;
    for (char c : id) {
      if (!c) { ended = true; continue; }
      if (ended || !((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
    }
    return builtIn(id) < 0;  // includes legacy aliases
  }
  bool matches(const char* name) const { return id[0] && !strcasecmp(id, name); }
};
static_assert(sizeof(Header) == 54, "SAN header layout");
constexpr const char* Path = "/notify.sanim";
constexpr const char* Stage = "/notify.tmp";
extern Header installed;

bool room();
bool load(const char* path, Header& result);
void stop();
bool draw(unsigned frame, int x, int y, uint16_t accent);
}
