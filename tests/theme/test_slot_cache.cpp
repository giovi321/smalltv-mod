// One header slot per picture layer (issue #183, pull request 1).
//
// With the package index of pull request 1 the header of an image (its
// offset, length, size and form) is no longer in RAM: Package reads it from
// the package when a picture's rows are drawn. A one-entry cache misses on
// every row of a screen where pictures overlap, so each image or animation
// layer keeps the header of the file it draws now in a slot of its own
// (Engine::slots(), handed to Assets::blendRow() by render()).
//
// What these tests hold: the reads of a frame (a counting Source), at literal
// numbers; the pixels (against an oracle that composes the layers by hand);
// that a layer finds its own slot; and that a slot is never used for another
// file, another package or a header that cannot be read.
//
// Reads, with the pictures below (rows of at most 6 pixels, so a row is one
// read): resolve() reads the path (1 read per picture layer and render() call);
// an STI1 row is 1 read; an STI2 row is 2 reads (the row's offset and its
// runs); a header is 2 reads (the payload length and the 12 header bytes).
#include "ThemePackage.h"
#include <cassert>
#include <cstring>
#include <functional>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <vector>
using namespace smalltv;

struct Counting : Source {
  std::string data;
  size_t reads = 0, bytes = 0;
  uint32_t size() const override { return data.size(); }
  bool read(uint32_t offset, void* dest, size_t count) override {
    if (offset > data.size() || count > data.size() - offset) return false;
    ++reads;
    bytes += count;
    memcpy(dest, data.data() + offset, count);
    return true;
  }
  void zero() { reads = bytes = 0; }
};
struct Pixels : Display {
  uint16_t data[240 * 240];
  Pixels() { fill(0); }
  void fill(uint16_t value) { for (uint16_t& p : data) p = value; }
  uint8_t glyphColumn(uint8_t, uint8_t) const override { return 0; }   // text draws no ink
  void row(int x, int y, const uint16_t* p, int n) override { for (int i = 0; i < n; ++i) data[y * 240 + x + i] = p[i]; }
};

static void u16(std::string& s, unsigned n) { s += char(n); s += char(n >> 8); }
static void u32(std::string& s, unsigned n) { u16(s, n); u16(s, n >> 16); }

// A picture: its form and its pixels (a function of the position and the seed).
enum Kind { Sti1, Sti1Alpha, Sti2, Sti2Alpha };
struct Pic {
  Kind kind;
  int w, h;
  unsigned seed;
};
static bool hasAlpha(Kind k) { return k == Sti1Alpha || k == Sti2Alpha; }
static uint16_t colorOf(const Pic& p, int x, int y) { return uint16_t((p.seed * 2713 + x * 977 + y * 131 + 0x1234) ^ (x * 40503)); }
static unsigned alphaOf(const Pic& p, int x, int y) {
  if (!hasAlpha(p.kind)) return 255;
  const unsigned a = (p.seed * 37 + x * 53 + y * 29) & 255;
  return (x + y) % 5 == 0 ? 255 : (x + y) % 7 == 0 ? 0 : a;
}
static void pixel(std::string& s, const Pic& p, int x, int y) {
  u16(s, colorOf(p, x, y));
  if (hasAlpha(p.kind)) s += char(alphaOf(p, x, y));
}
static std::string imageBytes(const Pic& p) {
  const bool sti2 = p.kind == Sti2 || p.kind == Sti2Alpha;
  std::string s = sti2 ? "STI2" : "STI1";
  u16(s, p.w); u16(s, p.h);
  s += char(hasAlpha(p.kind) ? 1 : 0);
  s.append(3, '\0');   // STI2: the palette size (0, direct colours) and two zero bytes
  if (!sti2) {
    for (int y = 0; y < p.h; ++y)
      for (int x = 0; x < p.w; ++x) pixel(s, p, x, y);
    return s;
  }
  std::string rows;   // one literal run per row (at most 20 pixels)
  for (int y = 0; y < p.h; ++y) {
    u32(s, rows.size());
    rows += char(0x80 | (p.w - 1));
    for (int x = 0; x < p.w; ++x) pixel(rows, p, x, y);
  }
  return s + rows;
}

