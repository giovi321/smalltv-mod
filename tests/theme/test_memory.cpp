// Peak heap of loading a theme package, counted the way the ESP8266 heap
// (umm_malloc) charges it: every allocation takes whole 8-byte blocks plus a
// 4-byte header. Build with -m32 -malign-double so pointers, std::string and
// std::vector have the device's sizes and a double sits on an 8-byte boundary
// as it does there. The device has roughly 6.5 KiB free while a theme runs,
// and listing or installing a theme loads a second one next to it.

// The host build must lay out a double as the ESP8266 does (8-byte aligned);
// plain -m32 uses 4 and every record with a double comes out too small.
struct DoubleLayoutProbe { char c; double d; };
static_assert(sizeof(DoubleLayoutProbe) == 16, "build this test with -m32 -malign-double (tests/theme/run.sh)");

#include "BlockList.h"
#include "ThemeCatalog.h"
#include "ThemeData.h"
#include "ThemeFootprint.h"
#include "ThemeMargin.h"
#include "ThemePackage.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <malloc.h>
#include <map>
#include <new>
#include <string>
#include <vector>
// The Wi-Fi reserve is for the ESP8266 only (the header is empty elsewhere);
// this test models that board.
#define SMALLTV_FAMILY_ESP8266 1
#include "../../src/WifiReserve.h"
#undef SMALLTV_FAMILY_ESP8266
using namespace smalltv;

static size_t live = 0, peak = 0, largest = 0, calls = 0;   // calls: allocations made while counting
static bool counting = false;
static size_t charge(void* p) { return p ? (malloc_usable_size(p) + 4 + 7) / 8 * 8 : 0; }
// What the same allocations cost on the device: umm_malloc charges by the size
// asked for (a 4-byte header, whole 8-byte blocks), where this host's malloc
// rounds up to 16 and so charges a few bytes more here and there. The estimate
// of what the engine adds (ThemeFootprint.h) is held against this count. It
// keeps the sizes asked for in a table of its own (no allocation); an
// allocation made before counting began is not in it and is not subtracted.
static long deviceLive = 0;
static const size_t DeviceSlots = 1 << 16;
static void* const Freed = reinterpret_cast<void*>(1);
static struct { void* p; size_t charged; } deviceSlots[DeviceSlots];
static size_t deviceSlot(void* p) { return (reinterpret_cast<size_t>(p) >> 3) * 2654435761u & (DeviceSlots - 1); }
static void deviceAdd(void* p, size_t requested) {
  // An address freed while nothing counted is still in the table: take it over.
  size_t i = deviceSlot(p), tries = 0;
  while (deviceSlots[i].p && deviceSlots[i].p != p) {
    i = (i + 1) & (DeviceSlots - 1);
    if (++tries == DeviceSlots) abort();
  }
  // A live address is never handed out twice, so one found here is stale: its
  // charge stays in the count as an offset, which the differences ignore.
  if (deviceSlots[i].p != p) {
    i = deviceSlot(p);
    while (deviceSlots[i].p && deviceSlots[i].p != Freed) i = (i + 1) & (DeviceSlots - 1);
  }
  deviceSlots[i].p = p;
  deviceSlots[i].charged = (requested + 4 + 7) / 8 * 8;
  deviceLive += long(deviceSlots[i].charged);
}
static void deviceRemove(void* p) {
  for (size_t i = deviceSlot(p), tries = 0; deviceSlots[i].p && tries < DeviceSlots; i = (i + 1) & (DeviceSlots - 1), ++tries)
    if (deviceSlots[i].p == p) {
      deviceLive -= long(deviceSlots[i].charged);
      deviceSlots[i].p = Freed;
      return;
    }
}
static void* track(void* p, size_t requested) {
  if (counting && p) {
    ++calls;
    live += charge(p);
    if (live > peak) peak = live;
    if (requested > largest) largest = requested;
    deviceAdd(p, requested);
  }
  return p;
}
static void untrack(void* p) {
  if (counting && p) {
    live -= charge(p);
    deviceRemove(p);
  }
}
extern "C" {
void* __real_malloc(size_t);
void* __real_realloc(void*, size_t);
void __real_free(void*);
void* __wrap_malloc(size_t n) { return track(__real_malloc(n), n); }
void __wrap_free(void* p) { untrack(p); __real_free(p); }
void* __wrap_realloc(void* p, size_t n) {
  untrack(p);
  return track(__real_realloc(p, n), n);
}
}
void* operator new(size_t n) {
  void* p = __wrap_malloc(n);
  if (!p) throw std::bad_alloc();
  return p;
}
void operator delete(void* p) noexcept { __wrap_free(p); }
void operator delete(void* p, size_t) noexcept { __wrap_free(p); }

struct FileSource : Source {
  std::string bytes;
  explicit FileSource(const char* path) {
    std::ifstream in(path, std::ios::binary);
    bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  }
  uint32_t size() const override { return bytes.size(); }
  bool read(uint32_t offset, void* out, size_t count) override {
    if (offset > bytes.size() || count > bytes.size() - offset) return false;
    memcpy(out, bytes.data() + offset, count);
    return true;
  }
};

// Both limits come from a real SmallTV-Ultra. With the running theme
// released and the web server holding its 2 KiB upload buffer, the lowest
// free heap seen when an install starts validating was 8,400 bytes (three
// runs); a load must stay well inside that, so the budget leaves 3.3 KiB
// spare. And a load must never need a block so large that a fragmented heap
// cannot supply it: 2340-byte requests failed with 6.6 KiB free but no free
// block above 1.8 KiB.
constexpr size_t LoadPeakBudget = 5120;
constexpr size_t LargestBlockBudget = 1024;
// What a running theme may hold. Without a theme the device has about 9.3 KiB
// free, and on the device a running theme costs about 0.5 KiB more than
// counted here (its open package file and the data fetcher). This budget
// leaves at least 5 KiB free while a theme runs, for the web server's
// requests and for mDNS and WiFi. With 3.8 KiB free, a web request starved
// both and crashed the device. The 5 KiB is a judgement, not a measured limit.
//
// This is a TOTAL: the package's entry index, plus the parsed theme, plus what
// the engine adds. A test that has no package (parseTheme() and an Engine, as
// showUsage() below) counts the theme and the engine, which is the total less
// the index, so it is a lower bound of the total and must stay inside the
// budget too. Setting only what the engine adds (`running` there) against this
// number leaves out the theme, which is most of it (issue #205, item 2).
constexpr size_t RunningBudget = 3840;
// What a loaded theme leaves free on the device, from the host's "running"
// bytes (issue #132). Measured on a plain v3.9.0 image: for nine test packages
// (26x12 up to 32x60 text layers) the free heap after the load plus the host's
// "running" bytes (built with -malign-double, like the device) came to between
// 14,680 and 15,536 B. So a theme leaves about 15 KB minus its running bytes.
// Low and high bound that range, with a little room. This is a model for the
// tie below, not a device guarantee.
//
// Moved for main 5124f57 (an ESTIMATE, not a device read). Since the range
// above was measured, #139 and #141 took buffers off the static RAM: the
// static RAM of env smalltv is 48,288 B on 5124f57 against 57,156 B on
// a210299 (8,868 B less), and the two pull requests measured 8,520 B to
// about 8.9 KB more free heap on a device. The low end takes 8,400 B of that,
// the high end 8,900 B. A probe image (PROBE commit, probeBefore/probeAdd/
// probeAfter in /api/status) reads the real numbers on a device; if they
// differ, move these two.
constexpr size_t DeviceFreeLow = 14600 + 8400;
constexpr size_t DeviceFreeHigh = 15600 + 8900;

// The two sums the checks below make from that model, as functions of their
// inputs only (so testModelArithmetic() can hold them to fixed numbers).
// The free heap at the check before the build: what the device leaves free
// with no theme, less what the loaded theme holds while it runs (the host's
// "running" bytes), plus what the engine then adds (counted as the device
// charges it). Nothing else goes into it.
static long freeHeapAtCheck(size_t deviceFree, size_t running, long added) {
  return long(deviceFree) - long(running) + added;
}
// What a bundled theme leaves free on the device: no engine bytes are added,
// because the theme is already running.
static long bundledLeftFree(size_t deviceFree, size_t running) {
  return long(deviceFree) - long(running);
}
// A bundled theme must leave at least the Wi-Fi reserve (exactly the reserve is enough).
static bool bundledFits(size_t deviceFree, size_t running) {
  return bundledLeftFree(deviceFree, running) >= long(WifiReserveFreeHeap);
}

// A printed line must not read like a pass when a figure is over its budget:
// this says so in words. `used` within `budget` is within; over it, OVER, by how much.
static std::string againstBudget(size_t used, size_t budget) {
  if (used <= budget) return "within the budget of " + std::to_string(budget) + " B, " + std::to_string(budget - used) + " B to spare";
  return "OVER the budget of " + std::to_string(budget) + " B by " + std::to_string(used - budget) + " B";
}

struct NoDisplay : Display {
  uint8_t glyphColumn(uint8_t, uint8_t) const override { return 0x7f; }
  void row(int, int, const uint16_t*, int) override {}
};

// `predicted` is what engineBytes() says the engine will add to a loaded theme
// (ThemeFootprint.h); running - loaded is what it really added.
// `added` is the same, counted as the device charges it (see deviceLive).
struct Usage { size_t peak, loaded, theme, running, largest, predicted; long added; };
// Peak while loading; what a loaded theme holds (the Theme plus the
// package's entry index, which ThemeMode keeps for reading assets); what the
// Theme alone holds; what it holds while it runs (the engine's per-layer
// state and expanded texts too, after a first frame is computed and drawn);
// and the biggest single request (the device needs that much in one
// contiguous block).
static Usage load(const char* path) {
  FileSource source(path);
  assert(!source.bytes.empty());
  Theme theme;
  std::string error;
  Usage usage{};
  live = peak = largest = 0;
  counting = true;
  {
    Package package(source);
    bool ok = package.load(theme, error);
    if (!ok) std::cerr << path << ": " << error << "\n";
    assert(ok);
    usage.loaded = live;
  }
  usage.peak = peak;
  usage.theme = live;
  // Running, the way ThemeMode holds it: the package index for reading
  // assets, and the engine with the theme moved into it.
  live = 0;
  {
    Package package(source);
    Theme loaded;
    assert(package.load(loaded, error));
    usage.predicted = engineBytes(loaded);
    const long deviceAfterLoad = deviceLive;
    Engine engine;
    engine.setTheme(std::move(loaded), 0);
    tm time{};
    time.tm_year = 126; time.tm_mon = 9; time.tm_mday = 23; time.tm_wday = 5; time.tm_yday = 295;
    time.tm_hour = 16; time.tm_min = 15;
    std::vector<Rect> dirty = engine.update(1000, &time);
    NoDisplay display;
    assert(render(engine, dirty, package, display));
    usage.running = live;
    usage.added = deviceLive - deviceAfterLoad;
  }
  usage.largest = largest;
  counting = false;
  return usage;
}

// A package with many files, named like real animation frames. Its index
// must not need one large block (each entry used to take about 40 bytes, so
// a vector of 41 needed 1,640 B in one piece), nor keep every path in RAM
// (another ~45 B each for paths like these), and every handle must still
// read its own file.
static void testManyEntries() {
  const unsigned frames = 64;
  // Paths with the same FNV-1a hash: looking either one up must still find
  // its own file. The first two hash to 0x08cad385; the second two
  // (0x0082b56a) are as long as each other and differ only after their
  // first 16 characters.
  const char* const twins[] = {"c/4a0f5.sti", "c/bec20.sti", "animations/twins/0089db.sti", "animations/twins/047828.sti"};
  const std::string manifest = R"({"spec":1,"theme":{"id":"many","name":"Many","author":"Me","version":"1"},)"
    R"("display":{"width":240,"height":240,"background":"#000000"},"layers":[]})";
  FileSource source("");
  auto u16 = [&](unsigned v) { source.bytes += char(v & 255); source.bytes += char(v >> 8); };
  auto u32 = [&](uint32_t v) { u16(v & 0xffff); u16(v >> 16); };
  auto image = [&](const std::string& path, unsigned pixel) {
    u16(path.size()); u32(14); source.bytes += path;
    source.bytes += "STI1"; u16(1); u16(1); source.bytes += std::string(4, '\0');
    u16(pixel);  // the one pixel identifies the file
  };
  auto frame = [](unsigned i) {
    char path[48];
    snprintf(path, sizeof(path), "animations/snow-showers/%03u.png.sti", i);
    return std::string(path);
  };
  source.bytes = "STH1";
  u16(frames + 5); u16(0);
  u16(10); u32(manifest.size()); source.bytes += "theme.json" + manifest;
  for (unsigned i = 0; i < frames; ++i) image(frame(i), i);
  for (unsigned t = 0; t < 4; ++t) image(twins[t], 1000 * (t + 1));
  Theme theme;
  std::string error;
  live = peak = largest = 0;
  counting = true;
  size_t withIndex = 0;
  {
    Package package(source);
    bool ok = package.load(theme, error);
    if (!ok) std::cerr << "many entries: " << error << "\n";
    assert(ok);
    withIndex = live;
    auto pixel = [&](const std::string& path) {
      AssetHandle handle = package.resolve(path);
      uint16_t color = 0;
      uint8_t alpha = 0;
      assert(handle != InvalidAsset && package.row(handle, 0, 0, 1, &color, &alpha));
      return color;
    };
    for (unsigned i : {0u, 31u, 63u}) assert(pixel(frame(i)) == i);
    for (unsigned t = 0; t < 4; ++t) assert(pixel(twins[t]) == 1000 * (t + 1));
    assert(package.resolve("c/00000.sti") == InvalidAsset && package.resolve("animations/snow-showers/064.png.sti") == InvalidAsset);
  }
  const size_t perEntry = (withIndex - live) / (frames + 5);
  counting = false;
  if (largest > LargestBlockBudget) fprintf(stderr, "%u entries: largest block %zu B\n", frames + 5, largest);
  assert(largest <= LargestBlockBudget);
  if (perEntry > 24) fprintf(stderr, "package index: %zu B per entry\n", perEntry);
  assert(perEntry <= 24);
}

// ---- Packages with runs of numbered frames ----------------------------------
//
// An animation is a folder of "NNN.png.sti" frames. The index keeps one small
// record per run of consecutive frames and a few bytes per frame, not a
// 20-byte record per file: the weather room's 216 files held 4.4 KB of index
// and an install of it ran out of heap. These tests build packages in
// memory, with made-up folder names.
struct File {
  std::string path;
  unsigned id;       // every pixel of the image is id + its position
  unsigned w, h;
  bool alpha;
  File(const std::string& p, unsigned i, unsigned width = 1, unsigned height = 1, bool a = false)
      : path(p), id(i), w(width), h(height), alpha(a) {}
};
static std::string frameName(const std::string& folder, unsigned n, const char* ext = ".png.sti") {
  char tail[24];
  snprintf(tail, sizeof(tail), "/%03u%s", n, ext);
  return folder + tail;
}
static void put16(std::string& s, unsigned v) { s += char(v & 255); s += char(v >> 8 & 255); }
static void put32(std::string& s, uint32_t v) { put16(s, v & 0xffff); put16(s, v >> 16); }
static const char* const MemoryManifest = R"({"spec":1,"theme":{"id":"runs","name":"Runs","author":"Me","version":"1"},)"
  R"("display":{"width":240,"height":240,"background":"#000000"},"layers":[]})";
