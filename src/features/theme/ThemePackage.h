#pragma once
#include "ThemeEngine.h"
namespace smalltv {
constexpr uint32_t MaxPackage = 3 * 1024 * 1024;
constexpr size_t MaxEntries = 256;
class Source {
 public:
  virtual ~Source() = default;
  virtual uint32_t size() const = 0;
  virtual bool read(uint32_t offset, void* dest, size_t count) = 0;
  // Called between stretches of a long check (every few rows of an STI2
  // image at load): on the device a yield(), so WiFi and the watchdog are
  // served while a large package is checked.
  virtual void pause() {}
};
// Container: STH1, u16 count, u16 zero; records: u16 path length,
// u32 payload length, ASCII path, payload. All integers little-endian.
// Images start with a 12-byte header: "STI1" or "STI2", u16 width, u16
// height, u8 alpha flag, then 3 zero bytes, except that STI2 keeps its
// palette size (0-16) in the first.
// STI1: row-major RGB565 pixels (plus alpha8 when flag=1).
// STI2 (spec 2 only): the palette, one u32 offset per row into the row
// data, then each row as runs (see walkRow() in ThemePackage.cpp).
// Font (spec 2 only): fonts/<name>.stf, see checkFont() in ThemePackage.cpp.
// What a check of a package (Package::validate()) keeps of its theme: which
// version of the format it is, who it is and the hosts it sends the device
// location to (locationHosts()), not its layers.
struct ThemeSummary {
  uint8_t spec = 1;
  std::string id, name, author, version, hosts;
};
class Package : public Assets {
 public:
  explicit Package(Source& source) : source_(source) {}
  bool load(Theme& theme, std::string& error);
  // load() without keeping the theme, for install, select, the list and the grant: the
  // same verdict and, for a package that is refused, the same text, but the
  // layers are checked one at a time and dropped, so the heap never holds
  // them all. `summary` is the theme's spec, identity and location hosts.
  // Use load() to run a theme: this keeps nothing to draw it with.
  bool validate(ThemeSummary& summary, std::string& error);
  AssetHandle resolve(const std::string& path) override;
  using Assets::row;
  bool row(AssetHandle handle, int y, int x, int count, uint16_t* colors, uint8_t* alpha) override;
  bool blendRow(AssetHandle handle, int y, int x, int count, uint16_t* pixels) override;
  bool blendRow(AssetHandle handle, AssetSlot& slot, int y, int x, int count, uint16_t* pixels) override;
  bool glyphRow(AssetHandle font, uint8_t code, int y, uint8_t* coverage, int& left, int& width) override;
 private:
  // What row() and the blendRow()s all do: reads the pixels of a row and hands
  // them back in `colors`/`alpha`, or, when `pixels` is set, blends them over it.
  // `slot` is the layer's slot when the engine gave one (kept for its next
  // rows), else null: the image is then described again on every call.
  inline bool readRow(AssetHandle handle, AssetSlot* slot, int y, int x, int count, uint16_t* colors, uint8_t* alpha, uint16_t* pixels);
  // What the index keeps in RAM for a file is its payload offset (4 bytes),
  // in package order, and nothing else. An animation's frames are a folder of
  // "NNN.png.sti" files (what assetPath() builds), so the files that follow
  // each other in the package with the same folder and the next number share
  // one Run: the folder's hash, the first number, the count and the position
  // of the first offset. Any other file is a Run of its own with the hash of
  // its whole path. A package whose frames are out of order, or have gaps,
  // just has more Runs (at most 12 bytes for a file, plus its offset).
  // Paths are not held in RAM, and neither is the rest of an image's
  // description: the path stays in the package, just before the payload at
  // `offset`, and slotOf() reads it to confirm a match; the image header and
  // length are read from the package (describe()) when a picture's rows are
  // drawn. The engine keeps that description for each picture layer in the
  // layer's own AssetSlot (Engine::slots()), so it is read once per picture
  // and not on every row.
  struct Run {
    enum Kind : uint8_t { Frames, Image, Manifest, Font };
    uint32_t hash = 0;       // FNV-1a of the folder with its '/', or of the path
    uint16_t slot = 0;       // where the first file's offset is in offsets_
    // Frames: the first frame's number. Font: its first code point in the low
    // byte and its number of glyph records in the high byte, so that
    // glyphRow() knows the range without a read.
    uint16_t first = 0;
    uint16_t count = 1;      // Frames: how many; otherwise 1 (a Font's file is one)
    uint8_t pathLength = 0;  // of every path in the run
    Kind kind = Image;
  };
  // An image as described by its package record: the engine's slot type, so
  // a description is read straight into a layer's slot.
  // While the index is built, a font is an Entry with `compressed` set,
  // for checkFont() and the Run; describe() never gives one back.
  using Entry = AssetSlot;
  static constexpr size_t NoSlot = static_cast<size_t>(-1);
  Source& source_;
  // In blocks: in one vector, a package with many frames needed a block of
  // several KiB.
  BlockList<uint32_t> offsets_;
  BlockList<Run> runs_;
  size_t firstCompressed_ = NoSlot;   // for checkSpec(): an STI2 image or a font
  // What row() and the blendRow() without a slot describe an image into:
  // nothing is kept in it between calls (the engine's slots do that).
  Entry scratch_;
  // Which load of a package this object holds, so that a slot filled for an
  // earlier one is never used (Entry::generation); changes in readIndex().
  uint16_t generation_ = 0;
  // The glyph records glyphRow() read last, in GlyphSlots slots by code
  // point: every row of a text needs the same records again, and reading
  // them was half of a redraw's reads (#31 review). Allocated by loadFonts()
  // when a layer uses a font, so nothing is allocated while drawing (#69
  // review); a package without font layers holds none.
  static constexpr unsigned GlyphSlots = 16;
  struct Glyph {
    uint8_t font = 0, code = 0;   // code 0: an empty slot
    uint8_t left = 0, top = 0, width = 0, rows = 0;
    uint16_t bitmap = 0;
  };
  std::vector<Glyph> glyphs_;
  bool samePath(uint32_t offset, uint8_t pathLength, const std::string& path) const;
  bool checkRows(const Entry& entry) const;
  bool checkFont(const Entry& entry) const;
  bool loadFonts(Theme& theme, std::string& error);
  size_t slotOf(const std::string& path) const;
  const Run* runOf(size_t slot) const;
  bool describe(size_t slot, Entry& entry) const;
  bool findManifest(uint32_t& offset, uint32_t& length) const;
  bool readIndex(std::string& error);
  bool openManifest(uint32_t& offset, uint32_t& length, std::string& error);
  bool checkSpec(uint8_t spec, std::string& error) const;
  bool checkAssets(Theme& theme, std::string& error) const;
  // The checks of one layer that load() makes after its parse (checkAssets(),
  // loadFonts()): the same functions give a package's verdict for any caller.
  bool checkLayerAssets(size_t index, Layer& layer, std::string& error) const;
  bool checkLayerFont(size_t index, Layer& layer, Theme& theme, std::string& error) const;
  class Checks;   // what validate() does with each layer (ThemePackage.cpp)
};
}