// A theme in memory: its files and its layers, in the order given.
struct File {
  std::string path;
  Pic pic;
};
struct Place {   // a layer
  enum Type { Image, Animation, Text } type;
  int x, y;
  std::string source;   // an image's path without ".sti"; an animation's folder
  int w, h, frames;
  Place(Type t, int x_, int y_, const std::string& s, int w_ = 0, int h_ = 0, int f = 1) : type(t), x(x_), y(y_), source(s), w(w_), h(h_), frames(f) {}
};
static std::string manifestOf(const std::vector<Place>& layers) {
  std::string json = R"({"spec":2,"theme":{"id":"slots","name":"Slots","author":"Me","version":"1"},)"
                     R"("display":{"width":240,"height":240,"background":"#000000"},"layers":[)";
  for (size_t i = 0; i < layers.size(); ++i) {
    const Place& l = layers[i];
    if (i) json += ",";
    json += "{\"id\":\"l" + std::to_string(i) + "\",\"x\":" + std::to_string(l.x) + ",\"y\":" + std::to_string(l.y) + ",";
    if (l.type == Place::Text) json += R"("type":"text","size":8,"color":"#ffffff","value":"hi"})";
    else if (l.type == Place::Image) json += "\"type\":\"image\",\"source\":\"" + l.source + "\"}";
    else json += "\"type\":\"animation\",\"width\":" + std::to_string(l.w) + ",\"height\":" + std::to_string(l.h) + ",\"source\":\"" +
                 l.source + "\",\"frames\":" + std::to_string(l.frames) + ",\"fps\":1,\"loop\":true}";
  }
  return json + "]}";
}
static std::string packageOf(const std::vector<Place>& layers, const std::vector<File>& files) {
  std::string s = "STH1";
  u16(s, files.size() + 1); u16(s, 0);
  const std::string manifest = manifestOf(layers);
  u16(s, 10); u32(s, manifest.size()); s += "theme.json" + manifest;
  for (const File& f : files) {
    const std::string image = imageBytes(f.pic);
    u16(s, f.path.size()); u32(s, image.size()); s += f.path + image;
  }
  return s;
}

// The oracle: each 5/6/5 channel is (fg * a + bg * (255 - a) + 127) / 255.
static uint16_t over(uint16_t bg, uint16_t fg, unsigned a) {
  const unsigned b = 255 - a;
  return uint16_t(((((fg >> 11) * a + (bg >> 11) * b + 127) / 255) << 11) |
                  (((((fg >> 5) & 63) * a + ((bg >> 5) & 63) * b + 127) / 255) << 5) |
                  ((fg & 31) * a + (bg & 31) * b + 127) / 255);
}
// What a layer shows: the picture of the file `path` in `files`.
static Pic picOf(const std::vector<File>& files, const std::string& path) {   // a copy: no reference to a temporary path
  for (const File& f : files) if (f.path == path) return f.pic;
  assert(!"no such file");
  return files[0].pic;
}
static std::string pathOf(const Place& l, unsigned frame) {
  if (l.type == Place::Image) return l.source + ".sti";
  char b[16];
  snprintf(b, sizeof(b), "/%03u.png.sti", frame);
  return l.source + b;
}
// The pixel (x, y) of the whole canvas: the background, then the layers in order.
// `frames[i]` is the frame an animation layer i shows.
static uint16_t expected(const std::vector<Place>& layers, const std::vector<File>& files, const std::vector<unsigned>& frames, int x, int y) {
  uint16_t c = 0;   // the theme's background is black
  for (size_t i = 0; i < layers.size(); ++i) {
    const Place& l = layers[i];
    if (l.type == Place::Text) continue;
    const Pic p = picOf(files, pathOf(l, frames[i]));
    const int px = x - l.x, py = y - l.y;
    if (px < 0 || py < 0 || px >= p.w || py >= p.h) continue;
    c = over(c, colorOf(p, px, py), alphaOf(p, px, py));
  }
  return c;
}
// The whole canvas against the oracle inside `area`, and `outside` everywhere else.
static void expectCanvas(const Pixels& d, const std::vector<Place>& layers, const std::vector<File>& files,
                         const std::vector<unsigned>& frames, Rect area, uint16_t outside, const char* what) {
  for (int y = 0; y < 240; ++y)
    for (int x = 0; x < 240; ++x) {
      const bool inside = x >= area.x && x < area.x + area.w && y >= area.y && y < area.y + area.h;
      const uint16_t want = inside ? expected(layers, files, frames, x, y) : outside;
      if (d.data[y * 240 + x] != want) {
        fprintf(stderr, "%s: pixel (%d, %d) is %04x, wanted %04x\n", what, x, y, d.data[y * 240 + x], want);
        assert(!"pixel");
      }
    }
}
static void expectReads(const char* what, const Counting& s, size_t want) {
  if (s.reads != want) fprintf(stderr, "%s: %zu reads, wanted %zu (%zu bytes)\n", what, s.reads, want, s.bytes);
  assert(s.reads == want);
}
static const Rect Canvas(0, 0, 240, 240);