// The container, in the order of `files`; the manifest comes first.
static std::string buildPackage(const std::vector<File>& files) {
  std::string out = "STH1";
  put16(out, files.size() + 1);
  put16(out, 0);
  const std::string manifest = MemoryManifest;
  put16(out, 10); put32(out, manifest.size()); out += "theme.json" + manifest;
  for (const File& f : files) {
    std::string image = "STI1";
    put16(image, f.w); put16(image, f.h);
    image += char(f.alpha ? 1 : 0);
    image.append(3, '\0');
    for (unsigned i = 0; i < f.w * f.h; ++i) {
      put16(image, f.id + i);
      if (f.alpha) image += char((f.id + i) & 255);
    }
    put16(out, f.path.size()); put32(out, image.size()); out += f.path + image;
  }
  return out;
}
// Every file resolves to its own handle and reads its own pixels (first and
// last), and nothing outside the package resolves.
static void checkFiles(Package& package, const std::vector<File>& files, const char* what) {
  std::vector<AssetHandle> seen;
  seen.reserve(files.size());
  for (const File& f : files) {
    AssetHandle handle = package.resolve(f.path);
    if (handle == InvalidAsset) fprintf(stderr, "%s: %s does not resolve\n", what, f.path.c_str());
    assert(handle != InvalidAsset);
    for (AssetHandle other : seen) assert(other != handle);
    seen.push_back(handle);
    uint16_t color[2] = {0, 0};
    uint8_t alpha[2] = {7, 7};
    const unsigned last = f.w * f.h - 1;
    bool ok = package.row(handle, 0, 0, 1, color, alpha) && color[0] == f.id && alpha[0] == (f.alpha ? (f.id & 255) : 255) &&
              package.row(handle, f.h - 1, f.w - 1, 1, color + 1, alpha + 1) && color[1] == uint16_t(f.id + last) &&
              alpha[1] == (f.alpha ? ((f.id + last) & 255) : 255);
    if (!ok) fprintf(stderr, "%s: %s reads the wrong bytes\n", what, f.path.c_str());
    assert(ok);
    assert(!package.row(handle, f.h, 0, 1, color, alpha) && !package.row(handle, 0, 0, f.w + 1, color, alpha));
  }
}
static bool loads(const std::vector<File>& files, std::string* error = nullptr) {
  FileSource source("");
  source.bytes = buildPackage(files);
  Package package(source);
  Theme theme;
  std::string message;
  bool ok = package.load(theme, message);
  if (error) *error = message;
  return ok;
}
static void loadAndCheck(const std::vector<File>& files, const char* what) {
  FileSource source("");
  source.bytes = buildPackage(files);
  Package package(source);
  Theme theme;
  std::string error;
  bool ok = package.load(theme, error);
  if (!ok) fprintf(stderr, "%s: %s\n", what, error.c_str());
  assert(ok);
  checkFiles(package, files, what);
}
static void addFolder(std::vector<File>& files, const std::string& folder, unsigned frames, unsigned* id) {
  for (unsigned n = 0; n < frames; ++n) files.push_back(File(frameName(folder, n), (*id)++));
}
// The weather room's shape: 22 folders of 3 to 24 frames, five single
// images and the manifest, 216 files.
static std::vector<File> roomShape() {
  const struct { const char* folder; unsigned frames; } folders[] = {
    {"animations/moon", 8}, {"animations/fog", 8}, {"animations/showers", 8}, {"animations/snow-showers", 8},
    {"animations/snow", 10}, {"animations/snow-heavy", 10}, {"animations/cloud-big", 16},
    {"animations/cloud-second", 16}, {"animations/cloud-small", 16}, {"animations/fire", 16},
    {"animations/cat-desk", 24}, {"animations/cat-asleep", 8}, {"animations/cat-front", 8},
    {"animations/cat-window", 8}, {"animations/cat-floor", 8}, {"animations/cat-under", 8},
    {"animations/thunder", 6}, {"animations/leaves", 6}, {"animations/rain-light", 5},
    {"animations/rain", 5}, {"animations/rain-heavy", 5}, {"animations/moonlight", 3}};
  std::vector<File> files;
  unsigned id = 100;
  files.push_back(File("images/room.png.sti", id++));
  files.push_back(File("images/sun.png.sti", id++));
  for (const auto& f : folders) addFolder(files, f.folder, f.frames, &id);
  for (const char* name : {"images/dark.png.sti", "images/lamp.png.sti", "images/window.png.sti"}) files.push_back(File(name, id++));
  return files;
}

// 216 files in the weather room's shape: the index must stay small and in
// small blocks, and every handle must read its own file.
static void testRunsMemory() {
  const std::vector<File> files = roomShape();
  assert(files.size() == 215);   // plus the manifest: 216
  FileSource source("");
  source.bytes = buildPackage(files);
  Theme theme;
  std::string error;
  live = peak = largest = 0;
  counting = true;
  size_t withIndex = 0, largestLoad = 0, loadPeak = 0;
  {
    Package package(source);
    bool ok = package.load(theme, error);
    if (!ok) fprintf(stderr, "room shape: %s\n", error.c_str());
    assert(ok);
    withIndex = live;
    largestLoad = largest;
    loadPeak = peak;
    checkFiles(package, files, "room shape");
  }
  const size_t index = withIndex - live;
  counting = false;
  printf("216 files: load peak %zu B, index %zu B, largest block %zu B\n", loadPeak, index, largestLoad);
  fflush(stdout);   // the line must survive a failing assertion below
  if (index > 1600 || largestLoad > LargestBlockBudget)
    fprintf(stderr, "216 files: index %zu B (budget 1600), largest block %zu B\n", index, largestLoad);
  assert(index <= 1600);
  assert(largestLoad <= LargestBlockBudget);
}

// Odd packages: every one of them loads, and every file reads its own bytes.
static void testRunsOddCases() {
  unsigned id = 500;
  std::vector<File> files;
  // Gaps in the numbering, and a folder with one frame.
  for (unsigned n : {0u, 1u, 2u, 5u, 6u, 9u}) files.push_back(File(frameName("animations/gaps", n), id++));
  files.push_back(File(frameName("animations/solo", 0), id++));
  loadAndCheck(files, "gaps and one frame");
  {
    FileSource source("");
    source.bytes = buildPackage(files);
    Package package(source);
    Theme theme;
    std::string error;
    assert(package.load(theme, error));
    for (unsigned n : {3u, 4u, 7u, 8u, 10u}) assert(package.resolve(frameName("animations/gaps", n)) == InvalidAsset);
    assert(package.resolve(frameName("animations/solo", 1)) == InvalidAsset);
    assert(package.resolve(frameName("animations/other", 0)) == InvalidAsset);
    assert(package.resolve("animations/gaps/000.png") == InvalidAsset && package.resolve("animations/gaps") == InvalidAsset);
  }
  // Out of order: backwards, shuffled, and two folders taking turns.
  files.clear();
  for (unsigned n = 6; n-- > 0;) files.push_back(File(frameName("animations/back", n), id++));
  for (unsigned n : {3u, 0u, 4u, 1u, 2u}) files.push_back(File(frameName("animations/shuffled", n), id++));
  for (unsigned n = 0; n < 5; ++n) {
    files.push_back(File(frameName("animations/turn-a", n), id++));
    files.push_back(File(frameName("animations/turn-b", n), id++));
  }
  loadAndCheck(files, "out of order");
  // Names that look nearly like frames, and mixed extensions in one folder.
  files.clear();
  files.push_back(File(frameName("animations/mixed", 0), id++));
  files.push_back(File(frameName("animations/mixed", 1, ".jpg.sti"), id++));
  files.push_back(File(frameName("animations/mixed", 1), id++));
  files.push_back(File(frameName("animations/mixed", 2, ".gif.sti"), id++));
  files.push_back(File(frameName("animations/mixed", 2), id++));
  files.push_back(File("animations/mixed/0003.png.sti", id++));    // four digits
  files.push_back(File("animations/mixed/04.png.sti", id++));      // two digits
  files.push_back(File("animations/mixed/005.sti", id++));         // no .png
  files.push_back(File("animations/mixed/a06.png.sti", id++));     // a letter
  files.push_back(File("animations/mixed/007.PNG.sti", id++));     // other case
  files.push_back(File("007.png.sti", id++));                      // no folder
  files.push_back(File("animations/mixed/sub/000.png.sti", id++));  // a folder inside
  files.push_back(File(frameName("animations/mixed", 3), id++));
  loadAndCheck(files, "mixed names");
  // Folders whose names differ in length, with numbers that follow on.
  files.clear();
  files.push_back(File(frameName("animations/q", 0), id++));
  files.push_back(File(frameName("animations/qq", 1), id++));
  files.push_back(File(frameName("animations/qqq", 2), id++));
  files.push_back(File(frameName("animations/qq", 2), id++));
  files.push_back(File(frameName("animations/q", 1), id++));
  loadAndCheck(files, "folders of different lengths");
  // Images of different sizes, with and without alpha, in one run.
  files.clear();
  files.push_back(File(frameName("animations/sizes", 0), id++, 3, 2));
  files.push_back(File(frameName("animations/sizes", 1), id++, 1, 5, true));
  files.push_back(File(frameName("animations/sizes", 2), id++, 4, 4, true));
  files.push_back(File(frameName("animations/sizes", 3), id++, 2, 7));
  loadAndCheck(files, "sizes");
  // 256 files (the limit), and 255 frames backwards: one run each, which
  // must still cost no more than a record per file.
  files.clear();
  for (unsigned f = 0; f < 8; ++f) addFolder(files, "animations/full-" + std::to_string(f), 31, &id);
  files.push_back(File("images/last.png.sti", id++));
  assert(files.size() == 249);
  while (files.size() < 255) files.push_back(File("images/pad-" + std::to_string(files.size()) + ".png.sti", id++));
  loadAndCheck(files, "256 files");
  {
    std::vector<File> more = files;
    more.push_back(File("images/one-too-many.png.sti", id++));
    assert(!loads(more));
  }
  files.clear();
  for (unsigned f = 0; f < 8; ++f)
    for (unsigned n = 31; n-- > 0;) files.push_back(File(frameName("animations/rev-" + std::to_string(f), n), id++));
  FileSource source("");
  source.bytes = buildPackage(files);
  Theme theme;
  std::string error;
  live = peak = largest = 0;
  counting = true;
  size_t withIndex = 0;
  {
    Package package(source);
    assert(package.load(theme, error));
    withIndex = live;
    checkFiles(package, files, "backwards");
  }
  const size_t perFile = (withIndex - live) / (files.size() + 1);
  counting = false;
  if (perFile > 24) fprintf(stderr, "backwards frames: %zu B per file\n", perFile);
  assert(perFile <= 24);
  // Names at the 120-byte limit: a frame, a plain image, and one over.
  files.clear();
  const std::string folder = std::string(120 - 12, 'f');
  assert(frameName(folder, 0).size() == 120);
  files.push_back(File(frameName(folder, 0), id++));
  files.push_back(File(frameName(folder, 1), id++));
  files.push_back(File(std::string(120 - 4, 'p') + ".sti", id++));
  loadAndCheck(files, "120-byte names");
  files.push_back(File(frameName(std::string(109, 'g'), 0), id++));   // 121 bytes
  assert(!loads(files));
  // Folders whose names have the same FNV-1a hash, with the same length and
  // with different lengths: found here by search, then mixed so that
  // neither folder's frames follow its own.
  for (bool sameLength : {true, false}) {
    std::string twinA, twinB;
    std::map<uint32_t, std::vector<std::string>> seen;
    for (unsigned i = 0; twinA.empty(); ++i) {
      char name[40];
      snprintf(name, sizeof(name), sameLength ? "animations/t%08u" : "animations/t%u", i);
      uint32_t hash = 2166136261u;
      for (const char* c = name; *c; ++c) hash = (hash ^ static_cast<unsigned char>(*c)) * 16777619u;
      for (const std::string& other : seen[hash])
        if (twinA.empty() && (other.size() == strlen(name)) == sameLength) {
          twinA = other;
          twinB = name;
        }
      seen[hash].push_back(name);
    }
    files.clear();
    files.push_back(File(frameName(twinA, 0), id++));
    files.push_back(File(frameName(twinB, 1), id++));
    files.push_back(File(frameName(twinA, 1), id++));
    files.push_back(File(frameName(twinB, 0), id++));
    files.push_back(File(frameName(twinB, 2), id++));
    files.push_back(File(frameName(twinA, 2), id++));
    loadAndCheck(files, sameLength ? "equal folder hashes" : "equal folder hashes, different lengths");
  }
}

// A name twice is refused, wherever the two are.
static void testRunsDuplicates() {
  std::vector<File> files = {File(frameName("animations/d", 0), 1), File(frameName("animations/d", 1), 2)};
  assert(loads(files));
  std::vector<File> twice = files;
  twice.push_back(File(frameName("animations/d", 1), 3));            // the last frame again
  assert(!loads(twice));
  twice = files;
  twice.push_back(File(frameName("animations/d", 0), 3));            // an earlier frame
  assert(!loads(twice));
  twice = files;
  twice.push_back(File(frameName("animations/e", 0), 3));
  twice.push_back(File(frameName("animations/d", 1), 4));            // after another folder
  assert(!loads(twice));
  twice = files;
  twice.push_back(File(frameName("animations/d", 5), 3));
  twice.push_back(File(frameName("animations/d", 5), 4));           // a lone frame twice
  assert(!loads(twice));
  twice = {File("images/a.png.sti", 1), File("images/a.png.sti", 2)};
  assert(!loads(twice));
  std::string error;
  twice = {File("theme.json", 1)};
  assert(!loads(twice, &error));                                    // a second manifest
}

// Asking again for the rows of one image must not read its header again:
// the engine asks row by row, and a flash read costs time.
struct ReadCount : Source {
  FileSource inner;
  size_t reads = 0;
  explicit ReadCount(const std::string& bytes) : inner("") { inner.bytes = bytes; }
  uint32_t size() const override { return inner.size(); }
  bool read(uint32_t offset, void* out, size_t count) override {
    ++reads;
    return inner.read(offset, out, count);
  }
};
static void testRunsRowReads() {
  std::vector<File> files;
  for (unsigned n = 0; n < 4; ++n) files.push_back(File(frameName("animations/rows", n), 40 * n, 3, 6));
  ReadCount source(buildPackage(files));
  Package package(source);
  Theme theme;
  std::string error;
  assert(package.load(theme, error));
  AssetHandle handle = package.resolve(frameName("animations/rows", 2));
  assert(handle != InvalidAsset);
  uint16_t color[3];
  uint8_t alpha[3];
  // With the layer's slot (what render() passes): the header is read with the
  // first row, and the rows after it take one read each.
  AssetSlot slot;
  for (unsigned y = 0; y < 6; ++y) {
    source.reads = 0;
    uint16_t pixels[3] = {0, 0, 0};
    assert(package.blendRow(handle, slot, y, 0, 3, pixels) && pixels[0] == 80 + 3 * y);
    const size_t want = y ? 1 : 3;   // the length and the 12 header bytes, then the row
    if (source.reads != want) fprintf(stderr, "row %u of the same image: %zu reads, wanted %zu\n", y, source.reads, want);
    assert(source.reads == want);
  }
  // Without a slot nothing is kept: every row describes the image again (2 reads, then the row).
  for (unsigned y = 1; y < 6; ++y) {
    source.reads = 0;
    assert(package.row(handle, y, 0, 3, color, alpha) && color[0] == 80 + 3 * y);
    if (source.reads != 3) fprintf(stderr, "row %u without a slot: %zu reads\n", y, source.reads);
    assert(source.reads == 3);
  }
  // Another image in between: it still reads its own rows, with its own slot.
  AssetHandle other = package.resolve(frameName("animations/rows", 3));
  AssetSlot otherSlot;
  uint16_t pixels[3] = {0, 0, 0};
  assert(package.blendRow(other, otherSlot, 5, 0, 3, pixels) && pixels[2] == 120 + 17);
  assert(package.blendRow(handle, slot, 5, 0, 3, pixels) && pixels[2] == 80 + 17);
  source.reads = 0;
  assert(package.blendRow(other, otherSlot, 4, 0, 3, pixels) && package.blendRow(handle, slot, 4, 0, 3, pixels));
  assert(source.reads == 2);   // each slot kept its image: the rows only
  // Loading another package into the same Package starts with no memory of
  // the first: the same handle now reads the new package's image, and a slot
  // that was filled before the load is not trusted.
  // An extra file first moves everything by one position.
  for (File& f : files) f.id += 1000;
  files.insert(files.begin(), File("images/extra.png.sti", 7, 2, 2));
  source.inner.bytes = buildPackage(files);
  assert(package.load(theme, error));
  assert(package.row(handle, 0, 0, 3, color, alpha) && color[0] == 1040);   // slot 3 is now frame 1
  assert(package.blendRow(handle, slot, 0, 0, 3, pixels) && pixels[0] == 1040);
}

// BlockList: the vector subset the engine uses, without one large block.
static void testBlockList() {
  BlockList<int> numbers;
  assert(numbers.size() == 0);
  numbers.reserve(40);
  assert(numbers.size() == 0);
  for (int i = 0; i < 40; ++i) numbers.push_back(i);
  assert(numbers.size() == 40 && numbers[0] == 0 && numbers[39] == 39);
  int expected = 0;
  for (int n : numbers) assert(n == expected++);
  assert(expected == 40);
  const BlockList<int>& constant = numbers;
  expected = 0;
  for (const int& n : constant) assert(n == expected++);
  numbers[5] = 50;
  BlockList<int> copy(numbers);
  assert(copy.size() == 40 && copy[5] == 50 && copy[39] == 39);
  copy.assign(3, 7);
  assert(copy.size() == 3 && copy[0] == 7 && copy[2] == 7 && numbers.size() == 40);
  copy = numbers;
  assert(copy.size() == 40 && copy[5] == 50);
  BlockList<int> moved(std::move(copy));
  assert(moved.size() == 40 && moved[39] == 39);
  BlockList<int> grown;
  int& made = grown.emplace_back();
  made = 9;
  assert(grown.size() == 1 && grown[0] == 9 && &grown[0] == &made);
  BlockList<int> listed = {1, 2, 3};
  assert(listed.size() == 3 && listed[2] == 3);
  listed = {4, 5};
  assert(listed.size() == 2 && listed[0] == 4 && listed[1] == 5);

  // A list built without a reserve ends in a full-size block; shrinking it
  // when the list is complete gives the unused space back.
  live = 0;
  counting = true;
  {
    BlockList<uint32_t> offsets;
    for (uint32_t i = 0; i < 10; ++i) offsets.push_back(i);
    const size_t before = live;
    offsets.shrink_to_fit();
    if (live >= before || live > 10 * sizeof(uint32_t) + 32)
      fprintf(stderr, "shrink_to_fit: %zu B before, %zu B after\n", before, live);
    assert(live < before && live <= 10 * sizeof(uint32_t) + 32);
    assert(offsets.size() == 10);
    for (uint32_t i = 0; i < 10; ++i) assert(offsets[i] == i);
    offsets.push_back(10);   // still a list: it just grows the last block
    assert(offsets.size() == 11 && offsets[10] == 10 && offsets[9] == 9);
    BlockList<uint32_t> empty;
    empty.shrink_to_fit();
    assert(empty.size() == 0);
    BlockList<uint32_t> several;
    for (uint32_t i = 0; i < 400; ++i) several.push_back(i);
    several.shrink_to_fit();
    for (uint32_t i = 0; i < 400; ++i) assert(several[i] == i);
  }
  counting = false;

  // A full theme's worth of layers: elements never move, and no single
  // request is larger than the budget, however many layers there are.
  live = peak = largest = 0;
  counting = true;
  {
    BlockList<Layer> layers;
    layers.reserve(MaxLayers);
    Layer first;
    first.content = "first";
    layers.push_back(first);
    const Layer* address = &layers[0];
    for (size_t i = 1; i < MaxLayers; ++i) layers.push_back(Layer());
    assert(&layers[0] == address && layers[0].content == "first" && layers.size() == MaxLayers);
  }
  counting = false;
  if (largest > LargestBlockBudget) fprintf(stderr, "BlockList<Layer>: largest block %zu B\n", largest);
  assert(largest <= LargestBlockBudget);

  // With the count reserved, a short list takes what its elements need, not
  // whole blocks: two blocks (4 + 1 layers) plus the small block index and
  // per-allocation headers, well under two full blocks (8 layers).
  live = 0;
  counting = true;
  {
    BlockList<Layer> five;
    five.reserve(5);
    for (int i = 0; i < 5; ++i) five.push_back(Layer());
    size_t kept = live;
    if (kept > 5 * sizeof(Layer) + 64) fprintf(stderr, "five layers keep %zu B, sizeof(Layer) %zu\n", kept, sizeof(Layer));
    assert(kept <= 5 * sizeof(Layer) + 64 && kept < 2 * BlockList<Layer>::PerBlock * sizeof(Layer));
  }
  counting = false;
}

