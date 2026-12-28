#include "ThemePackage.h"
#include "ThemeText.h"
#ifdef ARDUINO
#include "config.h"
#endif
#if !defined(ARDUINO) || WITH_THEME
#include <algorithm>
#include <cstring>
#include <utility>
#ifndef ARDUINO
#define PROGMEM
#endif
namespace smalltv {
// The font messages sit in flash on the ESP8266, where a string literal
// would otherwise take RAM (as in ThemeEngine.cpp); the host tests see plain
// arrays.
static const char badBaseline[] PROGMEM = ": font baseline must be 1 to the line height";
static const char fontNeedsSpec2[] PROGMEM = ": font needs \"spec\": 2";
static const char missingFont[] PROGMEM = "].font: missing font: ";
static const char cannotRead[] PROGMEM = ": cannot read";
static const char tooManyFontFiles[] PROGMEM = ": more than 4 fonts in the package, the most a theme can use";
static_assert(MaxFonts == 4, "tooManyFontFiles names the limit");
// Both container formats (STH1 packages, STI1/STI2 images) are little-endian.
static uint16_t u16(const uint8_t* b) { return b[0] | (uint16_t(b[1]) << 8); }
static uint32_t u32(const uint8_t* b) { return u16(b) | (uint32_t(u16(b + 2)) << 16); }
// The package's theme.json entry, read in place for parseTheme().
class EntryManifest : public ManifestSource {
 public:
  EntryManifest(Source& source, uint32_t offset, uint32_t length) : source_(source), offset_(offset), length_(length) {}
  size_t size() const override { return length_; }
  bool read(size_t offset, char* out, size_t count) override {
    return offset <= length_ && count <= length_ - offset && source_.read(offset_ + offset, out, count);
  }
 private:
  Source& source_;
  uint32_t offset_, length_;
};
static uint32_t pathHash(const char* path, size_t length) {
  uint32_t hash = 2166136261u;
  for (size_t i = 0; i < length; ++i) hash = (hash ^ static_cast<unsigned char>(path[i])) * 16777619u;
  return hash;
}
// A frame's path as assetPath() builds it: "<folder>/NNN.png.sti", three
// digits. Gives its number and the length of the folder with its '/'.
static bool frameNumber(const std::string& path, unsigned& number, size_t& folder) {
  static const char tail[] = ".png.sti";
  const size_t length = path.size();
  if (length < 12 || path[length - 12] != '/' || memcmp(path.data() + length - 8, tail, 8)) return false;
  number = 0;
  for (size_t i = length - 11; i < length - 8; ++i) {
    if (path[i] < '0' || path[i] > '9') return false;
    number = number * 10 + (path[i] - '0');
  }
  folder = length - 11;
  return true;
}
// Compares `path` with the path stored in the package just before the
// payload at `offset`. In small pieces: this runs while a frame is drawn,
// when little loop stack is left.
bool Package::samePath(uint32_t offset, uint8_t pathLength, const std::string& path) const {
  if (pathLength != path.size()) return false;
  char piece[16];
  for (size_t at = 0; at < path.size(); at += sizeof(piece)) {
    size_t count = std::min(sizeof(piece), path.size() - at);
    if (!source_.read(offset - pathLength + at, piece, count) || memcmp(piece, path.data() + at, count)) return false;
  }
  return true;
}
// The file's position in package order, or NoSlot if there is none. A frame
// is looked for in the runs of its folder; a run whose hash matches but
// whose path does not (equal hashes) is passed over.
size_t Package::slotOf(const std::string& path) const {
  unsigned number = 0;
  size_t folder = 0;
  const bool frame = frameNumber(path, number, folder);
  const uint32_t hash = frame ? pathHash(path.data(), folder) : pathHash(path.data(), path.size());
  for (size_t i = 0; i < runs_.size(); ++i) {
    const Run& run = runs_[i];
    if (run.hash != hash || run.pathLength != path.size() || (run.kind == Run::Frames) != frame) continue;
    if (frame && (number < run.first || number - run.first >= run.count)) continue;
    const size_t slot = run.slot + (frame ? number - run.first : 0);
    if (samePath(offsets_[slot], run.pathLength, path)) return slot;
  }
  return NoSlot;
}
// The run that holds a file (runs are in package order).
const Package::Run* Package::runOf(size_t slot) const {
  size_t low = 0, high = runs_.size();
  while (low < high) {
    const size_t middle = (low + high) / 2;
    if (runs_[middle].slot <= slot) low = middle + 1; else high = middle;
  }
  if (!low) return nullptr;
  const Run& run = runs_[low - 1];
  return slot < size_t(run.slot) + run.count ? &run : nullptr;
}
// Reads what the index does not keep of a file: the payload length from its
// record and an image's header. The package was checked at load.
bool Package::describe(size_t slot, Entry& e) const {
  const Run* run = runOf(slot);
  if (!run || slot >= offsets_.size()) return false;
  uint8_t b[12];
  e = Entry();
  e.offset = offsets_[slot];
  e.pathLength = run->pathLength;
  if (e.offset < e.pathLength + 4u || !source_.read(e.offset - e.pathLength - 4, b, 4)) return false;
  e.length = u32(b);
  if (run->kind == Run::Manifest) return true;
  if (e.length < 12 || !source_.read(e.offset, b, 12) || memcmp(b, "STI", 3) || (b[3] != '1' && b[3] != '2')) return false;
  e.compressed = b[3] == '2';
  e.width = u16(b + 4);
  e.height = u16(b + 6);
  e.stride = b[8] ? 3 : 2;
  e.palette = e.compressed ? b[9] : 0;
  return true;
}
// Where theme.json's payload is. Out of line, so load() keeps only two
// numbers on its stack while the manifest is parsed.
__attribute__((noinline)) bool Package::findManifest(uint32_t& offset, uint32_t& length) const {
  const size_t slot = slotOf("theme.json");
  Entry manifest;
  if (slot == NoSlot || !describe(slot, manifest)) return false;
  offset = manifest.offset;
  length = manifest.length;
  return true;
}
// Reads and validates an .stheme container's index, then its manifest, then
// cross-checks every image/animation layer's declared source against the
// entries actually present -- filling in an image layer's width/height from
// its asset (an image has no declared size of its own) and rejecting an
// animation whose frames disagree with its declared width/height. Nothing is
// decoded beyond the index: pixel data is read later, by row(), only for the
// rows a dirty rectangle actually needs.
//
// Each phase is its own out-of-line function, so only `candidate` sits under
// the manifest parse: on the ESP8266 that parse needs most of the 4 KiB loop
// stack, and the other phases' locals are dead by then.
bool Package::load(Theme& theme, std::string& error) {
  uint32_t manifestAt = 0, manifestLength = 0;
  if (!openManifest(manifestAt, manifestLength, error)) return false;
  // Parsed straight from the package: a copy of the manifest in RAM could
  // by itself exceed what the ESP8266 has free next to a running theme.
  EntryManifest json(source_, manifestAt, manifestLength);
  Theme candidate;
  if (!parseTheme(json, candidate, error) || !checkSpec(candidate.spec, error) || !checkAssets(candidate, error) ||
      !loadFonts(candidate, error)) return false;
  theme = std::move(candidate);
  error.clear();
  return true;
}
// What validate() does with each layer as its manifest is read: the checks
// that load() makes after its parse, checkLayerAssets() and checkLayerFont(),
// the same functions. load() reports the first fault of its parse, then the
// spec, then the first picture fault, then the first font fault, whatever the
// order of the layers; so the answer of a layer is only kept, and validate()
// gives them in that order when the whole manifest has parsed. A picture fault
// ends the checks (load() stops there too); a font fault ends the font checks.
class Package::Checks : public LayerCheck {
 public:
  explicit Checks(Package& package) : package_(package) {}
  void layer(size_t index, Layer& l, Theme& theme) override {
    if (assetsFailed) return;
    // Both checks write `error` only when they fail: it holds the first font fault until a picture fault
    // (which comes first in load()) replaces it. Every font fault has its text, also a font whose advances could not be read.
    if (!package_.checkLayerAssets(index, l, error)) assetsFailed = true;
    else if (!fontFailed && !package_.checkLayerFont(index, l, theme, error)) fontFailed = true;
  }
  std::string error;
  bool assetsFailed = false, fontFailed = false;
 private:
  Package& package_;
};
__attribute__((noinline)) bool Package::validate(ThemeSummary& summary, std::string& error) {
  uint32_t manifestAt = 0, manifestLength = 0;
  if (!openManifest(manifestAt, manifestLength, error)) return false;
  EntryManifest json(source_, manifestAt, manifestLength);
  Checks checks(*this);
  Theme candidate;   // without layers: parseTheme() drops each one after `checks` has seen it
  if (!parseTheme(json, candidate, error, &checks) || !checkSpec(candidate.spec, error)) return false;
  if (checks.assetsFailed || checks.fontFailed) {
    error.swap(checks.error);
    return false;
  }
  // swap(), not a move: a call, where a move of a string is a sequence of its own.
  summary.spec = candidate.spec;
  summary.id.swap(candidate.id);
  summary.name.swap(candidate.name);
  summary.author.swap(candidate.author);
  summary.version.swap(candidate.version);
  locationHosts(candidate).swap(summary.hosts);
  return true;
}
// The first two steps of a load and of any other check of a package: the
// index, then where theme.json is. In one function so that they cannot differ.
__attribute__((noinline)) bool Package::openManifest(uint32_t& offset, uint32_t& length, std::string& error) {
  if (!readIndex(error)) return false;
  if (!findManifest(offset, length)) {
    assignFlash(error, PSTR("Missing theme.json"));
    return false;
  }
  return true;
}
// One number per load of any package (it wraps after 65,536 loads): a slot filled
// in an earlier load, by this object or another, is not trusted in this one.
static uint16_t loadCount = 0;
__attribute__((noinline)) bool Package::readIndex(std::string& error) {
  offsets_.clear();
  runs_.clear();
  firstCompressed_ = NoSlot;
  generation_ = ++loadCount;
  std::vector<Glyph>().swap(glyphs_);
  assignFlash(error, PSTR("Invalid or truncated .stheme package"));
  uint8_t b[12];
  uint32_t size = source_.size();
  // Header: "STH1" magic, uint16 entry count, uint16 reserved (must be 0).
  if (size < 8 || size > MaxPackage || !source_.read(0, b, 8) || memcmp(b, "STH1", 4) || u16(b + 6)) return false;
  unsigned count = u16(b + 4);
  if (!count || count > MaxEntries) return false;
  offsets_.reserve(count);
  uint32_t pos = 8;
  size_t fonts = 0;
  bool font = false;
  for (unsigned i = 0; i < count; ++i) {
    // Each entry: uint16 path length, uint32 payload length, path bytes,
    // then the payload itself (read lazily, never buffered here).
    if (pos > size || size - pos < 6 || !source_.read(pos, b, 6)) return false;
    unsigned len = u16(b);
    Entry e;
    e.length = u32(b + 2);
    pos += 6;
    if (!len || len > 120 || len > size - pos) return false;
    std::string path(len, '\0');
    if (!source_.read(pos, &path[0], len) || !validPath(path) || slotOf(path) != NoSlot) return false;
    e.pathLength = static_cast<uint8_t>(len);
    pos += len;
    e.offset = pos;
    font = false;
    if (e.length > size - pos) return false;
    if (path == "theme.json") {
      if (e.length == 0 || e.length > MaxManifest) return false;
    } else if (path.compare(0, 6, "fonts/") == 0 && path.size() > 10 && path.compare(path.size() - 4, 4, ".stf") == 0) {
      // A font (spec 2): "STF1" or "STF2", then the line height, baseline, first
      // code point, dense count, fallback, sparse count and two zeros;
      // checkFont() checks the rest. A manifest can use MaxFonts fonts, so
      // a package with more is refused before they are checked: each check
      // reads the whole font (#69 review).
      if (++fonts > MaxFonts) {
        error = path;
        appendFlash(error, tooManyFontFiles);
        return false;
      }
      if (e.length < 12 || !source_.read(pos, b, 12) || (memcmp(b, "STF1", 4) && memcmp(b, "STF2", 4))) return false;
      // The baseline is the ascent, the rows of the line box above it, so 1
      // to the line height. A packer that found no ink above the baseline
      // wrote 0 (#31 review): that gets a message of its own.
      if (!b[5] || b[5] > b[4]) {
        error = path;
        appendFlash(error, badBaseline);
        return false;
      }
      e.compressed = true;
      e.width = b[6];
      e.height = b[7] + b[9];
      font = true;
      if (!checkFont(e)) return false;
    } else {
      // Every non-manifest entry must be a well-formed .sti image: "STI1"
      // (raw pixels) or "STI2" (rows as runs) magic, width/height, an alpha
      // flag that also selects the pixel stride (2 bytes/pixel opaque, 3
      // with an alpha byte), then 3 reserved zero bytes, except that STI2
      // keeps its palette size (0-16) in the first. An STI1 payload length
      // must match width*height*stride exactly; an STI2 image is checked
      // row by row (checkRows()) -- nothing here is inferred, every field is
      // cross-checked.
      if (path.size() < 4 || path.substr(path.size() - 4) != ".sti" || e.length < 12 || !source_.read(pos, b, 12) ||
          memcmp(b, "STI", 3) || (b[3] != '1' && b[3] != '2')) return false;
      e.compressed = b[3] == '2';
      e.width = u16(b + 4);
      e.height = u16(b + 6);
      e.stride = b[8] ? 3 : 2;
      e.palette = e.compressed ? b[9] : 0;
      if (!e.width || e.width > 240 || !e.height || e.height > 240 || b[8] > 1 || (e.compressed ? b[9] > 16 : b[9]) ||
          b[10] || b[11]) return false;
      if (e.compressed ? !checkRows(e) : e.length != 12 + uint32_t(e.width) * e.height * e.stride) return false;
    }
    // Into the index: a frame whose folder and number follow the last
    // frame's joins its run, anything else starts a new one.
    unsigned number = 0;
    size_t folder = 0;
    const bool frame = frameNumber(path, number, folder);
    const uint32_t hash = pathHash(path.data(), frame ? folder : path.size());
    if (e.compressed && firstCompressed_ == NoSlot) firstCompressed_ = offsets_.size();
    bool joined = false;
    if (frame && runs_.size()) {
      Run& last = runs_[runs_.size() - 1];
      // Equal hashes of two folders could join frames of different folders
      // here. That is harmless: slotOf() confirms every match against the
      // path in the package, and passes a run over that does not match.
      if (last.kind == Run::Frames && last.hash == hash && last.pathLength == len && number == unsigned(last.first) + last.count) {
        ++last.count;
        joined = true;
      }
    }
    if (!joined) {
      Run& run = runs_.emplace_back();
      run.hash = hash;
      run.slot = static_cast<uint16_t>(offsets_.size());
      run.first = static_cast<uint16_t>(font ? e.width | e.height << 8 : number);
      run.pathLength = e.pathLength;
      run.kind = frame ? Run::Frames : path == "theme.json" ? Run::Manifest : font ? Run::Font : Run::Image;
    }
    offsets_.push_back(e.offset);
    const uint32_t length = e.length;
    pos += length;
  }
  if (pos != size) return false;
  runs_.shrink_to_fit();
  return true;
}
// STI2 images and fonts need a spec 2 manifest (#31), so a package says
// which firmware it needs. (Firmware up to 3.1.1 refuses any STI2 image, and
// up to 3.3.0 any font, with "Invalid or truncated .stheme package", before
// it reads the manifest.) Every entry counts, also one that no layer uses.
bool Package::checkSpec(uint8_t spec, std::string& error) const {
  if (spec >= 2 || firstCompressed_ == NoSlot) return true;
  const Run* run = runOf(firstCompressed_);
  const bool font = run && run->kind == Run::Font;
  std::string path(run ? run->pathLength : 0, '\0');
  if (!run || !source_.read(offsets_[firstCompressed_] - run->pathLength, &path[0], path.size())) assignFlash(path, font ? PSTR("a font") : PSTR("an image"));
  error = path;
  if (font) appendFlash(error, fontNeedsSpec2);
  else appendFlash(error, PSTR(": STI2 image needs \"spec\": 2"));
  return false;
}
// Assets are validated against the parsed manifest only after parseTheme()
// succeeds, into a `candidate` that only replaces `theme` on full success --
// a package that fails asset validation leaves any previously loaded theme
// untouched.
__attribute__((noinline)) bool Package::checkAssets(Theme& candidate, std::string& error) const {
  for (size_t i = 0; i < candidate.layers.size(); ++i)
    if (!checkLayerAssets(i, candidate.layers[i], error)) return false;
  return true;
}
// "layers[N]<what><path of the frame>". Out of line: the strings of the message
// stay off checkLayerAssets()'s frame.
__attribute__((noinline)) static void assetError(std::string& error, size_t index, const char* what, const Layer& l, unsigned frame) {
  error = "layers[" + std::to_string(index);
  appendFlash(error, what);
  error += assetPath(l, frame);
}
// The pictures of one layer (layer number `index`), against the package: every
// frame must be there, an animation's frames must have the layer's width and
// height, and a picture layer takes its size from its picture. Out of line and
// shared: load() runs it for every layer after the parse (checkAssets()),
// validate() for each layer as the manifest is read, so the two give the same
// answer and the same text.
__attribute__((noinline)) bool Package::checkLayerAssets(size_t index, Layer& l, std::string& error) const {
  if (l.type != LayerType::Image && l.type != LayerType::Animation) return true;
  for (unsigned frame = 0; frame < l.frames; ++frame) {
    Entry e;
    const size_t slot = slotOf(assetPath(l, frame));
    if (slot == NoSlot || !describe(slot, e) || !e.stride) {
      assetError(error, index, PSTR("].source: missing asset: "), l, frame);
      return false;
    }
    if (l.type == LayerType::Image) {
      // A picture is at most 240 on a side (the check in readIndex()), so both fit the layer's bytes.
      l.width = static_cast<uint8_t>(e.width);
      l.height = static_cast<uint8_t>(e.height);
    } else if (l.width != e.width || l.height != e.height) {
      assetError(error, index, PSTR("].source: frame dimensions do not match width/height: "), l, frame);
      return false;
    }
  }
  return true;
}
// An asset handle is a file's position in package order (its slot in
// `offsets_`). The manifest has a handle too but can never be resolved as an
// asset. A font resolves, for glyphRow(); row() refuses it (describe() reads
// no image header from it), and glyphRow() refuses an image.
AssetHandle Package::resolve(const std::string& path) {
  const size_t slot = slotOf(path);
  const Run* run = slot == NoSlot ? nullptr : runOf(slot);
  return run && run->kind != Run::Manifest ? static_cast<AssetHandle>(slot) : InvalidAsset;
}
namespace {
// Reads a package byte by byte through a 64-byte window: row() runs while a
// frame is drawn, when little loop stack is left (a whole 240-pixel row was
// a 720-byte buffer), and one storage read per byte would be slow.
class Reader {
 public:
  Reader(Source& source, uint32_t at, uint32_t end) : source_(source), at_(at), end_(end) {}
  bool byte(uint8_t& out) {
    if (pos_ == len_) {
      if (at_ >= end_) return false;
      len_ = static_cast<uint8_t>(std::min<uint32_t>(sizeof(buf_), end_ - at_));
      if (!source_.read(at_, buf_, len_)) return false;
      at_ += len_;
      pos_ = 0;
    }
    out = buf_[pos_++];
    return true;
  }
  bool pixel(uint8_t stride, uint16_t& color, uint8_t& alpha) {
    uint8_t lo, hi, a = 255;
    if (!byte(lo) || !byte(hi) || (stride == 3 && !byte(a))) return false;
    color = lo | (uint16_t(hi) << 8);
    alpha = a;
    return true;
  }
  bool offset(uint32_t& out) {
    uint8_t b[4];
    for (uint8_t& x : b) if (!byte(x)) return false;
    out = u32(b);
    return true;
  }
  // Where the next byte comes from in the package.
  uint32_t position() const { return at_ - len_ + pos_; }
  // Moves on to `to`, keeping what the window holds when `to` is in it.
  void skipTo(uint32_t to) {
    if (to >= at_ - len_ && to <= at_) {
      pos_ = static_cast<uint8_t>(to - (at_ - len_));
    } else {
      at_ = to;
      len_ = pos_ = 0;
    }
  }
 private:
  Source& source_;
  uint32_t at_, end_;
  uint8_t buf_[64];
  uint8_t len_ = 0, pos_ = 0;
};
// Where the pixels of a row go: handed back as colours and alpha, blended over
// `pixels` (a transparent pixel leaves it alone), or, with all three null,
// nowhere (a check only).
struct RowOut {
  uint16_t* colors;
  uint8_t* alpha;
  uint16_t* pixels;
  void put(int i, uint16_t color, uint8_t a) const {
    if (pixels) {
      if (a) pixels[i] = blend(pixels[i], color, a);
    } else if (colors) {
      colors[i] = color;
      alpha[i] = a;
    }
  }
};
// Walks an STI2 row's runs up to column `stop` and keeps the pixels from `x`
// on, into `out`; with nowhere to put them it only checks them. A run's first byte holds its
// kind in the top two bits and its length minus one in the rest: 00
// transparent (only in an image with alpha), 01 one pixel repeated, 10 that
// many literal pixels; 11 is reserved. With a palette a pixel is an index
// below its size: one byte in a repeat, two per byte in a literal (high
// nibble first, an odd run's unused low nibble 0). A run that goes past the
// row, or data that ends early, fails the row.
bool walkRow(Reader& reader, uint8_t stride, uint8_t palette, int width, const uint16_t* paletteColor,
             const uint8_t* paletteAlpha, int x, int stop, const RowOut& out) {
  for (int px = 0; px < stop;) {
    uint8_t head;
    if (!reader.byte(head)) return false;
    const int kind = head >> 6, length = (head & 63) + 1;
    if (kind == 3 || (kind == 0 && stride != 3) || px + length > width) return false;
    uint16_t color = 0;
    uint8_t a = 0, pair = 0;
    for (int i = 0; i < length; ++i) {
      if (kind == 2 || (kind == 1 && i == 0)) {
        if (!palette) {
          if (!reader.pixel(stride, color, a)) return false;
        } else {
          uint8_t index;
          if (kind == 1) {
            if (!reader.byte(index)) return false;
          } else if (i % 2 == 0) {
            if (!reader.byte(pair) || (i + 1 == length && (pair & 15))) return false;
            index = pair >> 4;
          } else {
            index = pair & 15;
          }
          if (index >= palette) return false;
          if (paletteColor) {
            color = paletteColor[index];
            a = paletteAlpha[index];
          }
        }
      }
      if (px + i >= x && px + i < stop) out.put(px + i - x, color, a);
    }
    px += length;
  }
  return true;
}
}
// An STI2 payload: the 12-byte header, the palette, one u32 offset per row
// (counted from the end of the table), then the rows. Every offset must point
// into the row data without going backwards; rows with equal offsets share
// data. Each distinct row must cover the width exactly without reading past
// the next larger offset (or the end), so row() can trust what it reads.
// This runs at install and at every boot (on the ESP8266 with the watchdog
// on), and also when a package is listed: the table and the rows are each
// read front to back through a 64-byte window, and every 16 rows the check
// pauses for the device. One read per row offset was ~61,000 reads for a
// package of 256 images (#53 review).
bool Package::checkRows(const Entry& e) const {
  const uint32_t table = 12 + uint32_t(e.palette) * e.stride, rows = table + 4u * e.height;
  if (e.length < rows + 1) return false;
  const uint32_t data = e.length - rows;
  Reader offsets(source_, e.offset + table, e.offset + rows);
  Reader runs(source_, e.offset + rows, e.offset + e.length);
  uint32_t start = 0;
  for (uint32_t y = 0; y <= e.height; ++y) {
    if (y % 16 == 0 && y > 0) source_.pause();
    uint32_t at = data;   // after the last row: its limit is the end
    if (y < e.height) {
      if (!offsets.offset(at) || at >= data || at < start) return false;
      if (y > 0 && at == start) continue;   // shares the row above
    }
    if (y > 0) {
      runs.skipTo(e.offset + rows + start);
      if (!walkRow(runs, e.stride, e.palette, e.width, nullptr, nullptr, 0, e.width, RowOut{nullptr, nullptr, nullptr}) ||
          runs.position() > e.offset + rows + at) return false;
    }
    start = at;
  }
  return true;
}
// Reads exactly the `count` pixels of row `y` starting at column `x`. STI1
// rows are raw pixels (RGB565, plus an alpha byte for a transparent asset);
// STI2 rows are runs (see walkRow()). Runs before `x` are skipped.
// The pixels go to `colors`/`alpha`, or, with `pixels` set, are blended over
// it. Inlined into row() and the blendRow()s (an extra call would put a frame of
// its own on the stack of every image row, and its eighth argument another).
// The engine asks for an image row by row, and for the rows of every picture
// layer in turn: with the layer's `slot` the header is read once for each
// picture (and again only when the layer's frame changes). Without one, every
// call describes the image again into `scratch_`.
inline __attribute__((always_inline)) bool Package::readRow(AssetHandle handle, AssetSlot* slot, int y, int x, int count,
                                                            uint16_t* colors, uint8_t* alpha, uint16_t* pixels) {
  const RowOut out{colors, alpha, pixels};
  if (handle >= offsets_.size()) return false;
  const Entry* e = &scratch_;
  if (!slot) {
    if (!describe(handle, scratch_)) return false;
  } else {
    if (slot->handle != handle || slot->generation != generation_) {
      slot->handle = InvalidAsset;   // a failed description leaves the slot empty
      if (!describe(handle, *slot)) return false;
      slot->handle = handle;
      slot->generation = generation_;
    }
    e = slot;
  }
  if (!e->stride || x < 0 || y < 0 || y >= e->height || count < 0 || count > 240 || x + count > e->width) return false;
  if (!e->compressed) {
    const uint32_t at = e->offset + 12 + (uint32_t(y) * e->width + x) * e->stride;
    Reader reader(source_, at, at + uint32_t(count) * e->stride);
    for (int i = 0; i < count; ++i) {
      uint16_t color;
      uint8_t a;
      if (!reader.pixel(e->stride, color, a)) return false;
      out.put(i, color, a);
    }
    return true;
  }
  const uint32_t table = e->offset + 12 + uint32_t(e->palette) * e->stride;
  uint16_t paletteColor[16];
  uint8_t paletteAlpha[16];
  {
    Reader reader(source_, e->offset + 12, table);   // one read: at most 48 bytes
    for (uint8_t i = 0; i < e->palette; ++i) if (!reader.pixel(e->stride, paletteColor[i], paletteAlpha[i])) return false;
  }
  uint8_t b[4];
  if (!source_.read(table + 4u * y, b, 4)) return false;
  Reader reader(source_, table + 4u * e->height + u32(b), e->offset + e->length);
  return walkRow(reader, e->stride, e->palette, e->width, paletteColor, paletteAlpha, x, x + count, out);
}
bool Package::row(AssetHandle handle, int y, int x, int count, uint16_t* colors, uint8_t* alpha) {
  return readRow(handle, nullptr, y, x, count, colors, alpha, nullptr);
}
// The same row, blended over `pixels` as it is read: the engine needs no row
// buffers of its own, which were 720 bytes of the loop stack.
bool Package::blendRow(AssetHandle handle, int y, int x, int count, uint16_t* pixels) {
  return readRow(handle, nullptr, y, x, count, nullptr, nullptr, pixels);
}
// What render() calls: the same, with the layer's slot (see readRow()).
bool Package::blendRow(AssetHandle handle, AssetSlot& slot, int y, int x, int count, uint16_t* pixels) {
  return readRow(handle, &slot, y, x, count, nullptr, nullptr, pixels);
}
// An STF font (spec 2): the 12-byte header (see readIndex()), one 8-byte
// record per dense code point. STF2 adds sorted pairs of a BMP key (u16)
// and the same record. Both sets share one bitmap area. A record
// is a u16 bitmap offset (from the start of the bitmaps), the advance, the
// ink's left and top within the glyph's advance and the line, its width and
// height, and a zero byte; an advance of 0 means no glyph, with all 8 bytes
// zero. A bitmap is 4-bit coverage, two pixels per byte, high nibble first,
// each row on a whole byte with an odd width's unused low nibble 0. The
// bitmaps follow each other in record order, with nothing in between or
// after, so every packer writes the same bytes. Checked whole here, so
// glyphRow() can trust what it reads. Like checkRows(), this runs at
// install, at every load and in the listing: the records and the bitmaps
// are each read front to back through a 64-byte window, and the check
// pauses for the device after every glyph (#69 review). The largest font
// the format allows is about 1,060 reads, and readIndex() lets a package
// carry at most MaxFonts of them.
bool Package::checkFont(const Entry& e) const {
  uint8_t h[12];
  if (!source_.read(e.offset, h, 12)) return false;
  const unsigned height = h[4], first = h[6], count = h[7], fallback = h[8];
  // The baseline, h[5], is checked in readIndex(), with its own message.
  if (height < 6 || height > 96 || first < 32 || !count || first + count > 127 ||
      fallback < first || fallback >= first + count || h[10] || h[11] || e.length < 12 + 8 * count) return false;
  const unsigned sparse = h[9];
  if (h[3] == '2') {
    if (!sparse || sparse > ThemeFont::MaxSparse || first != 32 || count != ThemeFont::DenseCount) return false;
  } else if (sparse) return false;
  const uint32_t bitmaps = 12 + 8 * count + 10 * sparse;
  if (bitmaps > e.length) return false;
  unsigned previous = 127;
  Reader records(source_, e.offset + 12, e.offset + bitmaps);
  Reader bits(source_, e.offset + bitmaps, e.offset + e.length);
  uint32_t at = 0;
  bool hasFallback = false;
  for (unsigned i = 0; i < count + sparse; ++i) {
    if (i > 0) source_.pause();
    if (i >= count) {
      uint8_t key[2];
      if (!records.byte(key[0]) || !records.byte(key[1])) return false;
      const unsigned cp = u16(key);
      if (cp <= previous || (cp >= 0xd800 && cp <= 0xdfff)) return false;
      previous = cp;
    }
    uint8_t g[8];
    for (uint8_t& byte : g) if (!records.byte(byte)) return false;
    const unsigned advance = g[2], left = g[3], top = g[4], width = g[5], rows = g[6], bytes = (width + 1) / 2;
    if (i >= count && !advance) return false;
    if (!width || !rows) {
      // No glyph, or one without ink (a space): no bitmap.
      if (u16(g) || left || top || width || rows || g[7] || advance > 120) return false;
      hasFallback = hasFallback || (first + i == fallback && advance);
      continue;
    }
    if (u16(g) != at || !advance || advance > 120 || left + width > advance || top + rows > height || g[7] ||
        e.length - bitmaps - at < bytes * rows) return false;
    if (width % 2) {
      bits.skipTo(e.offset + bitmaps + at);
      for (unsigned n = 1; n <= bytes * rows; ++n) {
        uint8_t byte;
        if (!bits.byte(byte) || (n % bytes == 0 && (byte & 15))) return false;
      }
    }
    at += bytes * rows;
    if (at > 65535) return false;
    hasFallback = hasFallback || first + i == fallback;
  }
  return hasFallback && e.length == bitmaps + at;
}
// Reads every font a text layer names (fonts/<name>.stf) into the theme:
// the glyph advances the engine lays text out with, and the line height as
// the layer's size. The glyph cache is allocated here too, at load, where a
// failed allocation is an error rather than a reboot in the middle of a draw.
__attribute__((noinline)) bool Package::loadFonts(Theme& candidate, std::string& error) {
  for (size_t i = 0; i < candidate.layers.size(); ++i) {
    auto& l = candidate.layers[i];
    if (l.type != LayerType::Text || !l.font) continue;
    if (glyphs_.empty()) glyphs_.resize(GlyphSlots);
    if (!checkLayerFont(i, l, candidate, error)) return false;
  }
  return true;
}
// The font of one text layer (layer number `index`), against the package: the
// font file must be in it, the layer takes the font's line height as its size,
// and the glyph advances are read, once for each font, at its first layer. (The
// glyph data itself was checked whole when the index was read, readIndex(), for
// every font file in the package.) Out of line and shared with validate(), like
// checkLayerAssets(). A layer with no package font passes.
__attribute__((noinline)) bool Package::checkLayerFont(size_t index, Layer& l, Theme& theme, std::string& error) const {
  if (l.type != LayerType::Text || !l.font) return true;
  ThemeFont& font = theme.fonts[l.font - 1];
  const std::string path = "fonts/" + font.name + ".stf";
  const size_t slot = slotOf(path);
  const Run* run = slot == NoSlot ? nullptr : runOf(slot);
  const uint32_t offset = run ? offsets_[slot] : 0;
  uint8_t h[12];
  if (!run || run->kind != Run::Font || !source_.read(offset, h, 12)) {
    error = "layers[" + std::to_string(index);
    appendFlash(error, missingFont);
    error += path;
    return false;
  }
  l.size = h[4];
  if (!font.advances.empty()) return true;
  font.first = h[6];
  font.fallback = h[8];
  font.sparse = h[9];
  const unsigned count = h[7] + h[9];
  font.advances.assign(count + 2u * h[9], 0);
  Reader reader(source_, offset + 12, offset + 12 + 8u * count + 2u * h[9]);
  auto readByte = [&](uint8_t& value) {
    if (reader.byte(value)) return true;
    error = path;
    appendFlash(error, cannotRead);
    return false;
  };
  for (unsigned i = 0; i < count; ++i) {
    if (i >= h[7]) {
      const unsigned at = count + 2 * (i - h[7]);
      if (!readByte(font.advances[at]) || !readByte(font.advances[at + 1])) return false;
    }
    uint8_t g[8];
    for (uint8_t& byte : g) if (!readByte(byte)) return false;
    font.advances[i] = g[2];
  }
  return true;
}
// Line `y` of glyph `code` as 0-255 coverage (see checkFont()). The packed
// row is read into the start of `coverage` and spread out from the end, so
// no second buffer is needed.
bool Package::glyphRow(AssetHandle handle, uint8_t code, int y, uint8_t* coverage, int& left, int& width) {
  if (handle >= offsets_.size()) return false;
  const Run* run = runOf(handle);
  const unsigned first = run ? run->first & 255 : 0, records = run ? run->first >> 8 : 0;
  if (!run || run->kind != Run::Font || code < first || code >= first + records || glyphs_.empty()) return false;
  const uint32_t offset = offsets_[handle];
  Glyph& g = glyphs_[code % GlyphSlots];
  if (g.code != code || g.font != handle) {
    uint8_t b[8];
    // Sparse entries start at slot 127 and each has a two-byte key before its record.
    const unsigned keys = code >= ThemeFont::FirstSparse ? code - ThemeFont::FirstSparse + 1 : 0;
    if (!source_.read(offset + 12 + 8u * (code - first) + 2u * keys, b, 8)) return false;
    g.font = static_cast<uint8_t>(handle);   // below MaxEntries
    g.code = code;
    g.bitmap = u16(b);
    g.left = b[3];
    g.top = b[4];
    g.width = b[5];
    g.rows = b[6];
  }
  left = g.left;
  width = 0;
  if (y < g.top || y >= g.top + g.rows) return true;
  if (g.width > MaxGlyphWidth) return false;   // the load check allows none; `coverage` has no room for it
  const unsigned bytes = (g.width + 1) / 2;
  const unsigned keys = records > ThemeFont::DenseCount ? records - ThemeFont::DenseCount : 0;
  const uint32_t bitmaps = offset + 12 + 8u * records + 2u * keys;
  if (!source_.read(bitmaps + g.bitmap + (y - g.top) * bytes, coverage, bytes)) return false;
  for (int i = g.width - 1; i >= 0; --i) coverage[i] = (i % 2 ? coverage[i / 2] & 15 : coverage[i / 2] >> 4) * 17;
  width = g.width;
  return true;
}
}
#endif