// ---- 1. A hit on the same entry ----
// Four pictures of different sizes and forms, drawn over each other on the
// same rows: rows 0-4 are drawn by all four, 5 by three, 6 by two, 7 by one.
// A one-entry cache describes the picture again whenever the picture changes
// from one layer to the next (25 times in a frame). A slot per layer reads
// each header once: 2 reads a picture on the first frame, none on the next.
static void testHit() {
  const std::vector<File> files = {
      {"p0.png.sti", {Sti1, 3, 5, 1}}, {"p1.png.sti", {Sti1Alpha, 4, 6, 2}},
      {"p2.png.sti", {Sti2, 5, 7, 3}}, {"p3.png.sti", {Sti2Alpha, 6, 8, 4}}};
  const std::vector<Place> layers = {{Place::Image, 0, 0, "p0.png"}, {Place::Image, 1, 0, "p1.png"},
                                     {Place::Image, 2, 0, "p2.png"}, {Place::Image, 3, 0, "p3.png"}};
  Counting source;
  source.data = packageOf(layers, files);
  Package package(source);
  Theme theme;
  std::string error;
  assert(package.load(theme, error));
  const Theme again = theme;
  Engine engine;
  engine.setTheme(std::move(theme), 0);
  const std::vector<Rect> dirty = engine.update(0, nullptr);
  Pixels display;
  source.zero();
  assert(render(engine, dirty, package, display));
  // 4 paths, 8 header reads, and the rows: STI1 11 rows x 1 read, STI2 15 rows x 2 reads.
  expectReads("hit: first frame", source, 4 + 8 + 11 + 30);
  expectCanvas(display, layers, files, {0, 0, 0, 0}, Canvas, 0, "hit: first frame");
  display.fill(0x1111);
  source.zero();
  assert(render(engine, dirty, package, display));
  expectReads("hit: second frame", source, 4 + 11 + 30);   // no header read at all
  expectCanvas(display, layers, files, {0, 0, 0, 0}, Canvas, 0, "hit: second frame");
  source.zero();
  assert(render(engine, dirty, package, display));
  expectReads("hit: third frame", source, 4 + 11 + 30);
  // A new theme for the engine (the same one again) empties every slot: the
  // next frame is a first frame again.
  engine.setTheme(again, 0);
  const std::vector<Rect> fresh = engine.update(0, nullptr);
  source.zero();
  assert(render(engine, fresh, package, display));
  expectReads("hit: first frame after setTheme", source, 4 + 8 + 11 + 30);
  source.zero();
  assert(render(engine, fresh, package, display));
  expectReads("hit: second frame after setTheme", source, 4 + 11 + 30);
}