// The listing reads the theme index one entry at a time, next to the running
// theme and the reply it builds: reading 16 entries and an over-long line
// must take no more heap than reading one entry, and no large block.
static size_t indexPeak(const std::string& text) {
  FileSource index("/dev/null");
  index.bytes = text;
  live = peak = largest = 0;
  counting = true;
  {
    ThemeIndexReader reader(index);
    InstalledTheme entry;
    while (reader.next(entry) != IndexEntry::End) {}
  }
  counting = false;
  return peak;
}
static void testThemeIndex() {
  InstalledTheme longest;
  longest.id = std::string(48, 'x');
  longest.name = std::string(96, '"');
  longest.author = std::string(96, '\\');
  longest.version = std::string(32, '"');
  longest.bytes = 4294967295u;
  longest.valid = true;
  const std::string line = themeIndexLine(longest);
  const size_t one = indexPeak(line);
  // A line far over MaxIndexLine and its strings over 96 bytes, then 16 of
  // the longest entries; the whole stays within MaxIndexBytes, or nothing
  // would be read at all.
  std::string many = "{\"revision\":1,\"id\":\"" + std::string(2000, 'n') + "\"}\n";
  for (int i = 0; i < 16; ++i) many += line;
  assert(many.size() <= MaxIndexBytes);
  const size_t sixteen = indexPeak(many);
  if (sixteen > one || largest > LargestBlockBudget)
    fprintf(stderr, "theme index: peak %zu B for one entry, %zu B for 16 and a long line, largest block %zu B\n", one, sixteen, largest);
  assert(sixteen <= one && largest <= LargestBlockBudget);
}

// The list (GET /api/themes) of 16 themes. 3.2.0 held it in one document
// (about 3.2 KB on the device with 16 short entries) and built the reply in
// one string next to it; the device ran out of heap there after a row of
// installs (issue #63). Held as ListedThemes the list takes at most half of
// that document with short fields like the device's, less than it with the
// longest fields the limits allow, and never a block over 512 B; writing the
// reply in pieces takes no heap. Every field differs between the themes, as
// on a device: the document keeps only one copy of equal strings.
struct CountingSink : Sink {
  size_t bytes = 0;
  bool write(const char*, size_t count) override {
    bytes += count;
    return true;
  }
};
struct ListUsage { size_t document, held, heldLargest, writing, writingLargest, bytes; };
static ListUsage listUsage(size_t idLength, size_t nameLength, size_t versionLength, size_t errorLength) {
  // Made before counting starts: only the list's own allocations count.
  auto field = [](char c, size_t length, int i) {
    std::string s = std::to_string(10 + i);
    return std::string(length > 2 ? length - 2 : 0, c) + s;
  };
  std::vector<std::string> ids, names, authors, versions, errors;
  for (int i = 0; i < 16; ++i) {
    ids.push_back(field('x', idLength, i));
    names.push_back(field('"', nameLength, i));
    authors.push_back(field('\\', nameLength, i));
    versions.push_back(field('"', versionLength, i));
    errors.push_back(errorLength ? field('e', errorLength, i) : "");
  }
  ListUsage u{};
  live = peak = largest = 0;
  counting = true;
  {
    JsonDocument doc;
    JsonArray list = doc["themes"].to<JsonArray>();
    for (int i = 0; i < 16; ++i) {
      JsonObject o = list.add<JsonObject>();
      o["id"] = ids[i];
      o["name"] = names[i];
      o["author"] = authors[i];
      o["version"] = versions[i];
      o["bytes"] = 4294967295u;
      o["valid"] = false;
      o["error"] = errors[i];
    }
  }
  counting = false;
  u.document = peak;
  BlockList<ListedTheme> themes;
  live = peak = largest = 0;
  counting = true;
  themes.reserve(16);
  for (int i = 0; i < 16; ++i) {
    ListedTheme& t = themes.emplace_back();
    t.set(ids[i].c_str(), names[i].c_str(), authors[i].c_str(), versions[i].c_str(), errors[i].c_str());
    t.bytes = 4294967295u;
  }
  counting = false;
  u.held = peak;
  u.heldLargest = largest;
  CountingSink sink;
  live = peak = largest = 0;
  counting = true;
  writeThemeList<128>(ids[0].c_str(), errors[0].c_str(), 786432, themes, sink);
  counting = false;
  u.writing = peak;
  u.writingLargest = largest;
  u.bytes = sink.bytes;
  return u;
}
static void testListReply() {
  const ListUsage small = listUsage(7, 7, 5, 0), longest = listUsage(48, 96, 32, 96);
  for (const ListUsage* u : {&small, &longest})
    if (u->heldLargest > 512 || u->writing || u->writingLargest)
      fprintf(stderr, "list: document %zu B; held %zu B, largest block %zu B; writing %zu B, largest block %zu B\n",
              u->document, u->held, u->heldLargest, u->writing, u->writingLargest);
  assert(small.held * 2 <= small.document && longest.held < longest.document);
  assert(small.heldLargest <= 512 && longest.heldLargest <= 512);
  assert(!small.writing && !longest.writing && !small.writingLargest && !longest.writingLargest);
  assert(longest.bytes > 16 * (48 + 2 * 96 + 2 * 32 + 96));
}

// A spec 2 theme with localized text: four text layers in five languages each
// (30 characters a language; 16 translations of 28 bytes and a 31-byte string
// each, 944 bytes in all). Parsing it must stay inside the load budget with no
// large block, and a running one inside the running budget -- the
// translations are small separate allocations in blocks, not one string that
// doubles as it grows.
static std::string localizedManifest(int layers, int characters) {
  const std::string text(characters, 'x');
  std::string json = "{\"spec\":2,\"theme\":{\"id\":\"loc\",\"name\":\"Loc\",\"author\":\"A\",\"version\":\"1\"},"
    "\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"},\"layers\":[";
  for (int i = 0; i < layers; ++i) {
    if (i) json += ",";
    json += "{\"id\":\"t" + std::to_string(i) + "\",\"type\":\"text\",\"x\":0,\"y\":" + std::to_string(i * 20) + ",\"size\":16,\"color\":\"#ffffff\","
      "\"value\":{\"en\":\"" + text + " {WEEKDAY}\",\"pt\":\"" + text + "\",\"es\":\"" + text + "\",\"fr\":\"" + text + "\",\"de\":\"" + text + "\"}}";
  }
  return json + "]}";
}
static void testLocalizedTheme() {
  const std::string json = localizedManifest(4, 30);
  Theme theme;
  std::string error;
  live = peak = largest = 0;
  counting = true;
  {
    bool ok = parseTheme(json, theme, error);
    if (!ok) std::cerr << error << '\n';
    assert(ok);
  }
  const size_t loadPeak = peak, loadLargest = largest;
  const size_t loaded = live;   // what the parsed theme holds: the translations are in it
  assert(theme.translations.size() == 16 && theme.translationBytes == 16 * (sizeof(LocalizedText) + 31));
  live = peak = largest = 0;
  size_t running = 0;
  {
    Engine engine;
    engine.setTheme(std::move(theme), 0);
    engine.setLanguage(4);
    tm time{};
    time.tm_year = 126; time.tm_mon = 9; time.tm_mday = 23; time.tm_wday = 5;
    engine.update(1000, &time);
    running = live;
  }
  // The running budget is a total: the theme and what the engine adds to it (RunningBudget).
  const size_t total = loaded + running;
  printf("localized theme (4 layers x 5 languages): load peak %zu B, largest block %zu B, theme %zu B + engine %zu B = %zu B (running budget %zu B)\n",
         loadPeak, loadLargest, loaded, running, total, RunningBudget);
  counting = false;
  assert(loadPeak <= LoadPeakBudget && loadLargest <= LargestBlockBudget && total <= RunningBudget);
  // The most the translations may take in all, spread over 32 layers.
  Theme full;
  assert(!parseTheme(localizedManifest(32, 30), full, error) && error.find("1024") != std::string::npos);
}
// Many short translations. A translation's text is a few bytes but its entry
// is 28, and an entry opened on demand took a whole block of 27: one two-letter
// text held about 760 bytes, and 32 layers of five six-letter texts (960 bytes
// of text, under the old cap) held 4.5 KB. The list now reserves what the
// manifest declares, and the cap counts the entries.
static std::string shortManifest(int layers, int perLayer, const char* text) {
  static const char* const codes[] = {"pt", "es", "fr", "de", "it"};
  std::string json = "{\"spec\":2,\"theme\":{\"id\":\"loc\",\"name\":\"Loc\",\"author\":\"A\",\"version\":\"1\"},"
    "\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"},\"layers\":[";
  for (int i = 0; i < layers; ++i) {
    if (i) json += ",";
    json += "{\"id\":\"t" + std::to_string(i) + "\",\"type\":\"text\",\"x\":0,\"y\":" + std::to_string(i * 7) + ",\"size\":16,\"color\":\"#ffffff\",\"value\":";
    if (!perLayer) {
      json += "\"a\"}";
      continue;
    }
    json += "{\"en\":\"a\"";
    for (int k = 0; k < perLayer; ++k) json += std::string(",\"") + codes[k] + "\":\"" + text + "\"";
    json += "}}";
  }
  return json + "]}";
}
// The heap a parsed theme holds, charged the way the device does.
static size_t heldBy(const std::string& json) {
  Theme theme;
  std::string error;
  live = peak = largest = 0;
  counting = true;
  bool ok = parseTheme(json, theme, error);
  size_t held = live;
  counting = false;
  if (!ok) std::cerr << error << '\n';
  assert(ok);
  return held;
}
static void testShortTranslations() {
  struct Case { int layers, perLayer; };
  for (Case c : {Case{1, 1}, Case{32, 1}, Case{7, 5}}) {
    const size_t entries = size_t(c.layers) * c.perLayer;
    const size_t held = heldBy(shortManifest(c.layers, c.perLayer, "xy")) - heldBy(shortManifest(c.layers, 0, "xy"));
    // The entries, plus a little for the block headers and the list of blocks.
    const size_t bound = entries * sizeof(LocalizedText) + 96;
    printf("short translations (%d layers x %d): %zu entries hold %zu B (bound %zu B)\n", c.layers, c.perLayer, entries, held, bound);
    assert(held <= bound);
  }
  // 160 entries of six characters were 960 bytes of text; they are 4.5 KB of RAM.
  Theme theme;
  std::string error;
  assert(!parseTheme(shortManifest(32, 5, "abcdef"), theme, error) && error.find("1024") != std::string::npos);
}
// A frame-bound animation (bind.frame) picks its frame without allocating:
// a frame change takes no more allocations than a looping animation's frame
// step, a change that picks the same frame takes none, and parsing the longest
// stop table needs no block over the budget.
struct FrameAssets : Assets {
  AssetHandle resolve(const std::string&) override { return 0; }
  bool row(AssetHandle, int, int, int count, uint16_t* c, uint8_t* a) override {
    for (int i = 0; i < count; ++i) { c[i] = 0x07e0; a[i] = 255; }
    return true;
  }
};
static void testFrameBinding() {
  std::string stops = "[";
  for (int i = 0; i < 16; ++i) stops += std::string(i ? "," : "") + "{\"at\":" + std::to_string(i) + ",\"frame\":" + std::to_string(i % 8) + "}";
  stops += "]";
  const std::string head = "{\"spec\":2,\"theme\":{\"id\":\"t\",\"name\":\"T\",\"author\":\"A\",\"version\":\"1\"},"
    "\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"},"
    "\"data\":[{\"id\":\"w\",\"url\":\"http://example.test/a.json\",\"interval\":60,\"fields\":[{\"id\":\"moon\",\"path\":\"m\"}]}],\"layers\":[";
  const std::string common = "\"type\":\"animation\",\"x\":10,\"y\":20,\"width\":30,\"height\":40,\"source\":\"img/a\",\"frames\":8,\"fps\":5,\"loop\":true";
  const std::string bound = head + "{\"id\":\"a\"," + common + ",\"bind\":{\"frame\":{\"source\":\"w.moon\",\"stops\":" + stops + "}}}]}";
  const std::string plain = head + "{\"id\":\"a\"," + common + "}]}";
  Theme theme, baseline;
  std::string error;
  live = peak = largest = 0;
  counting = true;
  bool ok = parseTheme(bound, theme, error);
  counting = false;
  if (!ok) std::cerr << error << "\n";
  assert(ok);
  if (largest > LargestBlockBudget) fprintf(stderr, "frame binding parse: largest block %zu B\n", largest);
  assert(largest <= LargestBlockBudget);
  assert(parseTheme(plain, baseline, error));
  Engine engine, loop;
  engine.setTheme(std::move(theme), 0);
  loop.setTheme(std::move(baseline), 0);
  FrameAssets assets;
  NoDisplay display;
  assert(render(engine, engine.update(0, nullptr), assets, display));
  assert(render(loop, loop.update(0, nullptr), assets, display));
  std::vector<ThemeValue> one{{"w.moon", "3"}}, other{{"w.moon", "5"}};   // made before counting
  engine.setValues(std::move(one));
  assert(render(engine, engine.update(1, nullptr), assets, display));
  calls = 0;
  counting = true;
  engine.setValues(std::move(other));
  std::vector<Rect> dirty = engine.update(2, nullptr);
  assert(dirty.size() == 1 && render(engine, dirty, assets, display));
  counting = false;
  const size_t changed = calls;
  calls = 0;
  counting = true;
  std::vector<Rect> stepped = loop.update(250, nullptr);
  assert(stepped.size() == 1 && render(loop, stepped, assets, display));
  counting = false;
  const size_t looped = calls;
  if (changed > looped) fprintf(stderr, "frame change: %zu allocations, a looping step takes %zu\n", changed, looped);
  assert(changed <= looped);
  // The same frame again: nothing allocated (the values are set up before counting).
  engine.setValues(std::vector<ThemeValue>{{"w.moon", "5"}});
  engine.update(3, nullptr);
  std::vector<ThemeValue> again{{"w.moon", "5.25"}};
  calls = 0;
  counting = true;
  engine.setValues(std::move(again));
  bool empty = engine.update(4, nullptr).empty();
  counting = false;
  assert(empty && calls == 0);
}

// A grouped frame binding: a playing step and a group change each take no more
// allocations than a looping animation's step.
static void testGroupBinding() {
  const std::string head = "{\"spec\":2,\"theme\":{\"id\":\"t\",\"name\":\"T\",\"author\":\"A\",\"version\":\"1\"},"
    "\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"},"
    "\"data\":[{\"id\":\"w\",\"url\":\"http://example.test/a.json\",\"interval\":60,\"fields\":[{\"id\":\"day\",\"path\":\"d\"}]}],\"layers\":[";
  const std::string common = "\"type\":\"animation\",\"x\":10,\"y\":20,\"width\":30,\"height\":40,\"source\":\"img/a\",\"frames\":6,\"fps\":5,\"loop\":true";
  Theme theme, baseline;
  std::string error;
  assert(parseTheme(head + "{\"id\":\"a\"," + common + ",\"bind\":{\"frame\":{\"source\":\"w.day\",\"input\":[0,1],\"output\":[0,1],\"group\":3}}}]}", theme, error));
  assert(parseTheme(head + "{\"id\":\"a\"," + common + "}]}", baseline, error));
  Engine engine, loop;
  engine.setTheme(std::move(theme), 0);
  loop.setTheme(std::move(baseline), 0);
  FrameAssets assets;
  NoDisplay display;
  assert(render(engine, engine.update(0, nullptr), assets, display));
  assert(render(loop, loop.update(0, nullptr), assets, display));
  std::vector<ThemeValue> day{{"w.day", "1"}};
  calls = 0;
  counting = true;
  std::vector<Rect> stepped = loop.update(250, nullptr);
  assert(stepped.size() == 1 && render(loop, stepped, assets, display));
  counting = false;
  const size_t looped = calls;
  calls = 0;
  counting = true;
  stepped = engine.update(250, nullptr);                   // the group plays on
  assert(stepped.size() == 1 && render(engine, stepped, assets, display));
  counting = false;
  if (calls > looped) fprintf(stderr, "group step: %zu allocations, a looping step takes %zu\n", calls, looped);
  assert(calls <= looped);
  calls = 0;
  counting = true;
  engine.setValues(std::move(day));
  stepped = engine.update(300, nullptr);                   // the group changes
  assert(stepped.size() == 1 && render(engine, stepped, assets, display));
  counting = false;
  if (calls > looped) fprintf(stderr, "group change: %zu allocations, a looping step takes %zu\n", calls, looped);
  assert(calls <= looped);
  assert(engine.states()[0].frame == 3);
}

