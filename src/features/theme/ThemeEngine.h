#pragma once
// Portable, declarative V1 model. No Arduino, filesystem, or notification policy.
#include "BlockList.h"
#include "Languages.h"
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <limits>
#include <string>
#include <vector>

namespace smalltv {
constexpr int CanvasSize = 240;
constexpr size_t MaxManifest = 16384;
#define SMALLTV_STRINGIFY_(x) #x
#define SMALLTV_STRINGIFY(x) SMALLTV_STRINGIFY_(x)
// The most layers a theme may have. Release images allow 40, the default (a
// package with more layers does not load on them). A build may set another:
// -DTHEME_MAX_LAYERS=<n>, 1 to 255 (a show rule keeps its layer in one byte),
// a lower number than 40 too.
// Write <n> as a plain decimal: a leading zero or 0x is refused below (040 is octal 32 to the compiler).
// A layer costs RAM: its record in the theme and its state in the engine, and
// 2 bytes of stack in render() (its handle array). The packer and the skill
// check against the same number from SMALLTV_THEME_MAX_LAYERS.
#ifndef THEME_MAX_LAYERS
#define THEME_MAX_LAYERS 40
#endif
// The compiler reads 040 as octal 32 and 0x28 as 40, while the error text and the
// tools read the digits as typed: so the flag must be a plain decimal, checked
// on its text (first character 1-9, then digits only).
constexpr bool themeDigitsOnly(const char* s) { return *s == 0 || (*s >= '0' && *s <= '9' && themeDigitsOnly(s + 1)); }
constexpr bool themePlainDecimal(const char* s) { return *s >= '1' && *s <= '9' && themeDigitsOnly(s + 1); }
static_assert(themePlainDecimal(SMALLTV_STRINGIFY(THEME_MAX_LAYERS)),
              "THEME_MAX_LAYERS must be a plain decimal number (no leading zero, no 0x): 040 is octal to the compiler");
static_assert(THEME_MAX_LAYERS >= 1 && THEME_MAX_LAYERS <= 255,
              "THEME_MAX_LAYERS must be 1 to 255 (a show rule keeps its layer in one byte)");
constexpr size_t MaxLayers = THEME_MAX_LAYERS;
constexpr size_t MaxDataSources = 4;
constexpr size_t MaxDataFields = 8;
// The RAM all non-English texts of one theme may take together (spec 2
// localized text): each entry's size plus its text where it spills to the heap.
constexpr size_t MaxTranslationBytes = 1024;
constexpr size_t MaxFonts = 4;

// Integer pixel rectangle. w/h <= 0 means empty, not "invalid" -- callers rely
// on that to skip drawing without a separate validity flag.
struct Rect {
  int x = 0, y = 0, w = 0, h = 0;
  Rect() = default;
  Rect(int x_, int y_, int w_, int h_) : x(x_), y(y_), w(w_), h(h_) {}
  bool empty() const { return w <= 0 || h <= 0; }
};
Rect intersect(Rect a, Rect b);
Rect unite(Rect a, Rect b);
// The box a layer last painted, which every layer of a running theme keeps: a Rect in four 16-bit
// numbers. Everything but a very wide text is a few hundred pixels at most, and is kept as it is. A
// text can be wider than 16 bits (25 data tokens of 31 characters at size 96 are 56,000 pixels), and
// its box is then cut to a window of -16384 to 16383 on each axis. The window holds the whole canvas,
// so what the box covers of 0..240 is what the Rect covered, whichever end the text is anchored at;
// a box never wraps. This is the one place a box is narrowed.
struct Box {
  int16_t x = 0, y = 0, w = 0, h = 0;
  static constexpr int Low = -16384, High = 16383;
  __attribute__((noinline)) static Box from(Rect r) {   // out of line: inlined in update() it costs 16 B of its frame on the device
    Box box;
    cut(r.x, r.w, box.x, box.w);
    cut(r.y, r.h, box.y, box.h);
    return box;
  }
  Rect rect() const { return Rect(x, y, w, h); }
 private:
  // One axis: from `at` for `length`, as far as it lies in the window; a box with no length stays
  // where it is (an empty one keeps its place, which a union with it ignores).
  static void cut(int at, int length, int16_t& outAt, int16_t& outLength) {
    const int begin = at < Low ? Low : at > High ? High : at;
    int end = at + length;
    if (end > High) end = High;
    outAt = static_cast<int16_t>(begin);
    outLength = static_cast<int16_t>(length > 0 && end > begin ? end - begin : 0);
  }
};
bool validId(const std::string& id);
bool validPath(const std::string& path);

// Every number a layer stores fits in 16 bits: the parser limits coordinates
// to -240..479, sizes to 240 and a scroll pause to 10,000 ms. A running theme
// keeps every layer and its state in RAM, and on the ESP8266 the 16-bit
// fields and 1-byte enums are what leave room for the web server and WiFi.
using Coord = int16_t;
// True when every integer from `lo` to `hi` fits `T` (a type of at most 16 bits, or int): the ends do. Fields::number() asks it
// before it stores a manifest number in a field, so that a range the field cannot hold never wraps a number into it.
template <typename T>
constexpr bool rangeFits(long lo, long hi) {
  return lo >= static_cast<long>(std::numeric_limits<T>::min()) && hi <= static_cast<long>(std::numeric_limits<T>::max());
}

enum class LayerType : uint8_t { Text, Image, Animation, Shape };
// Arc, Hand and Ticks are spec 2 (#31). Angles are whole degrees, 0 at 12 o'clock
// and growing clockwise.
enum class Shape : uint8_t { Rectangle, Circle, Line, Arc, Hand, Ticks };
enum class ScrollMode : uint8_t { Loop, Bounce };

// Declared on a text layer to scroll content wider than its viewport. `width`
// is the viewport, not the text; `gap` only matters in loop mode, where it is
// the blank run between the end of one copy and the start of the next.
struct Scroll {
  // The manifest bounds them: width and speed 1..240, gap 0..240 (bytes), pause 0..10,000 ms (16 bits).
  uint16_t pauseMs = 1000;
  bool enabled = false;
  ScrollMode mode = ScrollMode::Loop;
  uint8_t width = 0, speed = 0, gap = 24;
};

// Every property a `bind` object may target. Which ones apply to which layer
// type is enforced by `applicable()` in the .cpp, not by this enum.
enum class BoundProperty : uint8_t {
  X, Y, Width, Height, Radius, CornerRadius, X2, Y2, Size, StrokeWidth,
  ScrollWidth, ScrollSpeed, Color, Fill, Stroke, Angle, Sweep,
  Frame   // an animation's frame number (spec 2); not a Resolved property, see Engine::resolveLayer()
};

// Linear map from a fetched number to an integer property. See
// resolveNumericBinding() for the exact rounding/clamping rule.
struct NumericBinding {
  double input0 = 0, input1 = 1;
  int output0 = 0, output1 = 1;
  bool clamp = true;
};
// One threshold in a ColorBinding. Stops must be inserted in strictly
// increasing `at` order; the parser enforces this, resolveColorBinding()
// relies on it.
struct ColorStop {
  double at = 0;
  uint16_t value = 0;
};
struct ColorBinding {
  std::vector<ColorStop> stops;
};
// A `source` that names a value the engine knows (spec 2, #31) instead of a
// declared data field. `time.*` comes from the clock handed to update();
// `device.*` is optional and comes from the firmware (setDeviceValues()), so
// the binding keeps its name in `source` and has no enum entry of its own.
enum class BuiltIn : uint8_t {
  None, TimeSecond, TimeMinute, TimeHour, TimeHour12, TimeSecondOfDay, TimeDay, TimeMonth, TimeWeekday, TimeMoon, Device
};
// "time.minute" and the like give their BuiltIn; "device.<name>" for a name
// the spec lists gives Device. Anything else, including a data field, is None.
BuiltIn builtInSource(const std::string& source);
// A `time.*` source's value for a broken-down time.
double timeValue(BuiltIn which, const tm& time);
// One `bind` entry: a single property driven by a single declared data field,
// through either a numeric mapping or a color-stop table (never both).
// For BoundProperty::Frame, `stepped` says the frame comes from `colors.stops`
// (each stop's `value` is a frame number) instead of from `numeric`.
struct Binding {
  BoundProperty property = BoundProperty::X;
  BuiltIn builtin = BuiltIn::None;
  std::string source;
  bool color = false, stepped = false;
  NumericBinding numeric;
  ColorBinding colors;
};
// Per-frame result of applying a layer's bindings to the latest fetched
// values, falling back to the static Layer fields wherever no binding (or a
// binding with a missing/non-finite source) applies. Never persisted; the
// parsed Theme stays immutable.
struct ResolvedLayer {
  // A position and an angle can be negative and range to 479: 16 bits.
  Coord x = 0, y = 0, x2 = 0, y2 = 0;
  // The sizes are never above 240 (the parser refuses more and a binding is clamped to its
  // property's range, resolveLayer()), so each is one byte. A bound size comes in through
  // narrowToByte() in ThemeEngine.cpp only; a Layer's own sizes are bytes.
  uint8_t width = 0, height = 0, radius = 0, cornerRadius = 0;
  uint8_t size = 16, strokeWidth = 1, scrollWidth = 0, scrollSpeed = 0;
  uint16_t color = 0xffff, fill = 0, stroke = 0;
  // False while one of the layer's `show` rules does not hold.
  bool visible = true;
};
// One rule of a layer's `show` list: the layer is drawn only while every one
// of its rules holds. A rule holds when the value of `source` lies in
// one of its ranges (ends included; an open end is an infinity), or when the
// value is missing or not a number and `missing` is true. Rules live in one
// list on the Theme, not in each Layer, so themes without them pay nothing per
// layer. The ranges are in the rule (at most 4, as floats like the device's
// JSON numbers), and the source is two small indexes into the theme's declared
// data, not a string: a rule is 40 bytes, one element of the list, and
// allocates nothing else.
struct ShowRule {
  float low[4] = {};    // range i is low[i] to high[i], both ends included;
  float high[4] = {};   // -INFINITY or INFINITY is an open end
  uint8_t layer = 0;
  uint8_t count = 0;    // 1 to 4 ranges
  uint8_t source = 0;   // index into Theme::data (a data rule)
  uint8_t field = 0;    // index into that source's fields, or ShowAgeField
  // A time.* rule keeps its source in `builtin` instead (source and field are
  // then unused). These three fill the padding: the rule stays 40 bytes.
  uint16_t every = 0;   // 2 to 3600: the value is taken modulo this first; 0 = as it is
  BuiltIn builtin = BuiltIn::None;   // the time.* source; None for a data field
  bool missing = false;
};
// The `field` of a rule that reads `<source>.age` (spec 2).
constexpr uint8_t ShowAgeField = 255;
// The most `show` rules all layers of one theme may have together. The rules
// are reserved at the number the manifest declares (so a theme with one rule
// does not open a whole block of them). A personal build with bigger themes
// may raise it: -DTHEME_MAX_SHOW_RULES=<n>, 40 bytes of RAM a rule. The default,
// 36, is the most rules a theme can hold (9 layers of 4 rules, 4 ranges each)
// and still load inside the 5,120 B budget of tests/theme/test_memory.cpp: 5,056 B
// at 36, 5,264 B at 37.
#ifndef THEME_MAX_SHOW_RULES
#define THEME_MAX_SHOW_RULES 36
#endif
constexpr size_t MaxShowRules = THEME_MAX_SHOW_RULES;
bool parseFiniteNumber(const std::string& value, double& number);
int resolveNumericBinding(const NumericBinding& binding, double value, int lo, int hi);
uint16_t resolveColorBinding(const ColorBinding& binding, double value);

// One parsed manifest layer. Fields that do not apply to `type`/`shape` keep
// their defaults and are simply never read by the renderer. The parser checks
// each layer's `id` (valid, unique) but does not keep it: nothing reads it
// once the theme is parsed, and every running layer would carry it in RAM.
struct Layer {
  // One string for what a layer shows or draws from, so that no layer holds two: a text layer's text (spec 2: the English text of
  // a localized layer, the others are Theme::translations), the manifest's `value`; an image layer's path, or an animation layer's
  // folder, without ".sti" (see assetPath()), the manifest's `source`. A shape layer uses neither, and nothing uses both.
  std::string content;
  std::vector<Binding> bindings;
  Scroll scroll;
  // The order of the fields is the record's size: on the device the 4-byte members come first, then the 2-byte ones, then the bytes,
  // so that nothing is padded (see the size check at the end of this file).
  uint16_t color = 0xffff, fill = 0, stroke = 0;
  // Positions, and angles (-360..360): the manifest allows -240..479 for the first four.
  Coord x = 0, y = 0, x2 = 0, y2 = 0;
  // `pauseFrames`: hidden frames after the last one in each loop (`pause`).
  uint16_t frames = 1, fps = 1, pauseFrames = 0;
  // Spec 2: this layer's other languages are Theme::translations[firstTranslation]
  // and the translationCount - 1 after it; 0 for a layer with a single text.
  uint16_t firstTranslation = 0;
  LayerType type = LayerType::Text;
  Shape shape = Shape::Rectangle;
  // Sizes are bytes: the manifest allows at most 240 for each of them (Fields::number() refuses more, and a range that does not
  // fit a byte). Two do not come from the manifest: an image layer's width and height are its picture's (Package::checkAssets(),
  // pictures are at most 240 on a side), and a package font's line height (6 to 96) is the `size` of a text layer that uses it.
  // The rotation shapes (spec 2) reuse fields rather than add their own, since
  // every running layer carries a Layer and a LayerState: arc is radius, x2 =
  // start, y2 = sweep; hand is radius = length, cornerRadius = tail, x2 = angle;
  // ticks is radius, x2 = count, y2 = length. A binding writes the resolved x2/y2.
  uint8_t width = 0, height = 0, radius = 0, size = 16, strokeWidth = 1, cornerRadius = 0;
  uint8_t anchorX = 0, anchorY = 0;
  uint8_t translationCount = 0;
  uint8_t font = 0;   // 1 + index into Theme::fonts; 0 is the built-in font
  uint8_t group = 0;  // bind.frame "group": frames per group, 0 = not grouped (the layer does not play)
  // The five flags are one byte. A bit-field has no default member initializer before C++20, so the constructor sets them; none of
  // them can be passed as a reference (a function that takes `bool&` or `const bool&` is given a copy).
  bool hasFill : 1;
  bool hasStroke : 1;
  bool loop : 1;         // an animation plays again after its last frame (the default)
  bool timeBound : 1;    // some binding reads a time.* source
  bool frameBound : 1;   // an animation whose frame is picked by a value (bind.frame)
  Layer() : hasFill(false), hasStroke(false), loop(true), timeBound(false), frameBound(false) {}
};
// One language's text of a localized text layer.
struct LocalizedText {
  uint8_t language = 0;   // index of Languages.h, never 0 (English is `value`)
  std::string text;
};
// `decimals` rounds the value where a text layer shows it (0-3 places, spec 2
// only); -1 means it is shown as fetched. Bindings always get the exact value.
struct ThemeDataField {
  std::string id, path;
  int8_t decimals = -1;
};
// One periodic JSON endpoint declared by a theme. `interval` is seconds
// between refreshes; `insecureTls` is the explicit opt-in an HTTPS source
// needs because this firmware's TLS path does not validate certificates.
struct ThemeDataSource {
  std::string id, url;
  uint32_t interval = 300;
  bool insecureTls = false;
  // Spec 2 only: a number in a field path picks a list element.
  bool listIndexes = false;
  // Spec 2 only: `url` holds {lat} and/or {lon}, which each fetch fills in with
  // the device location (fillLocationUrl, ThemeData.h).
  bool location = false;
  std::vector<ThemeDataField> fields;
};
// A data URL is at most 200 bytes, also after {lat} and {lon} are filled in.
constexpr size_t MaxDataUrl = 200;
// The longest text of a place: -90.00 for {lat} (6 bytes) and -180.00 for {lon} (7), 2 decimals. The
// width rule counts each span at that (the manifest at install, the skill's validator, the fill).
// LocationTextBytes is the room of the text of one value (the most that locationText writes: -999.00,
// for a value that is out of range).
constexpr size_t LocationLatBytes = 6;
constexpr size_t LocationLonBytes = 7;
constexpr size_t LocationTextBytes = 7;
// Counts the {lat} and {lon} spans of a data URL. False when something else is
// in it: another {...} span, a `{` that is not closed, or a lone `}`.
inline bool urlPlaceholders(const std::string& url, size_t& lats, size_t& lons) {
  bool clean = true;
  lats = lons = 0;
  for (size_t i = 0; i < url.size(); ++i) {
    if (url[i] == '}') clean = false;
    if (url[i] != '{') continue;
    if (url.compare(i, 5, "{lat}") == 0) ++lats;
    else if (url.compare(i, 5, "{lon}") == 0) ++lons;
    else { clean = false; continue; }
    i += 4;
  }
  return clean;
}
// The authority of an http:// or https:// URL, as HTTPClient::begin() reads it in the ESP8266 core and in
// the ESP32 core: the text after "://" up to the FIRST `/`, or to the end of the URL. A `?` or a `#` does
// not end it. False for a URL that is not http:// or https://.
inline bool urlAuthority(const std::string& url, size_t& start, size_t& end) {
  start = url.rfind("https://", 0) == 0 ? 8 : url.rfind("http://", 0) == 0 ? 7 : std::string::npos;
  if (start == std::string::npos) return false;
  end = url.find('/', start);
  if (end == std::string::npos) end = url.size();
  return true;
}
// The host of a data URL, as the theme list shows it to the user: no scheme, no user info, no port,
// lower case, and read the way HTTPClient::begin() of the ESP8266 core reads it. The user info is the
// text before the FIRST `@` of the authority, the host ends at the first `:` after it. So
// `http://good.example?@evil.example/` and `http://a@evil.example:80@good.example/` both have the host
// `evil.example`. (The ESP32 core also reads brackets, `[2001:db8::1]`; the ESP8266 core does not, and
// a "location" source has none, see locationAuthorityChars.) "" for a URL that is not http:// or
// https://, or has no host.
// The HTTPS probe also needs the port. Leave the caller's default if none was given.
inline std::string urlHost(const std::string& url, uint16_t* port = nullptr) {
  size_t start, end;
  if (!urlAuthority(url, start, end)) return std::string();
  size_t from = start;
  const size_t at = url.find('@', start);
  if (at != std::string::npos && at < end) from = at + 1;
  size_t to = end;
  const size_t colon = url.find(':', from);
  if (colon != std::string::npos && colon < end) {
    to = colon;
    if (port) *port = uint16_t(std::strtol(url.c_str() + colon + 1, nullptr, 10));
  }
  std::string host = url.substr(from, to - from);
  for (char& c : host) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
  return host;
}
// The authority of a "location" source's URL (from after "://" to the first `/`) holds none of
// `@ ? # \ { } [ ]`. The user sees one host and agrees to it, so the URL must not be one that a reader
// and the HTTP client read in two ways: user info (any `@`), a `?` or `#` that does not end the authority
// for the client, a `\`, the braces of {lat} and {lon} (the host would change with the location, and the
// location would go in clear to the name server), and the brackets of an IPv6 address (the two cores
// read them differently). False too for a URL that is not http:// or https://.
inline bool locationAuthorityChars(const std::string& url) {
  size_t start, end;
  if (!urlAuthority(url, start, end)) return false;
  const size_t bad = url.find_first_of("@?#\\{}[]", start);
  return bad == std::string::npos || bad >= end;
}
// What a host of a "location" source may hold, and how long it may be (the theme list shows it, the
// theme index keeps it in a string of at most 96 bytes): letters, digits, `-` `.` `_`.
constexpr size_t MaxLocationHost = 96;
inline bool locationHostChars(const std::string& host) {
  for (char c : host) {
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_') continue;
    return false;
  }
  return true;
}
// One `<source>.<field>` value as fetched, always a string; the engine parses
// it back to a number only where a binding or clock token needs one.
struct ThemeValue {
  std::string key, value;
};
inline bool operator==(const ThemeValue& a, const ThemeValue& b) { return a.key == b.key && a.value == b.value; }
// A package font (spec 2, #31), as far as the engine needs it to lay out
// text: every glyph's advance, read from `fonts/<name>.stf` when the package
// is loaded. The bitmaps stay in the package (Assets::glyphRow()), and the
// font's line height becomes the `size` of every text layer that uses it.
struct ThemeFont {
  static constexpr unsigned DenseCount = 95;
  static constexpr unsigned FirstSparse = 32 + DenseCount;
  static constexpr unsigned MaxSparse = 128;
  std::string name;
  uint8_t first = 0, fallback = 0, sparse = 0;
  std::vector<uint8_t> advances;   // from code point `first` on; 0: no glyph
  // STF2: 95 ASCII advances, N extra advances, N sorted little-endian BMP codes.
  // Map once at date expansion. Layout and drawing still use one-byte slots.
  uint8_t sparseGlyph(uint16_t code) const {
    const unsigned n = sparse;
    if (!n) return 0;
    const uint8_t* map = advances.data() + DenseCount + n;
    unsigned lo = 0, hi = n;
    while (lo < hi) {
      unsigned mid = (lo + hi) / 2;
      unsigned key = map[mid*2] | (unsigned(map[mid*2+1]) << 8);
      if (key == code) return FirstSparse + mid;
      if (code < key) hi = mid;
      else lo = mid + 1;
    }
    return 0;
  }
  // The code point drawn for byte `c`: `c` itself, or the fallback glyph.
  uint8_t glyph(uint8_t c) const {
    const size_t count = sparse ? DenseCount + sparse : advances.size();
    return c >= first && size_t(c - first) < count && advances[c - first] ? c : fallback;
  }
  int advance(uint8_t c) const {
    const size_t at = size_t(glyph(c) - first);
    return at < advances.size() ? advances[at] : 0;
  }
};
// The immutable parsed manifest. Engine::setTheme() takes this by value and
// never mutates it afterward; fetched values only ever affect LayerState.
struct Theme {
  uint8_t spec = 1;   // manifest version; 2 allows STI2 images (#31)
  std::string id, name, author, version;
  uint16_t background = 0;
  BlockList<Layer> layers;
  // The non-English texts of localized layers, in blocks (issue #30) reserved
  // for exactly their number, at most MaxTranslationBytes of RAM in all;
  // `value` holds the English one.
  BlockList<LocalizedText> translations;
  uint16_t translationBytes = 0;   // their cost so far, as parseTextValue() counts it
  std::vector<ThemeDataSource> data;
  std::vector<ThemeFont> fonts;
  BlockList<ShowRule> show;
};
// The hosts a theme sends the device location to: the host of each "location" source's URL, in the
// order of the sources, each once, joined by `,` (a host cannot hold one, see locationHostChars).
// "" for a theme with no such source.
inline std::string locationHosts(const Theme& theme) {
  std::string out;
  for (const ThemeDataSource& source : theme.data) {
    if (!source.location) continue;
    const std::string host = urlHost(source.url);
    // Is it one of the hosts already in `out`? (An empty `out` is one empty host, as ",,"
    // held it before.) Walks the list in place: no copy of it.
    bool seen = false;
    for (size_t at = 0; !seen;) {
      size_t end = out.find(',', at);
      if (end == std::string::npos) end = out.size();
      seen = out.compare(at, end - at, host) == 0;
      if (end == out.size()) break;
      at = end + 1;
    }
    if (seen) continue;
    if (!out.empty()) out += ',';
    out += host;
  }
  return out;
}
// Random-access bytes of a manifest. parseTheme() reads it forward in small
// pieces, several times, so a package's manifest never has to be copied into
// RAM as a whole; on the ESP8266 that copy alone could exceed free heap.
class ManifestSource {
 public:
  virtual ~ManifestSource() = default;
  virtual size_t size() const = 0;
  virtual bool read(size_t offset, char* out, size_t count) = 0;
};
// Shown each layer of a manifest by parseTheme(), in order, right after the
// layer is parsed and its JSON is freed (Package::validate()). `theme` is the
// theme so far: its data sources and fonts, as a load has them, and the layer
// itself as theme.layers[0]. With a LayerCheck the layers are not kept: each is
// dropped after the call, the next one takes its place, and `out` holds the
// theme with the last one only, so the heap holds one layer, not all of them.
class LayerCheck {
 public:
  virtual void layer(size_t index, Layer& layer, Theme& theme) = 0;
 protected:
  ~LayerCheck() = default;
};
bool parseTheme(const std::string& json, Theme& out, std::string& error);
bool parseTheme(ManifestSource& json, Theme& out, std::string& error, LayerCheck* check = nullptr);
// Where the bytes of a fetched reply come from while it is parsed (the
// ArduinoJson reader interface, so the parse takes them as they arrive and the
// reply is never held whole in memory). read() gives one byte or -1 at the
// end; readBytes() gives up to `count` bytes, 0 at the end. Both wait for the
// network, and give the end when the fetch must stop (deadline, cancel).
class DataReply {
 public:
  virtual int read() = 0;
  virtual size_t readBytes(char* dest, size_t count) = 0;
 protected:
  ~DataReply() = default;
};
// Reads the fields of one data source out of a fetched JSON reply and appends
// one `<source>.<field>` value for each. A field's path is a dotted path
// through objects; a field that finds nothing reads "--". Returns false, with
// `values` unchanged, if the reply is not an object or a list of JSON, nests
// deeper than 8, or needs more than `budget` bytes of heap to parse.
//
// Only what the fields name is kept while parsing (an ArduinoJson filter built
// from the paths): everything else is read and dropped. `budget` is the most
// heap in bytes that the filter and the document may take together; 0 is no
// limit (tests only).
bool extractThemeValues(const std::string& body, const ThemeDataSource& source, std::vector<ThemeValue>& values, size_t budget = 0);
bool extractThemeValues(DataReply& reply, const ThemeDataSource& source, std::vector<ThemeValue>& values, size_t budget = 0);
std::string expandText(const std::string& value, const tm* time);
std::string expandText(const std::string& value, const tm* time, const std::vector<ThemeValue>& values);
std::string expandText(const std::string& value, const tm* time, const std::vector<ThemeValue>& values, const std::vector<ThemeValue>& device);
// `language` picks the month and weekday names ({MON}, {WD}, ...); 0 is English.
std::string expandText(const std::string& value, const tm* time, const std::vector<ThemeValue>& values, uint8_t language);
std::string expandText(const std::string& value, const tm* time, const std::vector<ThemeValue>& values, const std::vector<ThemeValue>& device, uint8_t language);
// With the theme's data block: a field's `decimals` rounds its number.
std::string expandText(const std::string& value, const tm* time, const std::vector<ThemeValue>& values, const std::vector<ThemeDataSource>& data);
std::string expandText(const std::string& value, const tm* time, const std::vector<ThemeValue>& values, const std::vector<ThemeDataSource>& data, const std::vector<ThemeValue>& device);
std::string expandText(const std::string& value, const tm* time, const std::vector<ThemeValue>& values, const std::vector<ThemeDataSource>& data, const std::vector<ThemeValue>& device, uint8_t language);
// The text of a layer in `language`: its translation, else the English value.
const std::string& layerText(const Theme& theme, const Layer& layer, uint8_t language);
std::string assetPath(const Layer& layer, uint16_t frame);

// Assets deliver RGB565 and 8-bit opacity; a row never exceeds 240 pixels.
using AssetHandle = uint16_t;
constexpr AssetHandle InvalidAsset = 0xffff;
// What an asset provider keeps of one image between the rows of a frame: the
// description of the file `handle` names (where it is, how long, how big, in
// what form), so a row is read without reading the header again. Every image
// or animation layer has one (Engine::slots()); a provider fills it on the
// first row it draws from the layer, and a slot is valid only while `handle`
// is the handle it was filled for (and `generation` the provider's).
struct AssetSlot {
  uint32_t offset = 0, length = 0;
  uint16_t width = 0, height = 0;
  uint8_t pathLength = 0, stride = 0;   // stride 0: the manifest
  bool compressed = false;   // STI2: rows as runs
  uint8_t palette = 0;       // STI2 palette size, 0 for direct colours
  AssetHandle handle = InvalidAsset;   // the file this was filled for; InvalidAsset: empty
  uint16_t generation = 0;   // the provider's load it was filled in
};

// The loop/bounce scroll schedule of one scrolling text layer. `scrollDirection`
// is -1 while advancing toward the far edge (or continuously, in loop mode) and
// +1 on a bounce leg's way back. See advanceScroll() in the .cpp for the timing
// model. Only a layer with `scroll.enabled` has one (Engine::scrolls_).
struct ScrollState {
  int scrollOffset = 0, scrollDirection = -1;
  uint32_t scrollPhase = 0, scrollLastMs = 0, scrollPauseUntil = 0;
};
// The number of a layer's entry in one of the engine's lists: 0 up to the
// number of layers that have one, which is at most 255 (MaxLayers). NoSlot
// says the layer has none.
constexpr uint8_t NoSlot = 0xff;
static_assert(MaxLayers <= NoSlot, "a slot number must fit a byte and leave NoSlot free");

// Per-layer runtime state: the current resolved geometry/color, the animation
// clock, and the last painted bounds (needed to erase a layer's old footprint
// when it moves, shrinks, or changes content). Every layer has one, so it is
// kept small: the expanded text of a text layer and the schedule of a
// scrolling one are in lists of the engine that have an entry only for those
// layers, and a layer finds its entry by a slot number.
struct LayerState {
  uint16_t frame = 0;
  Box bounds;
  ResolvedLayer resolved;
  uint32_t lastMs = 0, phase = 0;
  // A text layer: which of Engine's texts is the layer's, NoSlot for any other layer.
  uint8_t textSlot = NoSlot;
  // A scrolling text layer: which of Engine's schedules is the layer's, NoSlot for any other layer.
  uint8_t scrollSlot = NoSlot;
  bool finished = false;
  // An image or animation layer: which of Engine::slots() is the layer's.
  uint8_t slot = 0;
};

// Owns the parsed Theme and per-layer runtime state. update() is the only
// place that advances time, animation, and scroll, and computes the dirty
// rectangles render() must repaint; it never touches a Display or Assets
// itself, so the engine stays testable without either.
class Engine;
// One layer's state as the tests read it: every field the state had before its
// text and its schedule moved into lists, under the same name. A copy of the
// small fields and a reference to the text and the resolved values; a layer
// that has no text or no schedule reads as empty and at rest. For tests: the
// engine's own code reads the parts directly (Engine::textOf(), scrollOf()).
struct LayerView {
  const std::string& text;
  uint16_t frame;
  Rect bounds;
  const ResolvedLayer& resolved;
  uint32_t lastMs, phase;
  int scrollOffset, scrollDirection;
  uint32_t scrollPhase, scrollLastMs, scrollPauseUntil;
  bool finished;
  uint8_t slot;
};
// What Engine::states() returns: the layers' states by number.
class LayerStates {
 public:
  explicit LayerStates(const Engine& engine) : engine_(&engine) {}
  size_t size() const;
  LayerView operator[](size_t index) const;
 private:
  const Engine* engine_;
};

class Engine {
 public:
  void setTheme(Theme theme, uint32_t now);
  void setValues(std::vector<ThemeValue> values);
  // The engine holds the ONE list of fetched values; the firmware keeps no list of its own.
  // setValues() gives it a whole set. A fetch is merged into it in place instead (ThemeMode::
  // refreshData), so no second copy of the list exists, and a fetch that brings the same texts
  // needs no comparison of two lists. The caller edits the list in place (collectFetch,
  // DataAges::publish) and calls valuesEdited() when a text is new, changed or removed; update()
  // reads the list again only after that.
  // Only the loop thread touches the list: update() and the merge run from the same service() call.
  // An edit made through this reference is not seen until valuesEdited() is called.
  std::vector<ThemeValue>& editValues() { return values_; }
  void valuesEdited() { valuesChanged_ = true; }
  // Read only. Only the tests (tests/theme/test_data.cpp, test_memory.cpp) call it; the firmware and tools/ do not.
  const std::vector<ThemeValue>& values() const { return values_; }
  // Empties the list and gives its block back (vector::clear() keeps the block), for a theme that
  // goes for good (a theme switch, a refusal). A released theme keeps its values for the reload.
  // The engine is told only when the list had a value to lose; an empty list changes no text.
  void dropValues() {
    const bool hadValues = !values_.empty();
    std::vector<ThemeValue>().swap(values_);
    if (hadValues) valuesChanged_ = true;
  }
  // Values a firmware provides for `device.*` sources, keyed "device.<name>".
  // A name that is not set leaves its bindings on the layer's static value,
  // like a fetched field that is missing.
  void setDeviceValues(std::vector<ThemeValue> values);
  // The device language (an index of Languages.h). Only a spec 2 theme follows it.
  void setLanguage(uint8_t language);
  // Forces the next update() to report a full-canvas dirty rectangle, e.g.
  // after a notification overlay restores the theme. It never resets scroll
  // progress, only what gets repainted.
  void invalidate() { full_ = true; }
  std::vector<Rect> update(uint32_t now, const tm* time);
  const Theme& theme() const { return theme_; }
  // The state of every layer, read through a view (see LayerView). Not for the engine's own code.
  LayerStates states() const { return LayerStates(*this); }
  // The state of layer `index`, and the parts of it that live in lists. textOf() is for a text
  // layer and scrollOf() for a scrolling one (their slots are not NoSlot).
  size_t layerCount() const { return states_.size(); }
  const LayerState& layerState(size_t index) const { return states_[index]; }
  const std::string& textOf(const LayerState& state) const { return texts_[state.textSlot]; }
  const ScrollState& scrollOf(const LayerState& state) const { return scrolls_[state.scrollSlot]; }
  // How many texts (one for each text layer) and how many scroll schedules (one for each scrolling
  // text layer) the engine holds.
  size_t textCount() const { return texts_.size(); }
  size_t scrollCount() const { return scrolls_.size(); }
  // One slot for every image or animation layer (LayerState::slot says which),
  // empty after setTheme(): render() hands each layer's slot to the asset
  // provider, which keeps the header of the file the layer draws now in it.
  // A cache, so it can be changed through a const engine (render() takes one).
  AssetSlot* slots() const { return slots_.data(); }
  size_t slotCount() const { return slots_.size(); }
 private:
  void resolveLayer(size_t index);
  Theme theme_;
  BlockList<LayerState> states_;
  // The expanded text of each text layer and the schedule of each scrolling text layer, in blocks like
  // states_, made in setTheme() for exactly those layers (LayerState::textSlot, scrollSlot say which).
  BlockList<std::string> texts_;
  BlockList<ScrollState> scrolls_;
  mutable std::vector<AssetSlot> slots_;
  std::vector<ThemeValue> values_, device_;
  bool full_ = true, hadTime_ = false, valuesChanged_ = false, languageChanged_ = false;
  uint8_t language_ = 0;
  tm lastTime_{};
};

inline size_t LayerStates::size() const { return engine_->layerCount(); }
inline LayerView LayerStates::operator[](size_t index) const {
  static const std::string noText;   // only a test reads a layer without a text, so the firmware never builds this
  static const ScrollState atRest;
  const LayerState& s = engine_->layerState(index);
  const ScrollState& scroll = s.scrollSlot == NoSlot ? atRest : engine_->scrollOf(s);
  return LayerView{s.textSlot == NoSlot ? noText : engine_->textOf(s), s.frame, s.bounds.rect(), s.resolved, s.lastMs, s.phase,
                   scroll.scrollOffset, scroll.scrollDirection, scroll.scrollPhase, scroll.scrollLastMs, scroll.scrollPauseUntil,
                   s.finished, s.slot};
}

// The widest ink of one package-font glyph: a glyph lies within its advance,
// and an advance is at most 120 (the package check, Package::checkFont()).
constexpr size_t MaxGlyphWidth = 120;
// Alpha-composites an RGB565 foreground pixel over a background one, blending
// each of the 5/6/5 channels independently with rounding (+127 before the
// /255 integer division). Used for image/animation alpha and a package font's
// coverage -- shapes and built-in font text are fully opaque where drawn.
inline uint16_t blend(uint16_t bg, uint16_t fg, uint8_t a) {
  if (a == 255) return fg;
  if (a == 0) return bg;
  unsigned b = 255 - a;
  return ((((fg >> 11) * a + (bg >> 11) * b + 127) / 255) << 11) |
    (((((fg >> 5) & 63) * a + ((bg >> 5) & 63) * b + 127) / 255) << 5) |
    (((fg & 31) * a + (bg & 31) * b + 127) / 255);
}
// Row-based asset provider so render() never needs a whole image or animation
// frame in memory at once -- only the pixel rows a dirty rectangle actually
// touches are read.
class Assets {
 public:
  virtual ~Assets() = default;
  // Handles belong to this asset provider and stay valid until it is reloaded.
  virtual AssetHandle resolve(const std::string& path) = 0;
  virtual bool row(AssetHandle handle, int y, int x, int count,
                   uint16_t* colors, uint8_t* alpha) = 0;
  bool row(const std::string& path, int y, int x, int count,
           uint16_t* colors, uint8_t* alpha) {
    return row(resolve(path), y, x, count, colors, alpha);
  }
  // Like row(), but blends the pixels over `pixels[0..count)` (blend()) instead
  // of handing them back, so the caller needs no colour and alpha buffers
  // (720 bytes of the loop stack while a frame is drawn). The base class
  // does it with row() in small pieces; a provider that can read and blend
  // in one pass overrides it.
  virtual bool blendRow(AssetHandle handle, int y, int x, int count, uint16_t* pixels);
  // The same, for a layer that owns `slot`: a provider that can keep the
  // image's description there reads the header once, not on every row. The
  // base class ignores the slot, so a provider that knows nothing of slots
  // (a test fake, a provider that reads no header) is served as before.
  virtual bool blendRow(AssetHandle handle, AssetSlot& slot, int y, int x, int count, uint16_t* pixels);
  // One row of a package font's glyph: line `y` of the line box, as 0-255
  // coverage for the `width` pixels from `left` within the glyph's advance;
  // `width` is 0 where the glyph has no ink. `coverage` holds MaxGlyphWidth
  // bytes, and no glyph is wider.
  virtual bool glyphRow(AssetHandle, uint8_t, int, uint8_t*, int&, int&) { return false; }
};
// Font/output sink render() writes into. glyphColumn() returns the built-in
// bitmap font's column bits for one character; row() streams one already
// composited scanline to the physical display (or, on desktop, a buffer).
class Display {
 public:
  virtual ~Display() = default;
  virtual uint8_t glyphColumn(uint8_t character, uint8_t column) const = 0;
  virtual void row(int x, int y, const uint16_t* pixels, int count) = 0;
};
// Rebuilds each dirty row in layer order; no display readback or full framebuffer.
bool render(const Engine& engine, const std::vector<Rect>& dirty, Assets& assets, Display& display);
}

// The records a running theme holds once for every layer, on the device. A byte more is paid for by every layer of every
// theme: change the number only on purpose, in the commit that changes the record.
#if (defined(ARDUINO) && defined(SMALLTV_ESP8266)) || defined(SMALLTV_DEVICE_LAYOUT)
static_assert(sizeof(void*) == 4, "the device layout is a 32-bit one");
static_assert(sizeof(smalltv::Layer) == 80, "sizeof(Layer) changed: see the comment above");
static_assert(sizeof(smalltv::LayerState) == 48, "sizeof(LayerState) changed: see the comment above");
#endif