// ---- 2. A slot refills when its animation changes frame ----
// An animation of three frames of one size and three forms (the sizes of a
// layer's frames are one, so the forms differ: a stale header would read the
// wrong stride or run format), and a still picture drawn over it. The still
// picture's slot stays filled while the animation's refills: 2 reads on a
// frame change, and only the animation's.
static void testRefill() {
  const std::vector<File> files = {
      {"a/000.png.sti", {Sti1, 6, 4, 11}}, {"a/001.png.sti", {Sti1Alpha, 6, 4, 12}}, {"a/002.png.sti", {Sti2Alpha, 6, 4, 13}},
      {"s.png.sti", {Sti1, 3, 4, 14}}};
  const Place animation(Place::Animation, 0, 0, "a", 6, 4, 3);
  const std::vector<Place> layers = {animation, {Place::Image, 3, 0, "s.png"}};
  Counting source;
  source.data = packageOf(layers, files);
  Package package(source);
  Theme theme;
  std::string error;
  assert(package.load(theme, error));
  Engine engine;
  engine.setTheme(std::move(theme), 0);
  Pixels display;
  std::vector<Rect> dirty = engine.update(0, nullptr);
  struct Step { uint32_t at; unsigned frame; size_t reads; } steps[] = {
      {0, 0, 14},      // first draw: both layers describe (2 each), a path and 4 rows each
      {0, 0, 10},      // the same frame again: no header
      {1000, 1, 12},   // frame 1: the animation refills (2), the still picture does not
      {2000, 2, 16},   // frame 2: STI2 with alpha: 2 header reads and 4 rows of 2 reads
      {3000, 0, 12},   // back to frame 0: one slot, one picture at a time: 2 reads again
  };
  for (const Step& step : steps) {
    if (step.at) dirty = engine.update(step.at, nullptr);
    assert(!dirty.empty());
    display.fill(0x2222);
    source.zero();
    assert(render(engine, dirty, package, display));
    const std::string what = "refill: frame " + std::to_string(step.frame) + " at " + std::to_string(step.at);
    expectReads(what.c_str(), source, step.reads);
    // The first two draws are the whole canvas (the background is drawn everywhere); the others only the animation's box.
    const bool whole = dirty[0].w == 240;
    expectCanvas(display, layers, files, {step.frame, 0}, whole ? Canvas : Rect(0, 0, 6, 4), whole ? 0 : 0x2222, what.c_str());
  }
}

// ---- 3. A layer uses its own slot, never another's ----
// Two layers draw the same file at other places, others draw files of other
// sizes in the opposite order of the package, a text layer lies between
// picture layers, and a dirty rectangle clips them. Every pixel is the
// oracle's. (A text layer needs no slot and does not move the others.)
static void testNoMixing() {
  const std::vector<File> files = {   // the package order is the opposite of the layers'
      {"q.png.sti", {Sti2, 8, 3, 21}}, {"r.png.sti", {Sti1, 2, 6, 22}}, {"p.png.sti", {Sti1Alpha, 5, 5, 23}}};
  const std::vector<Place> layers = {{Place::Image, 0, 0, "p.png"}, {Place::Text, 1, 0, ""}, {Place::Image, 2, 1, "q.png"},
                                     {Place::Text, 0, 3, ""},       {Place::Image, 4, 2, "p.png"}, {Place::Image, 1, 1, "r.png"}};
  Counting source;
  source.data = packageOf(layers, files);
  Package package(source);
  Theme theme;
  std::string error;
  assert(package.load(theme, error));
  Engine engine;
  engine.setTheme(std::move(theme), 0);
  const std::vector<Rect> dirty = engine.update(0, nullptr);
  Pixels display;
  const std::vector<unsigned> frames(layers.size(), 0);
  for (int frame = 0; frame < 2; ++frame) {
    display.fill(0x3333);
    assert(render(engine, dirty, package, display));
    expectCanvas(display, layers, files, frames, Canvas, 0, "mixing: whole canvas");
  }
  // A clip: only the pixels inside are drawn, the same ones as above.
  const Rect clips[] = {Rect(3, 1, 4, 3), Rect(0, 4, 9, 2), Rect(5, 0, 1, 8), Rect(2, 2, 1, 1)};
  for (const Rect& clip : clips) {
    display.fill(0x3333);
    assert(render(engine, {clip}, package, display));
    expectCanvas(display, layers, files, frames, clip, 0x3333, "mixing: clip");
  }
  // Each picture layer alone draws the same pixels it draws among the others.
  for (size_t only = 0; only < layers.size(); ++only) {
    if (layers[only].type == Place::Text) continue;
    std::vector<Place> one = layers;
    for (size_t i = 0; i < one.size(); ++i)
      if (i != only) one[i] = {Place::Text, 200, 200, ""};   // a layer that draws nothing here
    Counting alone;
    alone.data = packageOf(one, files);
    Package alonePackage(alone);
    Theme t;
    assert(alonePackage.load(t, error));
    Engine e;
    e.setTheme(std::move(t), 0);
    Pixels a;
    assert(render(e, e.update(0, nullptr), alonePackage, a));
    for (int y = 0; y < 12; ++y)
      for (int x = 0; x < 12; ++x) {
        const Place& l = layers[only];
        const Pic p = picOf(files, pathOf(l, 0));
        const int px = x - l.x, py = y - l.y;
        if (px < 0 || py < 0 || px >= p.w || py >= p.h) continue;
        assert(a.data[y * 240 + x] == over(0, colorOf(p, px, py), alphaOf(p, px, py)));
      }
  }
}