// The stops of a binding are reserved before they are parsed. Pushing them one
// by one grows the vector 1, 2, 4, 8, 16: at 16 stops that is five blocks, and
// while the last growth copies, the old 8 and the new 16 stops are held
// together (24 stops: 288 B on the device). Reserved, the table is one block of
// exactly the stops the theme declares, so its capacity is its size.
static std::string stopBindingTheme(bool frame, int count) {
  std::string stops = "[";
  for (int i = 0; i < count; ++i)
    stops += std::string(i ? "," : "") + "{\"at\":" + std::to_string(i * 10) + (frame ? ",\"frame\":0}" : ",\"value\":\"#ff0000\"}");
  stops += "]";
  const std::string head = "{\"spec\":2,\"theme\":{\"id\":\"t\",\"name\":\"T\",\"author\":\"A\",\"version\":\"1\"},"
    "\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"},"
    "\"data\":[{\"id\":\"w\",\"url\":\"http://example.test/a.json\",\"interval\":60,\"fields\":[{\"id\":\"v\",\"path\":\"m\"}]}],\"layers\":[";
  if (frame)
    return head + "{\"id\":\"a\",\"type\":\"animation\",\"x\":0,\"y\":0,\"width\":30,\"height\":40,\"source\":\"img/a\",\"frames\":8,\"fps\":5,"
           "\"loop\":true,\"bind\":{\"frame\":{\"source\":\"w.v\",\"stops\":" + stops + "}}}]}";
  return head + "{\"id\":\"a\",\"type\":\"shape\",\"shape\":\"rectangle\",\"x\":0,\"y\":0,\"width\":30,\"height\":40,\"fill\":\"#ffffff\","
         "\"bind\":{\"fill\":{\"source\":\"w.v\",\"stops\":" + stops + "}}}]}";
}
static void testStopTables() {
  struct Case { bool frame; int count; };
  for (const Case c : {Case{true, 3}, Case{true, 9}, Case{true, 16}, Case{false, 3}, Case{false, 5}, Case{false, 8}}) {
    Theme theme;
    std::string error;
    live = peak = largest = 0;
    counting = true;
    bool ok = parseTheme(stopBindingTheme(c.frame, c.count), theme, error);
    const size_t parsePeak = peak;
    counting = false;
    if (!ok) std::cerr << error << '\n';
    assert(ok);
    const std::vector<ColorStop>& table = theme.layers[0].bindings[0].colors.stops;
    fprintf(stderr, "%s stops (%d): table capacity %zu, parse peak %zu B (a stop is %zu B)\n", c.frame ? "frame" : "colour", c.count,
            table.capacity(), parsePeak, sizeof(ColorStop));
    assert(table.size() == size_t(c.count));
    assert(table.capacity() == size_t(c.count));
  }
}

// `show` rules. The first rule of a list that opens its blocks on demand takes
// a whole block (768 B), and a second list for the ranges another: one rule
// with one range held about 1.5 KB. The ranges now sit in the rule, and the
// rules are reserved at the number the manifest declares, so a theme holds
// its rules and little else.
// `rules` rules in all, `perLayer` to a layer from the first layer on, and
// `ranges` ranges in all, spread over the rules (so 45 over 27 rules is 18
// rules of 2 ranges and 9 of 1).
struct ShowShape { int layers, rules, ranges, perLayer; };
static std::string showManifest(const ShowShape& shape, const char* source, bool withShow) {
  const int layers = shape.layers;
  std::string json = "{\"spec\":2,\"theme\":{\"id\":\"sh\",\"name\":\"Sh\",\"author\":\"A\",\"version\":\"1\"},"
    "\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"},"
    "\"data\":[{\"id\":\"weather\",\"url\":\"http://example.test/w.json\",\"interval\":600,"
    "\"fields\":[{\"id\":\"code\",\"path\":\"code\"},{\"id\":\"temperature\",\"path\":\"temp\"}]}],\"layers\":[";
  for (int i = 0; i < layers; ++i) {
    if (i) json += ",";
    json += "{\"id\":\"l" + std::to_string(i) + "\",\"type\":\"shape\",\"shape\":\"rectangle\",\"x\":1,\"y\":" + std::to_string(i * 7) +
            ",\"width\":5,\"height\":5,\"fill\":\"#ffffff\"";
    const int first = i * shape.perLayer, last = std::min(shape.rules, first + shape.perLayer);
    if (withShow && first < last) {
      json += ",\"show\":[";
      for (int j = first; j < last; ++j) {
        const int ranges = shape.ranges / shape.rules + (j < shape.ranges % shape.rules ? 1 : 0);
        json += std::string(j > first ? "," : "") + "{\"source\":\"" + source + "\",\"missing\":true,\"in\":[";
        for (int k = 0; k < ranges; ++k) json += std::string(k ? "," : "") + "[" + std::to_string(k * 100 + 5) + "," + std::to_string(k * 100 + 60) + "]";
        json += "]}";
      }
      json += "]";
    }
    json += "}";
  }
  return json + "]}";
}
// `loaded` is what the parsed theme holds once the load is done; `running` is what
// the engine adds to it, and nothing else. `total` is their sum: what the theme and
// the engine hold together, the figure the running budget (RunningBudget) is about
// (it lacks only the package's entry index, which these tests have no use for).
struct ShowUsage { size_t loadPeak, loadLargest, running, loaded, total; };
static ShowUsage showUsage(const std::string& json) {
  Theme theme;
  std::string error;
  ShowUsage u{};
  live = peak = largest = 0;
  counting = true;
  {
    bool ok = parseTheme(json, theme, error);
    if (!ok) std::cerr << error << '\n';
    assert(ok);
  }
  u.loadPeak = peak;
  u.loadLargest = largest;
  u.loaded = live;
  live = 0;
  {
    Engine engine;
    engine.setTheme(std::move(theme), 0);
    tm time{};
    time.tm_year = 126; time.tm_mon = 9; time.tm_mday = 23; time.tm_wday = 5;
    engine.update(1000, &time);
    u.running = live;
  }
  u.total = u.loaded + u.running;
  counting = false;
  return u;
}
// ---- the fetched values: one list, in the engine -------------------------------------
// ThemeMode::refreshData merges a finished fetch straight into the engine's list
// (Engine::editValues(): collectFetch, then DataAges::publish) and tells the engine
// (valuesEdited()) only when a text is new or changed. This is that, with the real
// functions, for themes with 3, 9, 11, 16 and 17 values (a source has 8 fields at most, so
// the largest has 3 sources), counted as the device charges it (deviceLive). The base held
// the values twice: its own list, grown by push_back, and a copy in the engine.
static int sourcesOfValues(int fields) { return fields <= 16 ? 2 : (fields + 7) / 8; }
static int fieldsOfSource(int fields, int source) { return fields / sourcesOfValues(fields) + (source < fields % sourcesOfValues(fields) ? 1 : 0); }
static const char* const valueSourceIds[] = {"w", "s", "u", "v"};
static std::string valuesTheme(int fields) {
  std::string m = "{\"spec\":2,\"theme\":{\"id\":\"vp\",\"name\":\"Values\",\"author\":\"test\",\"version\":\"1\"},"
                  "\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"},\"data\":[";
  for (int s = 0; s < sourcesOfValues(fields); ++s) {
    m += std::string(s ? "," : "") + "{\"id\":\"" + valueSourceIds[s] + "\",\"url\":\"http://data.example.test/v.json\",\"interval\":3600,\"fields\":[";
    for (int f = 1; f <= fieldsOfSource(fields, s); ++f) m += std::string(f > 1 ? "," : "") + "{\"id\":\"a" + std::to_string(f) + "\",\"path\":\"a" + std::to_string(f) + "\"}";
    m += "]}";
  }
  m += "],\"layers\":[{\"id\":\"t\",\"type\":\"text\",\"x\":8,\"y\":8,\"value\":\"{w.a1}\",\"size\":12,\"color\":\"#ffffff\"}]}";
  return m;
}
// A finished fetch of every source (made before counting): the values "-12.3" each, or `text`.
static std::vector<std::shared_ptr<DataFetch>> valueFetches(const Theme& theme, const char* text) {
  std::vector<std::shared_ptr<DataFetch>> fetches;
  for (size_t i = 0; i < theme.data.size(); ++i) {
    auto fetch = std::make_shared<DataFetch>(theme.data[i], i);
    for (const auto& field : theme.data[i].fields) fetch->values.push_back({theme.data[i].id + "." + field.id, text});
    fetch->finish(true);
    fetches.push_back(fetch);
  }
  return fetches;
}
// One finished fetch as ThemeMode::refreshData takes it in. True when the engine was told.
static bool mergeFetchInto(Engine& engine, DataAges& ages, DataFetch& fetch) {
  bool differs = false;
  collectFetch(fetch, ages, engine.editValues(), &differs);
  if (ages.publish(engine.theme().data, engine.editValues())) differs = true;
  if (differs) engine.valuesEdited();
  return differs;
}
// What the device charges for a block of `slots` values (8-byte blocks, a 4-byte header).
static long valueBlock(size_t slots) { return slots ? long((slots * sizeof(ThemeValue) + 4 + 7) / 8 * 8) : 0; }
static void testFetchedValuesInTheEngine() {
  assert(sizeof(ThemeValue) == 48);   // the device's record: two strings of 24 bytes
  // Without the reserve the list grows by push_back and ends in a block of a power of two; with it
  // (what ThemeMode makes when the first values of a load arrive) the block is exactly the size needed.
  for (bool reserve : {false, true}) for (int fields : {3, 9, 11, 16, 17}) {
    Theme theme;
    std::string error;
    assert(parseTheme(valuesTheme(fields), theme, error));
    const size_t sources = theme.data.size();
    auto first = valueFetches(theme, "-12.3"), same = valueFetches(theme, "-12.3"), other = valueFetches(theme, "-14.9");
    Engine engine;
    engine.setTheme(std::move(theme), 0);
    engine.update(0, nullptr);
    DataAges ages;
    ages.reset(sources, true);
    ages.tick(1000);
    // The first merges of a load: every source delivers its values and gets its age.
    const long base = deviceLive, hostBase = long(live);
    peak = live;
    counting = true;
    if (reserve) engine.editValues().reserve(fetchedValueSlots(engine.theme().data, true));
    for (size_t i = 0; i < sources; ++i) assert(mergeFetchInto(engine, ages, *first[i]));
    const long hostHeld = long(live) - hostBase, transient = long(peak) - hostBase - hostHeld;   // what the merges needed above what they left
    engine.update(1, nullptr);
    counting = false;
    const long held = deviceLive - base;
    const size_t slots = engine.values().capacity(), needed = size_t(fields) + sources;
    if (engine.values().size() != needed || held != valueBlock(slots) || engine.values().capacity() < engine.values().size())
      fprintf(stderr, "%d fields: %zu values in %zu slots, the engine holds %ld B, one block is %ld B\n", fields, engine.values().size(), slots, held, valueBlock(slots));
    assert(engine.values().size() == needed);   // the values and one age for each source
    assert(held == valueBlock(slots));          // the engine holds one block, and nothing else
    if (reserve && (slots != needed || held != valueBlock(needed) || transient != 0))
      fprintf(stderr, "%d fields with the reserve: %zu slots for %zu values, %ld B held (exactly %ld B), %ld B more at the peak\n", fields, slots, needed, held, valueBlock(needed), transient);
    if (reserve) assert(slots == needed && held == valueBlock(needed) && transient == 0);   // no growth: the peak is the steady state
    printf("values %2d (%zu in the list): %s %4ld B held, %4ld B (host charge) more at the peak\n", fields, needed, reserve ? "reserved  " : "grown     ", held, transient);
    // The same texts again: no list is copied and nothing is allocated (frame included), the engine is not told.
    calls = 0;
    counting = true;
    for (size_t i = 0; i < sources; ++i) assert(!mergeFetchInto(engine, ages, *same[i]));
    const bool drawn = !engine.update(2, nullptr).empty();
    counting = false;
    if (calls != 0 || drawn) fprintf(stderr, "%d fields: the same texts: %zu allocations, drawn %d\n", fields, calls, int(drawn));
    assert(calls == 0 && !drawn);
    assert(deviceLive - base == held);
    // One changed text: the same block, the engine is told, and the frame is drawn.
    counting = true;
    assert(mergeFetchInto(engine, ages, *other[0]));
    const bool drawnNow = !engine.update(3, nullptr).empty();
    counting = false;
    assert(drawnNow);
    assert(deviceLive - base == held);
    // At most the block of the doubling that the last push_back made is held twice, for a moment
    // (the list grows by push_back here; no copy of the whole list as the base made).
    if (transient > valueBlock(slots / 2) + 32 || transient < 0)
      fprintf(stderr, "%d fields: peak %ld B above the %ld B held; the block before the last growth is %ld B\n", fields, transient, hostHeld, valueBlock(slots / 2));
    assert(transient >= 0 && transient <= valueBlock(slots / 2) + 32);
    // The reserve never holds more than the grown list would (the next power of two of slots), and for 9 and 11 values it holds less.
    size_t grownSlots = 1;
    while (grownSlots < needed) grownSlots *= 2;
    assert(held <= valueBlock(grownSlots));
    if (reserve && (fields == 9 || fields == 11)) assert(held < valueBlock(grownSlots));
    // A theme switch gives the block back, it is not only emptied.
    counting = true;
    engine.dropValues();
    counting = false;
    assert(engine.values().empty() && engine.values().capacity() == 0 && deviceLive == base);
  }
}
// The work a frame does when nothing changed: an identical whole set given to setValues(), and a
// frame with no call at all, allocate nothing. The text is longer than a string's own bytes, so a
// text that is expanded again is built on the heap and shows up in the count.
static void testNothingChangedCostsNothing() {
  const std::string json = "{\"spec\":2,\"theme\":{\"id\":\"vp\",\"name\":\"Values\",\"author\":\"test\",\"version\":\"1\"},"
    "\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"},"
    "\"data\":[{\"id\":\"w\",\"url\":\"http://data.example.test/v.json\",\"interval\":3600,\"fields\":[{\"id\":\"a1\",\"path\":\"a1\"}]}],"
    "\"layers\":[{\"id\":\"t\",\"type\":\"text\",\"x\":8,\"y\":8,\"value\":\"{w.a1} 0123456789 0123456789\",\"size\":12,\"color\":\"#ffffff\"}]}";
  Theme theme;
  std::string error;
  assert(parseTheme(json, theme, error));
  Engine engine;
  engine.setTheme(std::move(theme), 0);
  engine.update(0, nullptr);
  engine.setValues({{"w.a1", "-12.3"}});
  assert(!engine.update(1, nullptr).empty() && engine.states()[0].text == "-12.3 0123456789 0123456789");
  engine.update(2, nullptr);
  std::vector<ThemeValue> same = engine.values();   // made before counting
  calls = 0;
  counting = true;
  engine.setValues(std::move(same));
  const bool drawn = !engine.update(3, nullptr).empty();
  counting = false;
  const size_t identical = calls;
  calls = 0;
  counting = true;
  engine.update(4, nullptr);
  engine.update(5, nullptr);
  counting = false;
  const size_t idle = calls;
  if (drawn || identical != 0 || idle != 0) fprintf(stderr, "nothing changed: drawn %d, %zu allocations for an identical set, %zu for two idle frames\n", int(drawn), identical, idle);
  assert(!drawn && identical == 0 && idle == 0);
}
static void testShowRules() {
  // What the rules add to a theme: their own bytes, plus a little for the block
  // headers and the list of blocks. The shapes: one rule; 4 rules of 4 ranges;
  // a theme shaped like the sky themes (31 layers, 27 rules, 45 ranges, at most
  // 2 rules a layer); and a theme with as many rules as the cap allows (4 to a
  // layer, 4 ranges each).
  const int cap = int(MaxShowRules);
  const ShowShape shapes[] = {{1, 1, 1, 1}, {1, 4, 16, 4}, {31, 27, 45, 2}, {(cap + 3) / 4, cap, cap * 4, 4}};
  for (const ShowShape& s : shapes) {
    const char* source = "weather.temperature";
    const size_t held = heldBy(showManifest(s, source, true)) - heldBy(showManifest(s, source, false));
    const size_t bound = size_t(s.rules) * sizeof(ShowRule) + 96;
    fprintf(stderr, "show rules (%d layers, %d rules, %d ranges): hold %zu B (bound %zu B)\n", s.layers, s.rules, s.ranges, held, bound);
    assert(held <= bound);
  }
  // A theme with every rule it may have stays inside the budgets the bundled
  // examples are held to. The shape tested is the lightest one that holds that
  // many rules: 4 rules to a layer (the most), 4 ranges each, so the fewest
  // layers. Any other shape has more layers for the same rules and takes more,
  // so if this one is over the budget, every theme at the cap is. The default
  // cap (THEME_MAX_SHOW_RULES) is the largest count that passes here.
  const ShowShape full = shapes[3];
  const ShowUsage u = showUsage(showManifest(full, "weather.temperature", true));
  const ShowUsage none = showUsage(showManifest(full, "weather.temperature", false));
  fprintf(stderr, "show at the cap (%d rules, %d layers): load peak %zu B (%zu B without, budget %zu B), loaded %zu B (%zu B without), largest block %zu B, engine %zu B (%zu B without), theme + engine %zu B (%zu B without; running budget %zu B)\n",
         full.rules, full.layers, u.loadPeak, none.loadPeak, LoadPeakBudget, u.loaded, none.loaded, u.loadLargest, u.running, none.running,
         u.total, none.total, RunningBudget);
  // The running budget is a total, so the theme counts as well as the engine.
  assert(u.loadPeak <= LoadPeakBudget && u.loadLargest <= LargestBlockBudget && u.total <= RunningBudget);
  assert(u.loadPeak - none.loadPeak <= size_t(full.rules) * (sizeof(ShowRule) + 8));
  // The same rules in heavier shapes (2 or 1 to a layer, as far as 32 layers go), printed only.
  for (int perLayer : {2, 1}) {
    const ShowShape s{(cap + perLayer - 1) / perLayer, cap, cap * 4, perLayer};
    if (s.layers > int(MaxLayers)) continue;
    const ShowUsage w = showUsage(showManifest(s, "weather.temperature", true));
    fprintf(stderr, "same rules, %d to a layer (%d layers): load peak %zu B, largest block %zu B, theme + engine %zu B\n", perLayer, s.layers, w.loadPeak, w.loadLargest, w.total);
  }
  // The sky-shaped theme has more layers than any budget here holds (31 are 8 KB
  // before the first rule), so only what its rules add is held to a bound, above.
  // Print what it takes in all.
  const ShowUsage sky = showUsage(showManifest(shapes[2], "weather.temperature", true));
  fprintf(stderr, "sky-shaped theme: load peak %zu B, largest block %zu B, theme + engine %zu B\n", sky.loadPeak, sky.loadLargest, sky.total);
  assert(sky.loadLargest <= LargestBlockBudget);
}