// What render() hands to the provider: a slot for each picture layer, in the
// order of the picture layers, the same slot every frame, none for a text layer.
struct SlotSpy : Assets {
  std::map<AssetHandle, std::set<const AssetSlot*>> seen;   // the slots a handle was drawn with
  size_t slotted = 0, plain = 0;
  AssetHandle resolve(const std::string& path) override {
    if (path == "one.sti") return 1;
    if (path == "two.sti") return 2;
    if (path == "anim/000.png.sti") return 3;
    if (path == "anim/001.png.sti") return 4;
    return InvalidAsset;
  }
  bool row(AssetHandle, int, int, int, uint16_t*, uint8_t*) override { return true; }
  bool blendRow(AssetHandle, int, int, int, uint16_t*) override { ++plain; return true; }
  bool blendRow(AssetHandle handle, AssetSlot& slot, int, int, int, uint16_t*) override {
    ++slotted;
    seen[handle].insert(&slot);
    return true;
  }
};
static void expectCount(const char* what, size_t got, size_t want) {
  if (got != want) fprintf(stderr, "%s: %zu, wanted %zu\n", what, got, want);
  assert(got == want);
}
static Layer pictureLayer(LayerType type, int x, int y, const char* source) {
  Layer l;
  l.type = type;
  l.x = x; l.y = y; l.width = 4; l.height = 2;
  l.content = source;
  if (type == LayerType::Animation) { l.frames = 2; l.fps = 1; l.loop = true; }
  return l;
}
static void testSlotsOfLayers() {
  Theme theme;
  theme.spec = 2;
  Layer text;
  text.type = LayerType::Text; text.x = 0; text.y = 0; text.size = 8; text.content = "x";
  // picture, text, picture, text, animation, picture (the first file again)
  theme.layers = {pictureLayer(LayerType::Image, 0, 0, "one"), text, pictureLayer(LayerType::Image, 10, 0, "two"), text,
                  pictureLayer(LayerType::Animation, 20, 0, "anim"), pictureLayer(LayerType::Image, 30, 0, "one")};
  Engine engine;
  engine.setTheme(std::move(theme), 0);
  SlotSpy spy;
  Pixels display;
  const std::vector<Rect> dirty = engine.update(0, nullptr);
  assert(render(engine, dirty, spy, display));
  assert(render(engine, dirty, spy, display));
  expectCount("slot calls without a slot", spy.plain, 0);
  expectCount("slot calls", spy.slotted, 4 * 2 * 2);   // 4 picture layers x 2 rows x 2 frames
  // The picture layers are 0, 2, 4 and 5: the slots are the first four, in that order.
  expectCount("slots of handle 1 (layers 0 and 5)", spy.seen[1].size(), 2);
  const AssetSlot* first = *spy.seen[1].begin();
  expectCount("slots of handle 2 (layer 2)", spy.seen[2].size(), 1);
  expectCount("slots of handle 3 (layer 4)", spy.seen[3].size(), 1);
  assert(*spy.seen[1].rbegin() == first + 3);
  assert(*spy.seen[2].begin() == first + 1);
  assert(*spy.seen[3].begin() == first + 2);
  assert(reinterpret_cast<const char*>(first + 1) - reinterpret_cast<const char*>(first) == 20);
  // The animation's next frame is drawn with the slot it had.
  expectCount("slots of handle 4 before its frame", spy.seen[4].size(), 0);
  const std::vector<Rect> next = engine.update(1000, nullptr);
  assert(!next.empty() && render(engine, next, spy, display));
  expectCount("slots of handle 4 (the animation's next frame)", spy.seen[4].size(), 1);
  assert(*spy.seen[4].begin() == first + 2);
}