// The peak heap of a load that is refused for having too many layers: the scan
// has walked the whole `layers` array by then, and has kept a byte range for
// the layers it will not use (the vector of ranges grows by doubling).
static size_t refusedPeak(size_t layers) {
  const std::string json = showManifest(ShowShape{int(layers), 0, 0, 1}, "weather.temperature", false);
  Theme theme;
  std::string error;
  live = peak = largest = 0;
  counting = true;
  const bool ok = parseTheme(json, theme, error);
  counting = false;
  assert(!ok && error.find("at most") != std::string::npos);
  return peak;
}

// The layer limit (THEME_MAX_LAYERS, default 40). The 5,120 B load budget cannot
// hold for ordinary layers at 31 or 32 of them on main already (the sky-shaped
// theme above is 8 KB before its first rule), so the cap is held to what it
// can keep: no single request over the largest-block budget however many layers
// there are, and what one more layer costs. The load peak is printed.
//   expected: EXPECTED_MAX_LAYERS says what the build under test must have
//   (the header defines THEME_MAX_LAYERS itself when the build does not). The
//   limit is 40 unless the build sets it: run.sh also builds this test with
//   -DTHEME_MAX_LAYERS=32 -DEXPECTED_MAX_LAYERS=32.
#ifndef EXPECTED_MAX_LAYERS
#define EXPECTED_MAX_LAYERS 40
#endif
static void testLayerCap() {
  assert(MaxLayers == size_t(EXPECTED_MAX_LAYERS));
  // The lightest layer there is: a plain rectangle, no text, no rule, no binding.
  auto usage = [](size_t count) { return showUsage(showManifest(ShowShape{int(count), 0, 0, 1}, "weather.temperature", false)); };
  const ShowUsage one = usage(1);
  const ShowUsage cap = usage(MaxLayers);
  const ShowUsage under = usage(MaxLayers - 1);
  // This test holds the layer limit, the largest block and what one more layer costs.
  // It does NOT hold the load peak or the running budget for a theme of that many
  // layers: they are over at the cap (the 5,120 B comment above), and the lines say
  // so in words, so that a figure over its budget does not read like a pass.
  auto report = [](const char* what, size_t count, const ShowUsage& u) {
    fprintf(stderr, "%s (%zu): load peak %zu B, %s; theme %zu B + engine %zu B = %zu B, %s; largest block %zu B, %s\n",
            what, count, u.loadPeak, againstBudget(u.loadPeak, LoadPeakBudget).c_str(), u.loaded, u.running, u.total,
            againstBudget(u.total, RunningBudget).c_str(), u.loadLargest, againstBudget(u.loadLargest, LargestBlockBudget).c_str());
  };
  report("layers at the cap", MaxLayers, cap);
  fprintf(stderr, "  (the load peak was %zu B with one layer; the cap test holds the layer limit, not these two budgets)\n", one.loadPeak);
  if (MaxLayers > 32) report("layers at 32", 32, usage(32));
  // However many layers, no single request is over the budget.
  assert(cap.loadLargest <= LargestBlockBudget);
  // Each layer past the first costs its record and a little for the block
  // headers and the list of blocks (a whole block is never opened for one layer:
  // the layers are reserved at the count the manifest declares). While the theme
  // runs, a layer costs its record in the theme plus the engine's state for it: the
  // bound is for the two together (theme + engine, `total`), not for the engine's part alone.
  const size_t layerBound = sizeof(Layer) + 16, runningBound = sizeof(Layer) + sizeof(LayerState) + 16;
  fprintf(stderr, "one more layer: theme %zu B (bound %zu B), load peak %zu B, theme + engine %zu B (bound %zu B; engine alone %zu B)\n",
          cap.loaded - under.loaded, layerBound, cap.loadPeak - under.loadPeak, cap.total - under.total, runningBound, cap.running - under.running);
  assert((cap.loaded - one.loaded) <= (MaxLayers - 1) * layerBound);
  // The load peak grows a little faster than what is kept: while it loads, the
  // parser also holds a range entry for each layer (measured on the host build at 32
  // layers: 152 B a layer on average, 158 B at 40, against 112 to 128 B kept), so
  // its bound is wider.
  const size_t peakBound = sizeof(Layer) + 48;
  assert((cap.loadPeak - one.loadPeak) <= (MaxLayers - 1) * peakBound);
  assert((cap.total - one.total) <= (MaxLayers - 1) * runningBound);
  // And the cap is the cap: one layer more is refused, with the limit named.
  Theme theme;
  std::string error;
  assert(!parseTheme(showManifest(ShowShape{int(MaxLayers) + 1, 0, 0, 1}, "weather.temperature", false), theme, error));
  assert(error == "layers: expected an array of at most " + std::to_string(MaxLayers) + " layers");
  // What that refused load costs. The scan keeps the byte ranges of the layers it
  // can keep (at most the cap), however long the array is: 2 more layers, or 40
  // more, must not cost another byte. The figure is pinned for the two limits the
  // suite builds (32 and 40): 2,128 B at 32 and 2,256 B at 40. The vector of ranges
  // grows by doubling: at 32 it holds 32 entries (one block), at 40 it holds 40
  // entries in a block of 64. A scan that kept one range more would make the vector
  // grow from 32 to 64 entries at 32 (2,256 B there, 128 B more); at 40 both hold 64
  // entries, so only the 32 build sees the difference.
  const size_t refused = refusedPeak(MaxLayers + 1);
  fprintf(stderr, "refused at %zu layers (one over the cap): load peak %zu B; at %zu layers: %zu B; at %zu layers: %zu B\n",
          MaxLayers + 1, refused, MaxLayers + 2, refusedPeak(MaxLayers + 2), MaxLayers + 40, refusedPeak(MaxLayers + 40));
  assert(refusedPeak(MaxLayers + 2) == refused && refusedPeak(MaxLayers + 40) == refused);
  if (MaxLayers == 32) assert(refused == 2128);
  if (MaxLayers == 40) assert(refused == 2256);
}

// A field's `decimals` (spec 2) is one byte in the field's record, and the
// parser must not allocate for it. Four sources of eight fields is the most a
// theme may declare; each field is stored as written, so the size of the
// record is what a theme pays 32 times.
static std::string decimalsManifest(bool withDecimals) {
  std::string json = "{\"spec\":2,\"theme\":{\"id\":\"dec\",\"name\":\"Dec\",\"author\":\"A\",\"version\":\"1\"},"
    "\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"},\"data\":[";
  for (int s = 0; s < 4; ++s) {
    if (s) json += ",";
    json += "{\"id\":\"s" + std::to_string(s) + "\",\"url\":\"http://example.test/a.json\",\"interval\":60,\"fields\":[";
    for (int f = 0; f < 8; ++f) {
      if (f) json += ",";
      json += "{\"id\":\"f" + std::to_string(f) + "\",\"path\":\"a\"";
      if (withDecimals) json += ",\"decimals\":" + std::to_string(f % 4);
      json += "}";
    }
    json += "]}";
  }
  return json + "],\"layers\":[]}";
}
static void testDecimalsRecord() {
  const size_t record = sizeof(ThemeDataField), strings = 2 * sizeof(std::string);
  printf("data field record: %zu B (two strings %zu B)\n", record, strings);
  // `decimals` fits in the padding of the record, or adds one word at most.
  assert(record <= strings + sizeof(void*));
  const size_t plain = heldBy(decimalsManifest(false)), rounded = heldBy(decimalsManifest(true));
  printf("32 data fields: %zu B held without decimals, %zu B with\n", plain, rounded);
  // Same heap with the key as without it: nothing is allocated for it.
  assert(rounded == plain);
  Theme theme;
  std::string error;
  assert(parseTheme(decimalsManifest(true), theme, error));
  assert(theme.data.size() == 4 && theme.data[3].fields[7].decimals == 3 && theme.data[0].fields[0].decimals == 0);
}

// A data fetch on the ESP8266 must not run out of heap: an allocation that
// fails in `new` (the HTTP client, the values) restarts the device, and a parse
// that takes the heap until it fails would starve the network driver. The
// reply is never held: it is parsed as it arrives, keeping only what the
// fields name, inside an allocator that stops the parse at DataParseBudget.
// So whatever a source sends, a fetch needs a block for the biggest single
// request (FetchLargestBlock) and the heap for the parse's peak
// (FetchParseHeap), and the gate checks both. The numbers here are the host's
// counts (32-bit, doubles aligned to 8 as on the device) of the parse of a
// realistic reply and of the worst replies for the budget; the constants must
// cover the largest of them and stay close to it.
struct FetchMeasure {
  size_t peak, largest;
  bool ok;
};
static FetchMeasure measureParse(const std::string& body, const ThemeDataSource& source) {
  std::vector<ThemeValue> values;
  live = peak = largest = 0;
  counting = true;
  const bool ok = extractThemeValues(body, source, values, DataParseBudget);
  counting = false;
  return {peak, largest, ok};
}
// The most a VALID source can ask of the parse: 8 fields (the most a source may
// declare), each with a 96-byte path (the longest the theme parser accepts) and
// each naming a string, in a reply of the largest size (MaxDataBody). Measured
// with no ceiling, then under each target's ceiling.
static void testWorstValidSource() {
  ThemeDataSource source;
  source.id = "w";
  std::string reply = "{";
  for (size_t i = 0; i < MaxDataFields; ++i) {
    std::string key = "k" + std::to_string(i);
    key.append(96 - key.size(), 'x');
    ThemeDataField f;
    f.id = "f" + std::to_string(i);
    f.path = key;
    source.fields.push_back(f);
    // 153 characters per value fill the reply to the byte limit.
    reply += (i ? ",\"" : "\"") + key + "\":\"" + std::string(153, char('a' + i)) + "\"";
  }
  reply += "}";
  assert(reply.size() <= MaxDataBody && reply.size() + 8 > MaxDataBody);
  auto measure = [&](size_t budget, std::vector<ThemeValue>& values) {
    live = peak = largest = 0;
    counting = true;
    const bool ok = extractThemeValues(reply, source, values, budget);
    counting = false;
    return FetchMeasure{peak, largest, ok};
  };
  std::vector<ThemeValue> free_, small, big;
  const FetchMeasure none = measure(0, free_);
  printf("worst valid source (8 fields, 96 B paths, %zu B reply): peak %zu B, largest %zu B\n", reply.size(), none.peak, none.largest);
  fflush(stdout);
  assert(none.ok && free_.size() == MaxDataFields);
  // ESP32: the ceiling holds it, with the 31-byte cut on every value.
  const FetchMeasure esp32 = measure(DataParseBudgetEsp32, big);
  assert(esp32.ok && big.size() == MaxDataFields);
  for (const auto& v : big) assert(v.value.size() == 31);
  // ESP8266: the ceiling is the heap's, so this source is refused, whole and
  // with the values as they were (the same as a failed fetch).
  const FetchMeasure esp8266 = measure(DataParseBudgetEsp8266, small);
  assert(!esp8266.ok && small.empty());
  // The ESP32 ceiling still stops a reply that names a list as long as a reply
  // may be (about 1,000 numbers): refused, and the parse stays under the
  // ceiling (the allocator's own 8 bytes a block and the rounding come on top).
  ThemeDataSource listed;
  listed.id = "l";
  ThemeDataField listField;
  listField.id = "a";
  listField.path = "a";
  listed.fields.push_back(listField);
  std::string numbers = "{\"a\":[";
  while (numbers.size() + 4 < MaxDataBody) numbers += "1,";
  numbers += "1]}";
  std::vector<ThemeValue> hostile;
  live = peak = largest = 0;
  counting = true;
  const bool hostileOk = extractThemeValues(numbers, listed, hostile, DataParseBudgetEsp32);
  counting = false;
  printf("long list under the ESP32 ceiling: %s, peak %zu B\n", hostileOk ? "read" : "refused", peak);
  assert(!hostileOk && hostile.empty());
  assert(peak <= DataParseBudgetEsp32 + 1024);
  // The ESP32 ceiling is not far above what this source needs.
  assert(DataParseBudgetEsp32 >= none.peak);
  assert(DataParseBudgetEsp32 <= 2 * none.peak);
  // On the ESP8266 the ceiling stays at the 2 KiB the heap allows.
  assert(DataParseBudgetEsp8266 == 2048);
  // And the build picks the ESP8266's for the host tests (which model it).
  assert(DataParseBudget == DataParseBudgetEsp8266);
}
static void testDataReply() {
  auto source = [](const char* id, std::initializer_list<const char*> paths) {
    ThemeDataSource s;
    s.id = id;
    for (const char* path : paths) {
      ThemeDataField f;   // not brace-initialised: it has a default member initializer
      f.id = "f" + std::to_string(s.fields.size());
      f.path = path;
      s.fields.push_back(f);
    }
    return s;
  };
  // Open-Meteo's shape with made-up numbers and coordinates 0/0: the current
  // reply (6 fields) and the daily one (2 fields), as a weather theme's two
  // sources get them. (These are spec 1 sources: a path does not go into a
  // list, so the daily reply is shaped with plain values. The list shape, with
  // index paths, is in testDataReplyLists.)
  const std::string current =
      R"({"latitude":0.0,"longitude":0.0,"generationtime_ms":0.04,"utc_offset_seconds":0,"timezone":"GMT","timezone_abbreviation":"GMT","elevation":0.0,)"
      R"("current_units":{"time":"iso8601","interval":"seconds","temperature_2m":"C","relative_humidity_2m":"%","apparent_temperature":"C","is_day":"","weather_code":"wmo code","wind_speed_10m":"km/h"},)"
      R"("current":{"time":"2030-01-01T12:00","interval":900,"temperature_2m":18.4,"relative_humidity_2m":55,"apparent_temperature":17.1,"is_day":1,"weather_code":3,"wind_speed_10m":9.3}})";
  const std::string daily =
      R"({"latitude":0.0,"longitude":0.0,"generationtime_ms":0.05,"utc_offset_seconds":0,"timezone":"GMT","timezone_abbreviation":"GMT","elevation":0.0,)"
      R"("daily_units":{"time":"iso8601","temperature_2m_max":"C","temperature_2m_min":"C"},)"
      R"("daily":{"time":"2030-01-01","temperature_2m_max":18.4,"temperature_2m_min":9.1}})";
  const ThemeDataSource now = source("w", {"current.temperature_2m", "current.relative_humidity_2m", "current.apparent_temperature",
                                           "current.is_day", "current.weather_code", "current.wind_speed_10m"});
  const ThemeDataSource day = source("d", {"daily.temperature_2m_max", "daily.temperature_2m_min"});
  // The worst replies for the budget: a list of numbers and a list of strings
  // that a field names (so it is kept whole), as long as a reply may be.
  const ThemeDataSource listed = source("l", {"a"});
  std::string numbers = "{\"a\":[", words = "{\"a\":[";
  while (numbers.size() + 4 < MaxDataBody) numbers += "1,";
  numbers += "1]}";
  while (words.size() + 12 < MaxDataBody) words += "\"abcdefg\",";
  words += "\"abcdefg\"]}";
  assert(numbers.size() <= MaxDataBody && words.size() <= MaxDataBody);
  const FetchMeasure a = measureParse(current, now), b = measureParse(daily, day), c = measureParse(numbers, listed), d = measureParse(words, listed);
  printf("fetch: current reply (%zu B) peak %zu B, largest %zu B; daily (%zu B) peak %zu B, largest %zu B; numbers %s peak %zu B, largest %zu B; strings %s peak %zu B, largest %zu B\n",
         current.size(), a.peak, a.largest, daily.size(), b.peak, b.largest, c.ok ? "read" : "refused", c.peak, c.largest, d.ok ? "read" : "refused", d.peak, d.largest);
  fflush(stdout);
  // The real replies are read; the replies the budget cannot hold are refused.
  assert(a.ok && b.ok && !c.ok && !d.ok);
  const size_t worstPeak = std::max(std::max(a.peak, b.peak), std::max(c.peak, d.peak));
  const size_t worstBlock = std::max(std::max(a.largest, b.largest), std::max(c.largest, d.largest));
  // The block the gate asks for covers the biggest single request, with the
  // allocator's own overhead (8 bytes); and is not much more.
  const size_t blockOverhead = 8;
  if (FetchLargestBlock < worstBlock + blockOverhead || FetchLargestBlock > worstBlock + 1024)
    fprintf(stderr, "FetchLargestBlock %u, largest single request %zu\n", unsigned(FetchLargestBlock), worstBlock);
  assert(FetchLargestBlock >= worstBlock + blockOverhead);
  assert(FetchLargestBlock <= worstBlock + 1024);
  // The heap the gate asks for before the parse covers the worst peak of the
  // four, and is not much more.
  if (FetchParseHeap < worstPeak || FetchParseHeap > worstPeak + 1024)
    fprintf(stderr, "FetchParseHeap %u, worst parse peak %zu\n", unsigned(FetchParseHeap), worstPeak);
  assert(FetchParseHeap >= worstPeak);
  assert(FetchParseHeap <= worstPeak + 1024);
  // The budget itself is what makes the worst peak bounded: it holds the real
  // replies (the biggest of them needs less than half again) and stops at the
  // allocator's ceiling for the hostile ones.
  assert(DataParseBudget >= std::max(a.peak, b.peak));
  assert(DataParseBudget <= 2 * std::max(a.peak, b.peak));
}

// The same fetch with a spec 2 source that reads list elements. A path that
// goes into a list keeps the whole list while parsing (the filter cannot pick
// one element), so the real two-day forecast, whose lists hold two numbers
// each, must still fit the gate's constants; and a list too long for the
// budget must be refused, not parsed until the heap is gone.
static void testDataReplyLists() {
  auto source = [](std::initializer_list<const char*> paths) {
    ThemeDataSource s;
    s.id = "d";
    s.listIndexes = true;
    for (const char* path : paths) {
      ThemeDataField f;   // not brace-initialised: it has a default member initializer
      f.id = "f" + std::to_string(s.fields.size());
      f.path = path;
      s.fields.push_back(f);
    }
    return s;
  };
  // Open-Meteo's daily reply with `forecast_days=2`, made-up numbers and
  // coordinates 0/0: what a weather theme's "high and low" source gets.
  const std::string daily =
      R"({"latitude":0.0,"longitude":0.0,"generationtime_ms":0.05,"utc_offset_seconds":0,"timezone":"GMT","timezone_abbreviation":"GMT","elevation":0.0,)"
      R"("daily_units":{"time":"iso8601","temperature_2m_max":"C","temperature_2m_min":"C"},)"
      R"("daily":{"time":["2030-01-01","2030-01-02"],"temperature_2m_max":[18.4,17.0],"temperature_2m_min":[9.1,8.2]}})";
  const ThemeDataSource highLow = source({"daily.temperature_2m_max.0", "daily.temperature_2m_min.1"});
  const ThemeDataSource allSix = source({"daily.temperature_2m_max.0", "daily.temperature_2m_max.1", "daily.temperature_2m_min.0",
                                         "daily.temperature_2m_min.1", "daily.time.0", "daily.time.1"});
  const FetchMeasure a = measureParse(daily, highLow), b = measureParse(daily, allSix);
  printf("fetch lists: daily (%zu B), 2 index fields peak %zu B, largest %zu B; 6 index fields peak %zu B, largest %zu B\n",
         daily.size(), a.peak, a.largest, b.peak, b.largest);
  fflush(stdout);
  assert(a.ok && b.ok);
  // Inside the gate: the peak within FetchParseHeap, the largest request within FetchLargestBlock (8 B of allocator overhead).
  assert(a.peak <= FetchParseHeap && b.peak <= FetchParseHeap);
  assert(a.largest + 8 <= FetchLargestBlock && b.largest + 8 <= FetchLargestBlock);
  assert(a.peak <= DataParseBudget && b.peak <= DataParseBudget);
  // The worst replies for the budget, now through an index path: a long list
  // of numbers and a long list of strings, as long as a reply may be.
  const ThemeDataSource first = source({"a.0"});
  std::string numbers = "{\"a\":[", words = "{\"a\":[";
  while (numbers.size() + 4 < MaxDataBody) numbers += "1,";
  numbers += "1]}";
  while (words.size() + 12 < MaxDataBody) words += "\"abcdefg\",";
  words += "\"abcdefg\"]}";
  const FetchMeasure c = measureParse(numbers, first), d = measureParse(words, first);
  printf("fetch lists: numbers %s peak %zu B, largest %zu B; strings %s peak %zu B, largest %zu B\n",
         c.ok ? "read" : "refused", c.peak, c.largest, d.ok ? "read" : "refused", d.peak, d.largest);
  fflush(stdout);
  assert(!c.ok && !d.ok);   // refused by the budget
  assert(c.peak <= FetchParseHeap && d.peak <= FetchParseHeap);
  assert(c.largest + 8 <= FetchLargestBlock && d.largest + 8 <= FetchLargestBlock);

  // A 24-hour hourly list (Open-Meteo `forecast_hours=24`, made-up numbers) is
  // the longest list the index may reach (23): its 24 numbers parse inside the
  // ESP8266's 2 KiB budget, and the gate's constants still cover the fetch.
  std::string hours, temps;
  for (int h = 0; h < 24; ++h) {
    char stamp[24];
    snprintf(stamp, sizeof stamp, "\"2030-01-01T%02d:00\"", h);
    hours += (h ? "," : "") + std::string(stamp);
    temps += (h ? "," : "") + std::to_string(10 + h % 7) + ".5";
  }
  const std::string hourly =
      R"({"latitude":0.0,"longitude":0.0,"generationtime_ms":0.05,"utc_offset_seconds":0,"timezone":"GMT","timezone_abbreviation":"GMT","elevation":0.0,)"
      R"("hourly_units":{"time":"iso8601","temperature_2m":"C"},)"
      R"("hourly":{"time":[)" + hours + R"(],"temperature_2m":[)" + temps + "]}}";
  assert(hourly.size() <= MaxDataBody);
  const ThemeDataSource firstLast = source({"hourly.temperature_2m.0", "hourly.temperature_2m.23"});
  const FetchMeasure e = measureParse(hourly, firstLast);
  printf("fetch lists: hourly (%zu B), index 0 and 23 peak %zu B, largest %zu B\n", hourly.size(), e.peak, e.largest);
  fflush(stdout);
  assert(e.ok && e.peak <= FetchParseHeap && e.peak <= DataParseBudget && e.largest + 8 <= FetchLargestBlock);
  std::vector<ThemeValue> hourlyValues;
  assert(extractThemeValues(hourly, firstLast, hourlyValues, DataParseBudget) && hourlyValues.size() == 2);
  assert(hourlyValues[0].value == "10.5" && hourlyValues[1].value == "12.5");   // 10 + 23 % 7

  // A digit part keeps the whole parent in a spec 2 source even when the parent
  // is an OBJECT (the filter cannot tell it from a list): `stats.3` out of an
  // object keyed "0" to "40" keeps all 41 keys, where a spec 1 source keeps one.
  // Large enough, that is refused by the budget; the same reply read by a spec
  // 1 source parses, and a smaller object still fits at spec 2.
  auto keyed = [](int count) {
    std::string s = "{\"stats\":{";
    for (int i = 0; i < count; ++i) s += (i ? ",\"" : "\"") + std::to_string(i) + "\":\"" + std::string(34, char('a' + i % 26)) + "\"";
    return s + "}}";
  };
  const std::string many = keyed(41), few = keyed(8);
  assert(many.size() <= MaxDataBody);
  ThemeDataSource one = source({"stats.3"});
  ThemeDataSource oneSpec1 = one;
  oneSpec1.listIndexes = false;
  const FetchMeasure spec1 = measureParse(many, oneSpec1), spec2 = measureParse(many, one), small2 = measureParse(few, one);
  printf("fetch lists: object of 41 digit keys (%zu B), stats.3: spec 1 peak %zu B (%s), spec 2 peak %zu B (%s); 8 keys at spec 2 peak %zu B (%s)\n",
         many.size(), spec1.peak, spec1.ok ? "read" : "refused", spec2.peak, spec2.ok ? "read" : "refused", small2.peak, small2.ok ? "read" : "refused");
  fflush(stdout);
  assert(spec1.ok && !spec2.ok && small2.ok);
  // It costs what a path that names the parent costs, at either spec: the
  // whole object is parsed. (The refused parse peaks above FetchParseHeap, as
  // any reply that fills the budget does; the budget counts the document, the
  // peak also the filter, the values and 8 B a block.)
  ThemeDataSource parent = source({"stats"});
  parent.listIndexes = false;
  const FetchMeasure whole = measureParse(many, parent);
  printf("fetch lists: the same object named whole (spec 1, path stats): peak %zu B (%s)\n", whole.peak, whole.ok ? "read" : "refused");
  fflush(stdout);
  assert(!whole.ok && whole.peak == spec2.peak);
  assert(spec2.peak <= 2 * DataParseBudget);
  // With no ceiling the spec 2 read is right: the digit key is a key, as before.
  std::vector<ThemeValue> keyedValues;
  assert(extractThemeValues(many, one, keyedValues, 0) && keyedValues.size() == 1 && keyedValues[0].value == std::string(31, 'd'));
  keyedValues.clear();
  assert(extractThemeValues(many, oneSpec1, keyedValues, DataParseBudget) && keyedValues.size() == 1 && keyedValues[0].value == std::string(31, 'd'));
}

// ---- The estimate of what the engine adds (ThemeFootprint.h, issue #132) ----------
//
// Before the engine builds the states and the texts of a loaded theme, the
// firmware asks engineBytes() how much heap that will take, and refuses a
// theme that would leave less than the Wi-Fi reserve. The property that
// matters: the estimate is never under what the engine really adds (an
// estimate that is low lets a crashing theme through), and not far over it
// (a high one refuses themes that fit). Measured here the way the heap counts
// (the same allocator wrap as everything above), after a theme was parsed and
// the engine took it and drew its first frame's state, with and without a
// clock and in a language. The texts grow in steps (15, 30, 60, 120, ... the
// capacity of a std::string built one character at a time), and a text that
// crosses a step costs twice: the estimate has to take the step.
struct Footprint { size_t predicted, measured; };
static Footprint footprint(const std::string& json, bool withClock, uint8_t language, int month = 9, int weekday = 5) {
  Theme theme;
  std::string error;
  Footprint f{};
  live = peak = largest = 0;
  counting = true;
  {
    bool ok = parseTheme(json, theme, error);
    if (!ok) std::cerr << error << '\n';
    assert(ok);
    const long parsed = deviceLive;
    f.predicted = engineBytes(theme);
    Engine engine;
    engine.setTheme(std::move(theme), 0);
    engine.setLanguage(language);
    tm time{};
    time.tm_year = 126; time.tm_mon = month; time.tm_mday = 23; time.tm_wday = weekday; time.tm_yday = 295;
    time.tm_hour = 16; time.tm_min = 15;
    std::vector<Rect> dirty = engine.update(1000, withClock ? &time : nullptr);
    f.measured = size_t(deviceLive - parsed);
  }
  counting = false;
  return f;
}
// How far over the measured bytes the estimate may be. For text without
// tokens it is exact (the engine's strings grow in the steps the estimate
// takes); the room here is for the bundled themes, whose texts have tokens
// and whose layers are not all text.
static size_t overBound(size_t measured) { return 64 + measured / 16; }
static int estimateCases = 0;
static size_t worstOver = 0;
// `looseLayers`: layers whose text has a token. A token is counted at its
// longest ({WEEKDAY} 13 characters) because the clock sets later and the
// text then takes that room (the check after the load is no net for a clock
// that syncs after its few seconds), so on a Friday in October, or with no
// clock yet, such a layer holds one step less than the bound: up to 128 B (a
// text of 110 characters and {WEEKDAY} is bounded at 240 and held at 120).
static void expectEstimate(const char* what, const Footprint& f, size_t looseLayers = 0) {
  ++estimateCases;
  const size_t allowed = overBound(f.measured) + looseLayers * 128;
  if (f.predicted < f.measured || f.predicted - f.measured > allowed)
    fprintf(stderr, "estimate %s: predicted %zu B, measured %zu B\n", what, f.predicted, f.measured);
  assert(f.predicted >= f.measured);
  assert(f.predicted - f.measured <= allowed);
  if (!looseLayers && f.predicted - f.measured > worstOver) worstOver = f.predicted - f.measured;
}
static std::string textManifest(int layers, const std::function<std::string(int)>& text, int spec = 1) {
  std::string json = "{\"spec\":" + std::to_string(spec) + ",\"theme\":{\"id\":\"est\",\"name\":\"Est\",\"author\":\"A\",\"version\":\"1\"},"
    "\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"},\"layers\":[";
  for (int i = 0; i < layers; ++i) {
    if (i) json += ",";
    json += "{\"id\":\"t" + std::to_string(i) + "\",\"type\":\"text\",\"x\":0,\"y\":" + std::to_string(i * 7) +
            ",\"size\":16,\"color\":\"#ffffff\",\"value\":\"" + text(i) + "\"}";
  }
  return json + "]}";
}

// The sums of freeHeapAtCheck(), bundledLeftFree() and bundledFits(), held to
// fixed numbers worked out by hand. The test packages never sit near a limit,
// so a term added to either sum (the 600 B the host build once lacked for
// doubles) would not change a verdict there; here it changes a result.
static int modelChecks = 0;
static void expectLong(const char* what, long got, long want) {
  ++modelChecks;
  if (got != want) fprintf(stderr, "model arithmetic %s: got %ld, expected %ld\n", what, got, want);
  assert(got == want);
}
static void expectBool(const char* what, bool got, bool want) {
  ++modelChecks;
  if (got != want) fprintf(stderr, "model arithmetic %s: got %d, expected %d\n", what, int(got), int(want));
  assert(got == want);
}
static void testModelArithmetic() {
  const long reserve = long(WifiReserveFreeHeap);
  const MarginLimits limits{uint32_t(WifiReserveFreeHeap), 1536};
  // The words of a printed line (againstBudget): a figure over its budget says OVER, by how much.
  assert(againstBudget(3000, 3840) == "within the budget of 3840 B, 840 B to spare");
  assert(againstBudget(3840, 3840) == "within the budget of 3840 B, 0 B to spare");
  assert(againstBudget(3841, 3840) == "OVER the budget of 3840 B by 1 B");
  assert(againstBudget(4528, 3840) == "OVER the budget of 3840 B by 688 B");
  // The sum before the build: free - running + added.
  expectLong("free 23000, running 9000, added 1500", freeHeapAtCheck(23000, 9000, 1500), 15500);
  expectLong("free 23000, running 9000, added 0", freeHeapAtCheck(23000, 9000, 0), 14000);
  expectLong("free 23000, running 0, added 0", freeHeapAtCheck(23000, 0, 0), 23000);
  expectLong("free 23000, running 0, added 700", freeHeapAtCheck(23000, 0, 700), 23700);
  expectLong("free 1000, running 3000, added 500 (below zero)", freeHeapAtCheck(1000, 3000, 500), -1500);
  // What the check decides on that sum: 15500 free at the check, so a package
  // predicted at 15500 - reserve leaves exactly the reserve (let through), one
  // byte more leaves one byte under it (refused).
  const long atCheck = freeHeapAtCheck(23000, 9000, 1500);
  const uint32_t exact = uint32_t(atCheck - reserve);
  expectLong("leaves exactly the reserve", atCheck - long(exact), reserve);
  expectBool("predicted leaving exactly the reserve is let through", tooBigToBuild(uint32_t(atCheck), 8192, exact, limits), false);
  expectBool("predicted leaving reserve - 1 is refused", tooBigToBuild(uint32_t(atCheck), 8192, exact + 1, limits), true);
  expectBool("predicted leaving reserve + 1 is let through", tooBigToBuild(uint32_t(atCheck), 8192, exact - 1, limits), false);
  // The bundled-theme sum: free - running, nothing added.
  expectLong("bundled free 23000, running 9000", bundledLeftFree(23000, 9000), 14000);
  expectLong("bundled free 23000, running 0", bundledLeftFree(23000, 0), 23000);
  expectLong("bundled free 1000, running 3000 (below zero)", bundledLeftFree(1000, 3000), -2000);
  // exactly the reserve is enough, one byte less is not.
  expectBool("bundled leaving 14000 fits", bundledFits(23000, 9000), true);
  expectBool("bundled leaving exactly the reserve fits", bundledFits(23000, size_t(23000 - reserve)), true);
  expectBool("bundled leaving reserve - 1 does not fit", bundledFits(23000, size_t(23000 - reserve + 1)), false);
  expectBool("bundled leaving reserve + 1 fits", bundledFits(23000, size_t(23000 - reserve - 1)), true);
  printf("model arithmetic: %d checks\n", modelChecks);
}