// ---- 4. The bound: a slot for every layer the parser lets in ----
static void testBound() {
  static_assert(sizeof(AssetSlot) == 20, "the slot is 20 bytes: a 16-byte description, its handle and its generation");
  assert(sizeof(AssetSlot) == 20);
  std::vector<File> files;
  std::vector<Place> layers;
  size_t rows = 0;
  for (size_t i = 0; i < MaxLayers; ++i) {
    const std::string name = "m" + std::to_string(i) + ".png";
    const Pic pic = {i % 2 ? Sti1Alpha : Sti1, int(2 + i % 5), int(2 + i % 3), unsigned(30 + i)};
    files.push_back({name + ".sti", pic});
    layers.push_back({Place::Image, int(i % 7), 0, name});
    rows += pic.h;
  }
  Counting source;
  source.data = packageOf(layers, files);
  Package package(source);
  Theme theme;
  std::string error;
  assert(package.load(theme, error));
  assert(theme.layers.size() == MaxLayers);
  Engine engine;
  engine.setTheme(std::move(theme), 0);
  const std::vector<Rect> dirty = engine.update(0, nullptr);
  Pixels display;
  source.zero();
  assert(render(engine, dirty, package, display));
  expectReads("bound: first frame", source, MaxLayers + 2 * MaxLayers + rows);   // a path, a header and the rows of each
  expectCanvas(display, layers, files, std::vector<unsigned>(MaxLayers, 0), Canvas, 0, "bound: first frame");
  source.zero();
  assert(render(engine, dirty, package, display));
  expectReads("bound: second frame", source, MaxLayers + rows);   // every layer has its slot
  // One layer more is refused as before, by the parser.
  layers.push_back({Place::Image, 0, 0, "m0.png"});
  Counting over;
  over.data = packageOf(layers, files);
  Package overPackage(over);
  Theme refused;
  assert(!overPackage.load(refused, error));
  assert(error.find("at most " + std::to_string(MaxLayers) + " layers") != std::string::npos);
}