static void testEstimate() {
  // One layer, every length a manifest allows: the steps at 15, 30, 60 and 120.
  for (int length = 1; length <= 128; ++length) {
    const std::string json = textManifest(1, [&](int) { return std::string(length, 'x'); });
    expectEstimate(("1 layer x " + std::to_string(length)).c_str(), footprint(json, true, 0));
  }
  // The shapes of the series that measured the device: 32 layers of 12 to 65.
  for (int length : {12, 20, 28, 36, 40, 50, 55, 59, 60, 61, 64, 65, 100, 120, 121, 128}) {
    const std::string json = textManifest(32, [&](int) { return std::string(length, 'y'); });
    expectEstimate(("32 layers x " + std::to_string(length)).c_str(), footprint(json, true, 0));
    expectEstimate(("32 layers x " + std::to_string(length) + " no clock").c_str(), footprint(json, false, 0));
  }
  // Mixed lengths and a count that is not a multiple of a block.
  const int mix[] = {3, 14, 15, 16, 29, 30, 31, 59, 60, 61, 90, 128};
  for (int layers : {1, 5, 12, 13, 25, 32})
    expectEstimate(("mixed " + std::to_string(layers)).c_str(),
                   footprint(textManifest(layers, [&](int i) { return std::string(mix[i % 12], 'z'); }), true, 0));
  // Tokens: the clock fills them at the first update, or leaves "--" without a clock.
  // The estimate takes the longest each can be ({WEEKDAY} up to 13 characters).
  const char* tokens[] = {"{HH}:{MM}:{SS}", "{WEEKDAY} {MONTH} {DD}", "{YYYY}-{MO}-{DD} {AMPM}", "{WD} {MON} {hh}:{MM} {AMPM} {WW}"};
  for (const char* t : tokens) {
    // Spec 2: {MO}, {AMPM}, {WW} and the languages are not in spec 1.
    expectEstimate(t, footprint(textManifest(8, [&](int) { return std::string(t); }, 2), true, 0), 8);
    expectEstimate((std::string(t) + " no clock").c_str(), footprint(textManifest(8, [&](int) { return std::string(t); }, 2), false, 0), 8);
  }
  // A token that carries a text over a step: 50 characters and {WEEKDAY} is 56
  // on a Tuesday and 63 on a Wednesday ("Wednesday" is 9, "Saturday" 8, but the
  // longest in any language is 13), so the capacity may be 60 or 120.
  for (int fill : {45, 46, 47, 48, 49, 50, 51, 58, 59, 60, 107, 108, 110}) {
    const std::string t = std::string(fill, 'w') + "{WEEKDAY}";
    expectEstimate(("text and token " + std::to_string(fill)).c_str(), footprint(textManifest(16, [&](int) { return t; }, 2), true, 0), 16);
  }
  // Another language: names in Portuguese are longer ("Segunda-feira", 13).
  for (uint8_t language = 0; language < 6; ++language)
    expectEstimate(("language " + std::to_string(language)).c_str(),
                   footprint(textManifest(8, [&](int) { return std::string(20, 'q') + "{MONTH} {WEEKDAY} {MON} {WD}"; }, 2), true, language), 8);
  // Localized layers (spec 2): the text of the device's language is the one expanded.
  for (uint8_t language = 0; language < 6; ++language)
    expectEstimate(("localized " + std::to_string(language)).c_str(), footprint(localizedManifest(4, 30), true, language), 4);
  // Every language, month and weekday: the estimate may never be under what a
  // name makes of a text. Each theme holds one token behind 40 to 62 fixed
  // characters, so one of the layers sits on each step (60) whatever the name's
  // length; {YYYY} and {HH}:{MM} are exact, the names are bounded by their slot.
  const char* sweepTokens[] = {"{MONTH}", "{WEEKDAY}", "{MON}", "{WD}", "{YYYY}", "{HH}:{MM}"};
  int sweepCases = 0;
  for (const char* token : sweepTokens) {
    const std::string json = textManifest(23, [&](int i) { return std::string(40 + i, 'k') + token; }, 2);
    for (uint8_t language = 0; language < 6; ++language)
      for (int month = 0; month < 12; ++month)
        for (int weekday = 0; weekday < 7; ++weekday) {
          const Footprint f = footprint(json, true, language, month, weekday);
          ++sweepCases;
          if (f.predicted < f.measured)
            fprintf(stderr, "sweep %s language %d month %d weekday %d: predicted %zu B, measured %zu B\n", token, int(language), month, weekday, f.predicted, f.measured);
          assert(f.predicted >= f.measured);
        }
  }
  printf("estimate sweep: %d cases (6 tokens x 6 languages x 12 months x 7 weekdays)\n", sweepCases);
  // A translation longer than the English text is the one that is expanded in
  // its language, so it is what the estimate must hold.
  {
    std::string json = "{\"spec\":2,\"theme\":{\"id\":\"lt\",\"name\":\"Lt\",\"author\":\"A\",\"version\":\"1\"},"
      "\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"},\"layers\":[";
    for (int i = 0; i < 2; ++i)   // the translations of a theme hold 1,024 B at most
      json += std::string(i ? "," : "") + "{\"id\":\"t" + std::to_string(i) + "\",\"type\":\"text\",\"x\":0,\"y\":" + std::to_string(i * 20) +
              ",\"size\":16,\"color\":\"#ffffff\",\"value\":{\"en\":\"short\",\"pt\":\"" + std::string(100, 'p') + "\",\"es\":\"" +
              std::string(14, 'e') + "\",\"fr\":\"" + std::string(61, 'f') + "\",\"de\":\"" + std::string(31, 'd') + "\",\"it\":\"" + std::string(16, 'i') + "\"}}";
    json += "]}";
    for (uint8_t language = 0; language < 6; ++language)
      expectEstimate(("long translation " + std::to_string(language)).c_str(), footprint(json, true, language), 2);   // loose: the bound holds the longest language whichever is on
  }
  // Layers that are not text hold no string: the states only (the show-rule themes).
  expectEstimate("show: 31 layers", footprint(showManifest({31, 27, 45, 1}, "weather.code", true), true, 0));
  expectEstimate("show: 9 layers", footprint(showManifest({9, 36, 144, 4}, "weather.code", true), true, 0));
  printf("estimate: %d cases, never under the engine's bytes, at most %zu B over\n", estimateCases, worstOver);
}

// ---- The slots of the picture layers (#183) ----
//
// Each image or animation layer holds a slot (AssetSlot) for the header of
// the file it draws, in one block the engine allocates (Engine::slots()).
// engineBytes() must count it, in the same change that allocates it. This
// is the case the "estimate against running" test needs: a package built in
// memory, the way load() runs it (Package, setTheme, update, one rendered
// frame), with N picture layers among text layers, against the same theme
// with the pictures replaced by rectangles (the same number of layers, no
// slot). What the heap holds more, and what engineBytes() says more, is the
// slots: one block of N slots, charged as the device charges it.
struct MemorySource : Source {
  std::string bytes;
  uint32_t size() const override { return bytes.size(); }
  bool read(uint32_t offset, void* dest, size_t count) override {
    if (offset > bytes.size() || count > bytes.size() - offset) return false;
    memcpy(dest, bytes.data() + offset, count);
    return true;
  }
};
// `layers` layers, `pictures` of them 2 x 2 images (or, with `rectangles`,
// rectangles of the same place), spread among text layers of one short word.
static std::string slotPackage(int layers, int pictures, bool rectangles) {
  std::string manifest = R"({"spec":2,"theme":{"id":"slots","name":"Slots","author":"Me","version":"1"},)"
                         R"("display":{"width":240,"height":240,"background":"#000000"},"layers":[)";
  std::string files;
  int made = 0;
  for (int k = 0; k < layers; ++k) {
    if (k) manifest += ",";
    const std::string at = "\"x\":" + std::to_string(k * 3) + ",\"y\":" + std::to_string(k * 5);
    if ((k + 1) * pictures / layers > k * pictures / layers) {
      const std::string name = "i" + std::to_string(made++) + ".png";
      if (rectangles) {
        manifest += "{\"id\":\"p" + std::to_string(k) + "\",\"type\":\"shape\",\"shape\":\"rectangle\"," + at + ",\"width\":2,\"height\":2,\"fill\":\"#ffffff\"}";
        continue;
      }
      manifest += "{\"id\":\"p" + std::to_string(k) + "\",\"type\":\"image\"," + at + ",\"source\":\"" + name + "\"}";
      std::string image = "STI1";
      put16(image, 2); put16(image, 2);
      image += char(0);
      image.append(3, '\0');
      for (int i = 0; i < 4; ++i) put16(image, 0xf800 + made * 4 + i);
      const std::string path = name + ".sti";
      put16(files, path.size()); put32(files, image.size()); files += path + image;
    } else {
      manifest += "{\"id\":\"t" + std::to_string(k) + "\",\"type\":\"text\"," + at + ",\"size\":16,\"color\":\"#ffffff\",\"value\":\"word\"}";
    }
  }
  manifest += "]}";
  std::string out = "STH1";
  put16(out, (rectangles ? 0 : made) + 1);
  put16(out, 0);
  put16(out, 10); put32(out, manifest.size()); out += "theme.json" + manifest;
  return out + (rectangles ? std::string() : files);
}
struct SlotMeasure { size_t predicted; long added; };
// What load() does, for a package in memory: the estimate once the package is
// loaded, and what the heap holds more after the engine took the theme and
// drew a frame.
static SlotMeasure slotMeasure(const std::string& bytes) {
  MemorySource source;
  source.bytes = bytes;
  Theme theme;
  std::string error;
  SlotMeasure m{};
  live = peak = largest = 0;
  counting = true;
  {
    Package package(source);
    bool ok = package.load(theme, error);
    if (!ok) std::cerr << error << '\n';
    assert(ok);
    const long afterLoad = deviceLive;
    m.predicted = engineBytes(theme);
    Engine engine;
    engine.setTheme(std::move(theme), 0);
    tm time{};
    time.tm_year = 126; time.tm_mon = 9; time.tm_mday = 23; time.tm_wday = 5; time.tm_yday = 295;
    time.tm_hour = 16; time.tm_min = 15;
    std::vector<Rect> dirty = engine.update(1000, &time);
    NoDisplay display;
    assert(render(engine, dirty, package, display));
    m.added = deviceLive - afterLoad;
  }
  counting = false;
  return m;
}
// A manifest with `pictures` image layers and `texts` text layers, for footprint():
// the parse, setTheme() and a first update(), with no package and no frame drawn.
static std::string pictureManifest(int pictures, int texts) {
  std::string json = "{\"spec\":2,\"theme\":{\"id\":\"est\",\"name\":\"Est\",\"author\":\"A\",\"version\":\"1\"},"
    "\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"},\"layers\":[";
  for (int i = 0; i < pictures + texts; ++i) {
    if (i) json += ",";
    if (i < pictures) json += "{\"id\":\"p" + std::to_string(i) + "\",\"type\":\"image\",\"x\":0,\"y\":" + std::to_string(i) + ",\"source\":\"i" + std::to_string(i) + ".png\"}";
    else json += "{\"id\":\"t" + std::to_string(i) + "\",\"type\":\"text\",\"x\":0,\"y\":" + std::to_string(i) + ",\"size\":16,\"color\":\"#ffffff\",\"value\":\"word\"}";
  }
  return json + "]}";
}
// A manifest with one letter for each layer: s a rectangle, t a text of `length` characters,
// l a text with a loop scroll, b a text with a bounce scroll, p an image.
static std::string kindsManifest(const std::string& kinds, size_t length = 4) {
  std::string json = "{\"spec\":2,\"theme\":{\"id\":\"est\",\"name\":\"Est\",\"author\":\"A\",\"version\":\"1\"},"
    "\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"},\"layers\":[";
  for (size_t i = 0; i < kinds.size(); ++i) {
    if (i) json += ",";
    const std::string id = "\"id\":\"k" + std::to_string(i) + "\",", at = "\"x\":" + std::to_string(i % 200) + ",\"y\":" + std::to_string(i * 5 % 200);
    switch (kinds[i]) {
      case 's': json += "{" + id + "\"type\":\"shape\",\"shape\":\"rectangle\"," + at + ",\"width\":2,\"height\":2,\"fill\":\"#ffffff\"}"; break;
      case 'p': json += "{" + id + "\"type\":\"image\"," + at + ",\"source\":\"i" + std::to_string(i) + ".png\"}"; break;
      default: {
        json += "{" + id + "\"type\":\"text\"," + at + ",\"size\":16,\"color\":\"#ffffff\",\"value\":\"" + std::string(length, 'z') + "\"";
        if (kinds[i] == 'l') json += ",\"scroll\":{\"width\":60,\"speed\":20,\"mode\":\"loop\",\"pause\":500,\"gap\":10}";
        if (kinds[i] == 'b') json += ",\"scroll\":{\"width\":60,\"speed\":20,\"mode\":\"bounce\",\"pause\":500}";
        json += "}";
      }
    }
  }
  return json + "]}";
}
static std::string repeated(const char* pattern, size_t count) {
  std::string out;
  for (size_t i = 0; i < count; ++i) out += pattern[i % strlen(pattern)];
  return out;
}
static void testSlotsCounted() {
  // The estimate against the parse and setTheme() alone (footprint()): the slots are
  // allocated by setTheme(), so the measurement holds them without a package.
  expectEstimate("1 picture layer, 3 texts", footprint(pictureManifest(1, 3), true, 0));
  expectEstimate("5 picture layers, 10 texts", footprint(pictureManifest(5, 10), true, 0));
  expectEstimate("all picture layers", footprint(pictureManifest(int(MaxLayers), 0), true, 0));
  // MaxLayers picture layers hold more than MaxLayers rectangles by one block of MaxLayers slots:
  // 648 B at 32, 808 B at 40 (20 B a slot, 4 B of header, whole blocks of 8). The two
  // pinned values are written out; any other limit is held to the rule that gives them.
  // (Not text layers any more: those have a list of their own, one string each.)
  {
    const size_t slotBlock = footprint(kindsManifest(std::string(MaxLayers, 'p')), true, 0).measured - footprint(kindsManifest(std::string(MaxLayers, 's')), true, 0).measured;
    assert(slotBlock == (MaxLayers * sizeof(AssetSlot) + 4 + 7) / 8 * 8);
    if (MaxLayers == 32) assert(slotBlock == 648);
    if (MaxLayers == 40) assert(slotBlock == 808);
  }
  // The heap charge of N slots written out: 20 bytes each, 4 bytes of header,
  // whole blocks of 8: 1 -> 24, 5 -> 104, 8 -> 168, 32 -> 648, 40 -> 808.
  // A case with more layers than the build allows is not run (the 32 build).
  const struct { int layers, pictures; size_t charge; } cases[] = {
      {7, 1, 24}, {15, 5, 104}, {20, 8, 168}, {32, 2, 48}, {32, 32, 648}, {32, 31, 624}, {6, 6, 128}, {40, 40, 808}};
  for (const auto& c : cases) {
    if (size_t(c.layers) > MaxLayers) continue;
    const SlotMeasure with = slotMeasure(slotPackage(c.layers, c.pictures, false));
    const SlotMeasure without = slotMeasure(slotPackage(c.layers, c.pictures, true));
    ++estimateCases;
    printf("slots: %2d picture layers of %2d: sizeof(AssetSlot) %zu, block %3zu B; engine adds %5ld B (%5ld B with rectangles), estimate %5zu B (%5zu B)\n",
           c.pictures, c.layers, sizeof(AssetSlot), c.charge, with.added, without.added, with.predicted, without.predicted);
    // The engine holds the slots, and the estimate counts them: the same number of bytes.
    assert(with.added - without.added == long(c.charge));
    assert(long(with.predicted) - long(without.predicted) == long(c.charge));
    // And the estimate stays an upper bound that is not loose: layers with a short text are exact.
    assert(with.predicted >= size_t(with.added));
    assert(with.predicted - size_t(with.added) <= 8);
    assert(without.predicted >= size_t(without.added));
    assert(without.predicted - size_t(without.added) <= 8);
  }
  assert(sizeof(AssetSlot) == 20);
}
// A picture layer's path is not a text (issue #183, pull request 3). A text layer's text and a picture layer's path are one string
// of the Layer, and the estimate counts only a text layer's: a 110-byte path next to a short text would be over 100 bytes of text
// otherwise, in every picture layer.
static void testPicturePathsAreNotText() {
  std::string json = "{\"spec\":2,\"theme\":{\"id\":\"est\",\"name\":\"Est\",\"author\":\"A\",\"version\":\"1\"},"
    "\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"},\"layers\":[";
  const int pictures = 8, texts = 3;
  for (int i = 0; i < pictures + texts; ++i) {
    if (i) json += ",";
    const std::string path = "i/" + std::string(106, 'p') + char('a' + i % 26) + char('a' + i / 26);   // 110 bytes
    if (i < pictures / 2) json += "{\"id\":\"p" + std::to_string(i) + "\",\"type\":\"image\",\"x\":0,\"y\":" + std::to_string(i) + ",\"source\":\"" + path + "\"}";
    else if (i < pictures) json += "{\"id\":\"p" + std::to_string(i) + "\",\"type\":\"animation\",\"x\":0,\"y\":" + std::to_string(i) + ",\"width\":4,\"height\":4,\"source\":\"" +
      path.substr(0, 100) + "\",\"frames\":2,\"fps\":1,\"loop\":true}";
    else json += "{\"id\":\"t" + std::to_string(i) + "\",\"type\":\"text\",\"x\":0,\"y\":" + std::to_string(i) + ",\"size\":16,\"color\":\"#ffffff\",\"value\":\"word\"}";
  }
  json += "]}";
  const Footprint f = footprint(json, true, 0);
  printf("picture paths of 110 bytes (%d pictures, %d texts): engine adds %zu B, estimate %zu B\n", pictures, texts, f.measured, f.predicted);
  expectEstimate("pictures with long paths, short texts", f);
  // The same layers with a short path cost the engine the same, and the estimate says so.
  std::string shortJson = json;
  for (size_t at = shortJson.find("i/ppp"); at != std::string::npos; at = shortJson.find("i/ppp", at + 1)) {
    size_t end = shortJson.find('"', at);
    shortJson.replace(at, end - at, "i/p");
  }
  const Footprint g = footprint(shortJson, true, 0);
  assert(g.measured == f.measured);
  assert(g.predicted == f.predicted);
}