// ---- 6. A reload: nothing of the old package is used ----
// The same Package object loads another package whose files have the same
// handles (the same paths in the same order), other sizes and other pixels.
static void testReload() {
  const std::vector<Place> layers = {{Place::Image, 0, 0, "x.png"}, {Place::Image, 2, 1, "y.png"}, {Place::Image, 4, 2, "z.png"}};
  const std::vector<File> before = {{"x.png.sti", {Sti1, 4, 4, 41}}, {"y.png.sti", {Sti1Alpha, 5, 3, 42}}, {"z.png.sti", {Sti2, 3, 6, 43}}};
  const std::vector<File> after = {{"x.png.sti", {Sti2Alpha, 7, 2, 44}}, {"y.png.sti", {Sti1, 3, 7, 45}}, {"z.png.sti", {Sti1Alpha, 6, 5, 46}}};
  Counting source;
  source.data = packageOf(layers, before);
  Package package(source);
  Theme theme;
  std::string error;
  assert(package.load(theme, error));
  Engine engine;
  engine.setTheme(std::move(theme), 0);
  Pixels display;
  const std::vector<unsigned> frames(layers.size(), 0);
  assert(render(engine, engine.update(0, nullptr), package, display));
  expectCanvas(display, layers, before, frames, Canvas, 0, "reload: before");
  // Another package behind the same Package object, and a new theme for the engine.
  source.data = packageOf(layers, after);
  Theme other;
  assert(package.load(other, error));
  engine.setTheme(std::move(other), 0);
  display.fill(0x4444);
  assert(render(engine, engine.update(0, nullptr), package, display));
  expectCanvas(display, layers, after, frames, Canvas, 0, "reload: after setTheme");
  // The package loads again behind an engine that is given no new theme (the
  // device always gives one; a slot must not be trusted all the same): same
  // paths, same sizes, the other forms, so every file has its handle and a
  // new length and place.
  const std::vector<File> flipped = {{"x.png.sti", {Sti1Alpha, 7, 2, 47}}, {"y.png.sti", {Sti1Alpha, 3, 7, 48}}, {"z.png.sti", {Sti1, 6, 5, 49}}};
  source.data = packageOf(layers, flipped);
  Theme dropped;
  assert(package.load(dropped, error));
  display.fill(0x4444);
  engine.invalidate();
  assert(render(engine, engine.update(0, nullptr), package, display));
  expectCanvas(display, layers, flipped, frames, Canvas, 0, "reload: no new theme");
}

// ---- 7. A header that cannot be read leaves no slot ----
static void testUnreadableHeader() {
  const std::vector<File> files = {{"a/000.png.sti", {Sti1, 6, 4, 51}}, {"a/001.png.sti", {Sti1Alpha, 6, 4, 52}}, {"a/002.png.sti", {Sti1, 6, 4, 53}}};
  const std::vector<Place> layers = {Place(Place::Animation, 0, 0, "a", 6, 4, 3)};
  Counting source;
  source.data = packageOf(layers, files);
  Package package(source);
  Theme theme;
  std::string error;
  assert(package.load(theme, error));
  Engine engine;
  engine.setTheme(std::move(theme), 0);
  Pixels display;
  assert(render(engine, engine.update(0, nullptr), package, display));   // frame 0: the slot is filled
  const std::string good = source.data;
  const size_t header = source.data.find("a/001.png.sti") + 13;
  for (int i = 0; i < 12; ++i) source.data[header + i] = char(0xee);   // the 12 header bytes of frame 1
  const std::vector<Rect> dirty = engine.update(1000, nullptr);       // frame 1: the slot is to be refilled
  assert(!dirty.empty());
  assert(!render(engine, dirty, package, display));
  assert(!render(engine, dirty, package, display));   // and again: no half-filled slot is trusted
  source.data = good;
  display.fill(0x5555);
  assert(render(engine, dirty, package, display));    // the header reads again: the slot fills
  expectCanvas(display, layers, files, {1}, Rect(0, 0, 6, 4), 0x5555, "unreadable header: recovered");
}

// With a name (hit, refill, mixing, spy, bound, reload, unreadable) it runs only that case.
int main(int argc, char** argv) {
  const struct { const char* name; void (*run)(); } cases[] = {
      {"hit", testHit}, {"refill", testRefill}, {"mixing", testNoMixing}, {"spy", testSlotsOfLayers},
      {"bound", testBound}, {"reload", testReload}, {"unreadable", testUnreadableHeader}};
  int ran = 0;
  for (const auto& c : cases)
    if (argc < 2 || strcmp(argv[1], c.name) == 0) {
      c.run();
      ++ran;
      std::cout << "case " << c.name << " passed\n";
    }
  assert(ran > 0);
  std::cout << "slot cache tests passed\n";
}