// ---- The text list and the schedule list of the engine (#183, PR 2) ----
//
// A running theme holds one LayerState for every layer. The text of a text layer
// and the schedule of a scrolling text layer are not in it: they sit in lists
// (Engine::texts_, Engine::scrolls_) that have an entry only for the layers
// that need one, in blocks like the states. engineBytes() must count both lists in
// the same change that makes them. Each case below measures the engine with
// the parse and setTheme() and a first update() (footprint()), and holds the
// estimate to what the heap holds: never under it and, for short texts, at
// most 8 bytes over, so a term that counts too little or too much fails here.
// A case that fails is counted and reported, and testStateLists() fails at its end, so one run shows every case.
static int listFailures = 0;
static void expectBytes(const char* what, long got, long want) {
  ++estimateCases;
  printf("lists: %-52s %6ld B\n", what, got);
  if (got != want) {
    fprintf(stderr, "lists %s: got %ld B, expected %ld B\n", what, got, want);
    ++listFailures;
  }
}
// The estimate against the heap, for layers whose text has no token: never under, and at most 8 bytes over.
static void expectTight(const char* what, const Footprint& f) {
  ++estimateCases;
  printf("lists: %-52s engine adds %5zu B, estimate %5zu B\n", what, f.measured, f.predicted);
  if (f.predicted < f.measured || f.predicted - f.measured > 8) {
    fprintf(stderr, "lists %s: predicted %zu B, measured %zu B\n", what, f.predicted, f.measured);
    ++listFailures;
  }
}
static void testStateLists() {
  // The record of a layer's state: its text (24 B) and its scroll schedule (20 B) are no longer in it.
  ++estimateCases;
  printf("lists: sizeof(LayerState) %zu, sizeof(ResolvedLayer) %zu\n", sizeof(LayerState), sizeof(ResolvedLayer));
  if (sizeof(LayerState) > 48) {
    fprintf(stderr, "lists: sizeof(LayerState) %zu, expected at most 48\n", sizeof(LayerState));
    ++listFailures;
  }
  // The resolved values: 4 coordinates of 16 bits, 8 sizes of one byte, 3 colours, one flag.
  if (sizeof(ResolvedLayer) > 24) {
    fprintf(stderr, "lists: sizeof(ResolvedLayer) %zu, expected at most 24\n", sizeof(ResolvedLayer));
    ++listFailures;
  }
  // 20 shapes and 2 texts: the text list holds 2 entries, not 22. Its block is one index entry (12 B, charged 16) and
  // 2 strings of 24 B (48 B, charged 56): 72 B more than the same theme with 22 shapes.
  const Footprint shapes = footprint(kindsManifest(std::string(22, 's')), true, 0);
  const Footprint twoTexts = footprint(kindsManifest(std::string(20, 's') + "tt"), true, 0);
  expectBytes("20 shapes + 2 texts: the text list", long(twoTexts.measured) - long(shapes.measured), 72);
  expectBytes("22 shapes: the engine adds", long(shapes.measured), 1200 - 72);
  expectBytes("20 shapes + 2 texts: the engine adds", long(twoTexts.measured), 1200);
  expectTight("22 shapes", shapes);
  expectTight("20 shapes + 2 texts", twoTexts);
  // Many texts: 32 texts are one block of 768 B (charged 776) and its index (16).
  const std::string texts32 = std::string(32, 't');
  const Footprint manyTexts = footprint(kindsManifest(texts32), true, 0), manyShapes = footprint(kindsManifest(std::string(32, 's')), true, 0);
  expectBytes("32 texts instead of 32 shapes: the text list", long(manyTexts.measured) - long(manyShapes.measured), 792);
  expectTight("32 texts", manyTexts);
  expectTight("32 shapes", manyShapes);
  // Scrolling layers among plain texts: a schedule is 20 B, in blocks of 38: 4 of them are one index entry (16) and 80 B (charged 88).
  const std::string plain8 = "tttttttt", scrolling8 = "tlbtlbtt";
  expectBytes("8 texts, 4 of them scrolling: the schedule list",
              long(footprint(kindsManifest(scrolling8), true, 0).measured) - long(footprint(kindsManifest(plain8), true, 0).measured), 16 + 88);
  expectBytes("32 scrolling texts: the schedule list",
              long(footprint(kindsManifest(repeated("lb", 32)), true, 0).measured) - long(footprint(kindsManifest(texts32), true, 0).measured), 16 + 648);
  expectTight("8 texts, 4 of them scrolling", footprint(kindsManifest(scrolling8), true, 0));
  expectTight("32 scrolling texts", footprint(kindsManifest(repeated("lb", 32)), true, 0));
  expectTight("loop and bounce among plain texts, 24 layers", footprint(kindsManifest(repeated("tltbtt", 24)), true, 0));
  // Pictures among texts and shapes.
  expectTight("pictures, shapes and texts, 20 layers", footprint(kindsManifest(repeated("pstp", 20)), true, 0));
  expectTight("pictures and scrolling texts, 16 layers", footprint(kindsManifest(repeated("plpb", 16)), true, 0));
  // A mix at the layer limit, short texts and longer ones.
  expectTight("a mix at MaxLayers", footprint(kindsManifest(repeated("tsplbtssb", MaxLayers)), true, 0));
  expectTight("a mix at MaxLayers, 20 characters", footprint(kindsManifest(repeated("tsplbtssb", MaxLayers), 20), true, 0));
  // The steps at which a text outgrows its string: 15, 16, 30 and 31 characters, plain and scrolling.
  for (size_t length : {size_t(15), size_t(16), size_t(30), size_t(31)}) {
    expectTight(("8 texts of " + std::to_string(length) + " characters").c_str(), footprint(kindsManifest("tttttttt", length), true, 0));
    expectTight(("4 scrolling texts of " + std::to_string(length) + " characters").c_str(), footprint(kindsManifest("lblb", length), true, 0));
    expectEstimate(("6 mixed texts of " + std::to_string(length) + " characters").c_str(), footprint(kindsManifest("tlsbpt", length), true, 0));
  }
  if (listFailures) fprintf(stderr, "lists: %d cases failed\n", listFailures);
  assert(listFailures == 0);
}

// ---- A label with no token holds exactly its text (#205, item 6) ----
//
// The engine copies a text with no "{" as it is: its string takes the length and one byte, in one allocation, not
// the steps of a string that grew a character at a time (15, 30, 60, 120, 240). A text with a token keeps the steps.
// Each case holds a number worked out by hand: what one more label of `length` characters adds over a label of 4
// (which lives in the string itself), as the engine holds it and as engineBytes() says it.
static void testPlainTextRoom() {
  const Footprint word = footprint(textManifest(1, [](int) { return std::string(4, 'w'); }), true, 0);
  for (size_t length : {size_t(15), size_t(16), size_t(17), size_t(29), size_t(30), size_t(31), size_t(32), size_t(59), size_t(60), size_t(61), size_t(100), size_t(128)}) {
    const Footprint f = footprint(textManifest(1, [&](int) { return std::string(length, 'p'); }), true, 0);
    const long room = length > 15 ? long(heapCharge(length + 1)) : 0;
    expectBytes(("1 label of " + std::to_string(length) + ": the engine adds").c_str(), long(f.measured) - long(word.measured), room);
    expectBytes(("1 label of " + std::to_string(length) + ": the estimate adds").c_str(), long(f.predicted) - long(word.predicted), room);
  }
  // 8 labels of 31 characters: 8 strings of 32 bytes (charged 40), where the steps made them 61 (charged 72).
  const Footprint eight = footprint(textManifest(8, [](int) { return std::string(31, 'e'); }), true, 0);
  const Footprint eightWords = footprint(textManifest(8, [](int) { return std::string(4, 'w'); }), true, 0);
  expectBytes("8 labels of 31: the engine adds", long(eight.measured) - long(eightWords.measured), 8 * 40);
  expectBytes("8 labels of 31: the estimate adds", long(eight.predicted) - long(eightWords.predicted), 8 * 40);
  // 8 labels of 128 characters: 8 strings of 129 bytes (charged 136), where the steps made them 241 (charged 248).
  const Footprint longest = footprint(textManifest(8, [](int) { return std::string(128, 'l'); }), true, 0);
  expectBytes("8 labels of 128: the engine adds", long(longest.measured) - long(eightWords.measured), 8 * 136);
  expectBytes("8 labels of 128: the estimate adds", long(longest.predicted) - long(eightWords.predicted), 8 * 136);
  // Every length from 1 to 128, one label and eight: never under, and at most 8 bytes over.
  for (size_t length = 1; length <= 128; ++length) {
    expectTight(("1 plain label of " + std::to_string(length)).c_str(), footprint(textManifest(1, [&](int) { return std::string(length, 'a'); }), true, 0));
    expectTight(("8 plain labels of " + std::to_string(length)).c_str(), footprint(textManifest(8, [&](int) { return std::string(length, 'a'); }), true, 0));
  }
  // A text with a token is estimated as before: 8 texts of 26 characters and names are bounded at 36 (a string of 60,
  // charged 72), and held at 30 or 60 as the clock leaves them.
  const Footprint token = footprint(textManifest(8, [](int) { return std::string("{HH}:{MM}:{SS} {WEEKDAY} {MONTH} {DD}"); }, 2), true, 0);
  expectBytes("8 texts with tokens: the estimate adds", long(token.predicted) - long(eightWords.predicted), 8 * 72);
  expectEstimate("8 texts with tokens", token, 8);
  // Plain and token texts side by side, and translations of both kinds in one layer: never under whichever is shown.
  std::string json = "{\"spec\":2,\"theme\":{\"id\":\"mix\",\"name\":\"Mix\",\"author\":\"A\",\"version\":\"1\"},"
    "\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"},\"layers\":[";
  const std::string plain61(61, 'u'), plain20(20, 'v'), plain31(31, 'w');
  json += "{\"id\":\"a\",\"type\":\"text\",\"x\":0,\"y\":0,\"size\":16,\"color\":\"#ffffff\",\"value\":{\"en\":\"" + plain31 + "\",\"pt\":\"" + plain20 +
          "{MONTH}\",\"es\":\"" + plain61 + "\",\"fr\":\"x\",\"de\":\"" + plain20 + "{WEEKDAY}\",\"it\":\"" + plain31 + "\"}},";
  json += "{\"id\":\"b\",\"type\":\"text\",\"x\":0,\"y\":20,\"size\":16,\"color\":\"#ffffff\",\"value\":{\"en\":\"" + plain20 + "{WEEKDAY} {MONTH}\",\"pt\":\"" +
          std::string(40, 'z') + "\"}},";
  json += "{\"id\":\"c\",\"type\":\"text\",\"x\":0,\"y\":40,\"size\":16,\"color\":\"#ffffff\",\"value\":\"" + plain31 + "\"},";
  json += "{\"id\":\"d\",\"type\":\"text\",\"x\":0,\"y\":60,\"size\":16,\"color\":\"#ffffff\",\"value\":\"" + plain20 + "{YYYY}\"}]}";
  for (uint8_t language = 0; language < 6; ++language)
    expectEstimate(("plain and token texts, language " + std::to_string(language)).c_str(), footprint(json, true, language), 4);
  if (listFailures) fprintf(stderr, "plain text room: %d cases failed\n", listFailures);
  assert(listFailures == 0);
}

int main(int argc, char** argv) {
  setvbuf(stdout, nullptr, _IONBF, 0);   // a failed assert must not eat the table above it
  // --estimate <package>...: the estimate against what the engine adds to each
  // package (the test packages of the #132 series), and what the check before
  // the build decides about it on a device that leaves 14.6 to 15.6 KB free
  // without a theme (DeviceFreeLow, DeviceFreeHigh).
  if (argc > 2 && strcmp(argv[1], "--estimate") == 0) {
    for (int i = 2; i < argc; ++i) {
      Usage u = load(argv[i]);
      const long added = u.added;
      printf("%-36s adds %5ld B  predicted %5zu B  over %4ld B\n", argv[i], added, u.predicted, long(u.predicted) - added);
      assert(long(u.predicted) >= added);
      assert(long(u.predicted) - added <= long(overBound(size_t(added))));
    }
    std::cout << "package estimate tests passed\n";
    return 0;
  }
  // --refused <package>...: the check before the build refuses each package, at
  // the high end of what the device leaves free (so a refusal is certain).
  // --accepted <package>...: it lets each package through at the low end.
  // --accepted-high <package>...: it lets each package through at the high end
  // (a package that is refused at the low end and let through at the high one).
  // The largest block is taken as ample: it is the pure check's own test.
  const bool refused = argc > 2 && strcmp(argv[1], "--refused") == 0;
  const bool acceptedHigh = argc > 2 && strcmp(argv[1], "--accepted-high") == 0;
  if (refused || acceptedHigh || (argc > 2 && strcmp(argv[1], "--accepted") == 0)) {
    // The block limit is the parser's (ThemeMode::ParseLargestBlock, 1,536 B;
    // test_margin.cpp holds the value). The block passed below is always ample.
    const MarginLimits limits{uint32_t(WifiReserveFreeHeap), 1536};
    for (int i = 2; i < argc; ++i) {
      Usage u = load(argv[i]);
      // The model above says a loaded theme leaves DeviceFree - running (the
      // host's "running", charged as this host's malloc charges). The heap at
      // the check is that plus what the engine then adds (counted as the
      // device charges it), so what the theme leaves is what the model says,
      // less any excess in the estimate.
      const long freeAtCheck = freeHeapAtCheck(refused || acceptedHigh ? DeviceFreeHigh : DeviceFreeLow, u.running, u.added);
      const bool tooBig = tooBigToBuild(uint32_t(freeAtCheck), 8192, uint32_t(u.predicted), limits);
      printf("%-36s free at the check %6ld B  predicted %5zu B  leaves %6ld B  reserve %u B  %s\n", argv[i], freeAtCheck,
             u.predicted, freeAtCheck - long(u.predicted), unsigned(WifiReserveFreeHeap), tooBig ? "refused" : "accepted");
      assert(tooBig == refused);
    }
    std::cout << (refused ? "refused-before-build tests passed\n" : "accepted-before-build tests passed\n");
    return 0;
  }
  testModelArithmetic();
  testEstimate();
  testSlotsCounted();
  testStateLists();
  testPlainTextRoom();
  testPicturePathsAreNotText();
  // A show rule holds its ranges itself (4 floats a side) and names its source
  // by index: 40 bytes, no string and no vector of its own.
  if (sizeof(ShowRule) > 40) fprintf(stderr, "sizeof(ShowRule) %zu\n", sizeof(ShowRule));
  assert(sizeof(ShowRule) <= 40);
  testShowRules();
  testLayerCap();
  testWorstValidSource();
  testDataReply();
  testDataReplyLists();
  testBlockList();
  testStopTables();
  testFrameBinding();
  testGroupBinding();
  testDecimalsRecord();
  testManyEntries();
  testRunsOddCases();
  testRunsDuplicates();
  testRunsRowReads();
  testRunsMemory();
  testThemeIndex();
  testListReply();
  testLocalizedTheme();
  testShortTranslations();
  // The fetched values: one list in the engine (placed here, away from the lines that other pull requests touch).
  testFetchedValuesInTheEngine();
  testNothingChangedCostsNothing();
  const char* examples[] = {"examples/themes/pixel-room.stheme", "examples/themes/live-status.stheme",
                            "examples/themes/terminal-ops.stheme"};
  // --below-reserve <package>...: each package leaves LESS than the Wi-Fi
  // reserve free on the device (the 32x65 package that crashed a plain 3.8.0
  // device; the 32x20 one that was the first to hold under 5 KB). With the
  // high end of the model, so a refusal is certain, not only likely.
  if (argc > 2 && strcmp(argv[1], "--below-reserve") == 0) {
    for (int i = 2; i < argc; ++i) {
      Usage u = load(argv[i]);
      const long left = long(DeviceFreeHigh) - long(u.running);
      printf("%-36s running %5zu B  leaves at most %6ld B  reserve %u B\n", argv[i], u.running, left, unsigned(WifiReserveFreeHeap));
      assert(left < long(WifiReserveFreeHeap));
    }
    std::cout << "below-reserve tests passed\n";
    return 0;
  }
  bool report = argc > 1;
  for (int i = 1; i < argc; ++i) {
    Usage u = load(argv[i]);
    printf("%-36s peak %5zu B  loaded %5zu B  theme %5zu B  running %5zu B  largest block %5zu B\n",
           argv[i], u.peak, u.loaded, u.theme, u.running, u.largest);
  }
  if (report) return 0;
  for (const char* path : examples) {
    Usage u = load(path);
    if (u.peak > LoadPeakBudget || u.largest > LargestBlockBudget || u.running > RunningBudget)
      fprintf(stderr, "%s: peak %zu B (budget %zu), largest block %zu B (budget %zu), running %zu B (budget %zu)\n",
              path, u.peak, LoadPeakBudget, u.largest, LargestBlockBudget, u.running, RunningBudget);
    assert(u.peak <= LoadPeakBudget);
    assert(u.largest <= LargestBlockBudget);
    assert(u.running <= RunningBudget);
    // A bundled theme must leave at least the Wi-Fi reserve, or the load
    // margin would refuse it on the device.
    const long left = bundledLeftFree(DeviceFreeLow, u.running);
    if (!bundledFits(DeviceFreeLow, u.running))
      fprintf(stderr, "%s: leaves about %ld B free, the reserve is %u B\n", path, left, unsigned(WifiReserveFreeHeap));
    assert(bundledFits(DeviceFreeLow, u.running));
  }
  std::cout << "theme memory tests passed\n";
}
