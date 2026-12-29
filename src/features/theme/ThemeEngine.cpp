#include "ThemeEngine.h"
#include "BudgetAllocator.h"
#include "ThemeText.h"
#ifdef ARDUINO
#include "config.h"
#endif
#if !defined(ARDUINO) || WITH_THEME
#include <ArduinoJson.h>
#include <algorithm>
#include <cerrno>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <utility>
#ifdef ARDUINO
#include <pgmspace.h>   // PROGMEM, memcpy_P (both cores ship it)
#else
#define PROGMEM
#define pgm_read_word(p) (*(p))
#define pgm_read_byte(p) (*reinterpret_cast<const unsigned char*>(p))
#define strcmp_P strcmp
#define strlen_P strlen
#define memcmp_P memcmp
#define memcpy_P memcpy
#endif

namespace smalltv {
// Dirty-rectangle primitives: intersect() clips a region to the canvas or to
// another layer's row; unite() merges overlapping repaint regions so update()
// never reports more rectangles than necessary.
Rect intersect(Rect a, Rect b) {
  int x = std::max(a.x, b.x), y = std::max(a.y, b.y);
  return Rect(x, y, std::max(0, std::min(a.x + a.w, b.x + b.w) - x), std::max(0, std::min(a.y + a.h, b.y + b.h) - y));
}
Rect unite(Rect a, Rect b) {
  if (a.empty()) return b;
  if (b.empty()) return a;
  int x = std::min(a.x, b.x), y = std::min(a.y, b.y);
  return Rect(x, y, std::max(a.x + a.w, b.x + b.w) - x, std::max(a.y + a.h, b.y + b.h) - y);
}
// Theme/layer/data-source/field IDs: 1-48 ASCII letters, digits, '-' or '_'.
// No '.' -- the dotted "<source>.<field>" token syntax relies on that.
bool validId(const std::string& s) {
  if (s.empty() || s.size() > 48) return false;
  for (char c : s) if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) return false;
  return true;
}
// A safe relative asset path: '/'-separated components of ASCII letters,
// digits, '-', '_', '.', with no empty, '.', or '..' component and no leading
// or trailing '/'. This is what keeps a package's `source` from escaping the
// package or reaching an absolute filesystem path.
bool validPath(const std::string& s) {
  if (s.empty() || s.size() > 120 || s.front() == '/' || s.back() == '/') return false;
  size_t start = 0;
  for (size_t i = 0; i <= s.size(); ++i) {
    if (i == s.size() || s[i] == '/') {
      auto part = s.substr(start, i - start);
      if (part.empty() || part == "." || part == "..") return false;
      start = i + 1;
    } else {
      char c = s[i];
      if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.')) return false;
    }
  }
  return true;
}
static bool asciiSpace(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}
// strtod() alone is too permissive for a fetched-value parser: it accepts hex
// floats (0x1p0) and locale-dependent forms, and it silently stops at the
// first non-numeric character rather than rejecting trailing garbage. This
// walks a strict decimal grammar first and only then hands the pre-validated
// span to strtod(), so a value like "12abc" or "0x10" is rejected outright
// instead of read as a truncated or unintended number.
static bool decimalSyntax(const char* begin, const char* end) {
  const char* p = begin;
  if (p != end && (*p == '+' || *p == '-')) ++p;
  bool digits = false;
  while (p != end && *p >= '0' && *p <= '9') {
    digits = true;
    ++p;
  }
  if (p != end && *p == '.') {
    ++p;
    while (p != end && *p >= '0' && *p <= '9') {
      digits = true;
      ++p;
    }
  }
  if (!digits) return false;
  if (p != end && (*p == 'e' || *p == 'E')) {
    ++p;
    if (p != end && (*p == '+' || *p == '-')) ++p;
    const char* exponent = p;
    while (p != end && *p >= '0' && *p <= '9') ++p;
    if (p == exponent) return false;
  }
  return p == end;
}
// Parses a fetched field's text as a finite number for a binding, trimming
// ASCII whitespace but rejecting anything strtod() would otherwise accept
// loosely (infinities, NaN spellings, trailing junk). A binding's source
// falling back to the layer's static value (see Engine::resolveLayer) starts
// here: any false return leaves that fallback in place.
bool parseFiniteNumber(const std::string& value, double& number) {
  const char* begin = value.c_str();
  const char* end = begin + value.size();
  while (begin != end && asciiSpace(*begin)) ++begin;
  while (begin != end && asciiSpace(end[-1])) --end;
  if (begin == end || !decimalSyntax(begin, end)) return false;
  errno = 0;
  char* parsed = nullptr;
  const double result = std::strtod(begin, &parsed);
  if (parsed != end || errno == ERANGE || !std::isfinite(result)) return false;
  number = result;
  return true;
}
static int clampInteger(int value, int lo, int hi) {
  return std::max(lo, std::min(value, hi));
}
// Linear-maps a fetched value through a NumericBinding to an integer property,
// per the "Numeric mapping" contract in docs/features/themes.md: clamp (or
// extrapolate) between input0/input1, scale to output0/output1, round half
// away from zero, then clamp to the property's own safe [lo, hi] range
// regardless of `clamp` -- that final clamp is mandatory and not something a
// theme can opt out of.
//
// The direct formula `output0 + (value-input0)*(output1-output0)/(input1-input0)`
// is used whenever it stays finite. Declared endpoints are unconstrained by
// the parser beyond "finite and different", so a theme can legally set them
// to something like 1e300 and -1e300; at that scale the direct numerator or
// denominator can overflow even `long double`. The fallback branch instead
// divides every term by the larger endpoint's magnitude first, trading a
// little precision for staying finite at the extremes.
int resolveNumericBinding(const NumericBinding& binding, double value, int lo, int hi) {
  if (lo > hi) std::swap(lo, hi);
  if (!std::isfinite(value) || !std::isfinite(binding.input0) ||
      !std::isfinite(binding.input1) || binding.input0 == binding.input1)
    return clampInteger(binding.output0, lo, hi);
  if (binding.clamp) {
    const double inputLow = std::min(binding.input0, binding.input1);
    const double inputHigh = std::max(binding.input0, binding.input1);
    value = std::max(inputLow, std::min(value, inputHigh));
  }
  const long double input0 = binding.input0, input1 = binding.input1, source = value;
  const long double outputDelta = static_cast<long double>(binding.output1) - binding.output0;
  const long double inputDelta = input1 - input0, sourceDelta = source - input0;
  const long double numerator = sourceDelta * outputDelta;
  long double mapped = 0;
  if (std::isfinite(inputDelta) && std::isfinite(numerator)) {
    mapped = static_cast<long double>(binding.output0) + numerator / inputDelta;
  } else {
    // Scaled fallback: normalize both endpoints by their larger magnitude
    // before subtracting, so the intermediate values used for the ratio stay
    // within a representable range even when the raw endpoints do not.
    const long double scale = std::max(std::fabs(input0), std::fabs(input1));
    if (scale == 0) return clampInteger(binding.output0, lo, hi);
    const long double denominator = input1 / scale - input0 / scale;
    if (denominator == 0) return clampInteger(binding.output0, lo, hi);
    const long double position = (source / scale - input0 / scale) / denominator;
    mapped = static_cast<long double>(binding.output0) + position * outputDelta;
  }
  if (std::isnan(mapped)) return clampInteger(binding.output0, lo, hi);
  if (mapped <= lo) return lo;
  if (mapped >= hi) return hi;
  // Round half away from zero, as std::round does, without calling roundl():
  // in the ESP32-C2 toolchain's newlib, roundl() calls itself until the loop
  // stack overflows (#173). The cast truncates toward zero, and mapped lies
  // strictly between lo and hi, so the result fits an int.
  return static_cast<int>(mapped < 0 ? mapped - 0.5L : mapped + 0.5L);
}
// Picks the last stop whose `at` is <= value; a value below the first stop
// uses the first stop's color. Stops are parsed in strictly increasing `at`
// order (DuplicateBindingScanner/parseBindings below enforce that), so a
// simple linear scan that keeps overwriting `result` is enough -- no need to
// search for the tightest bracketing pair.
uint16_t resolveColorBinding(const ColorBinding& binding, double value) {
  if (binding.stops.empty()) return 0;
  uint16_t result = binding.stops.front().value;
  for (const auto& stop : binding.stops) {
    if (stop.at > value) break;
    result = stop.value;
  }
  return result;
}
// Clock/date tokens recognized inside {...} regardless of what data sources a
// theme declares; anything else must resolve to a declared "<source>.<field>".
static const char* const tokens[] = {"HH", "hh", "MM", "SS", "DD", "MON", "MONTH", "WD", "WEEKDAY", "YYYY"};
// Added by spec 2 (#31 item 6): the hour without a leading zero, the month as
// a number, and AM/PM; then the ISO 8601 week number and the two-digit year. A
// spec 1 theme that uses one is refused like any other unknown {...} span.
static const char* const tokensSpec2[] = {"H", "MO", "AMPM", "WW", "YY"};
// The `device.*` names a firmware may provide, shared by binding sources and
// text tokens (docs/features/themes.md).
static const char deviceNames[6][12] PROGMEM = {"focusToday", "focusGoal", "streak", "humidity", "temperature", "wifi"};
// True if `token` is a declared "<source-id>.<field-id>" reference: both
// halves must be valid IDs, and the source and field must actually appear in
// this theme's `data` block. Shared between text-template validation
// (validText) and binding source validation (declaredSource).
// When `sourceIndex` and `fieldIndex` are given, they receive the position of
// the source in theme.data and of the field in it (ShowAgeField for `age`).
static bool validFieldToken(const std::string& token, const Theme& theme, uint8_t* sourceIndex = nullptr, uint8_t* fieldIndex = nullptr) {
  size_t dot = token.find('.');
  if (dot == std::string::npos || dot == 0 || dot + 1 >= token.size()) return false;
  std::string source = token.substr(0, dot), field = token.substr(dot + 1);
  if (!validId(source) || !validId(field)) return false;
  for (size_t s = 0; s < theme.data.size(); ++s) {
    const auto& data = theme.data[s];
    if (data.id != source) continue;
    if (sourceIndex) *sourceIndex = static_cast<uint8_t>(s);
    // Spec 2: every source also has an "age" field, the minutes since its last
    // successful fetch, which the firmware supplies (DataAges in ThemeData.h).
    if (theme.spec >= 2 && field == "age") {
      if (fieldIndex) *fieldIndex = ShowAgeField;
      return true;
    }
    for (size_t f = 0; f < data.fields.size(); ++f) if (data.fields[f].id == field) {
      if (fieldIndex) *fieldIndex = static_cast<uint8_t>(f);
      return true;
    }
  }
  return false;
}
// A text `value` template: printable ASCII only, with every {...} span either
// a clock token or a declared data-field reference. A bare '}' outside a
// {...} span is rejected so authors cannot accidentally leave one unmatched.
static bool validText(const std::string& s, const Theme& theme) {
  if (s.size() > 128) return false;
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] < 32 || s[i] > 126 || s[i] == '}') return false;
    if (s[i] != '{') continue;
    size_t end = s.find('}', i);
    if (end == std::string::npos) return false;
    bool found = false;
    for (auto token : tokens) if (s.substr(i + 1, end - i - 1) == token) found = true;
    if (theme.spec >= 2) {
      const std::string span = s.substr(i + 1, end - i - 1);
      for (auto token : tokensSpec2) if (span == token) found = true;
      if (span.compare(0, 7, "device.") == 0) for (size_t n = 0; n < 6; ++n) if (strcmp_P(span.c_str() + 7, deviceNames[n]) == 0) found = true;
    }
    if (!found) found = validFieldToken(s.substr(i + 1, end - i - 1), theme);
    if (!found) return false;
    i = end;
  }
  return true;
}
// A manifest held in RAM, for the string overload of parseTheme().
class StringManifest : public ManifestSource {
 public:
  explicit StringManifest(const std::string& text) : text_(text) {}
  size_t size() const override { return text_.size(); }
  bool read(size_t offset, char* out, size_t count) override {
    if (offset > text_.size() || count > text_.size() - offset) return false;
    memcpy(out, text_.data() + offset, count);
    return true;
  }
 private:
  const std::string& text_;
};
// Reads bytes [begin, end) of a ManifestSource forward through a 32-byte
// buffer. It is ArduinoJson's Reader interface (read/readBytes) plus the
// peek() the scanner below needs, so every pass over a manifest streams it
// instead of needing the whole text in RAM. A failed source read ends the
// input early and sets failed(), which callers report as an unreadable
// package rather than as a JSON error.
class ManifestReader {
 public:
  ManifestReader(ManifestSource& source, size_t begin, size_t end) : source_(source), position_(begin), end_(end) {}
  int peek() {
    if (position_ >= end_) return -1;
    if (position_ < start_ || position_ >= start_ + length_) {
      size_t count = std::min(sizeof(buffer_), end_ - position_);
      if (!source_.read(position_, buffer_, count)) {
        failed_ = true;
        end_ = position_;
        return -1;
      }
      start_ = position_;
      length_ = count;
    }
    return static_cast<unsigned char>(buffer_[position_ - start_]);
  }
  int read() {
    int c = peek();
    if (c >= 0) ++position_;
    return c;
  }
  size_t readBytes(char* out, size_t count) {
    size_t n = 0;
    for (int c; n < count && (c = read()) >= 0;) out[n++] = char(c);
    return n;
  }
  size_t position() const { return position_; }
  bool failed() const { return failed_; }
 private:
  ManifestSource& source_;
  size_t position_, end_, start_ = 0, length_ = 0;
  bool failed_ = false;
  char buffer_[32];
};
// Parses a "#RRGGBB" string into RGB565 (5/6/5 bits), the format the
// renderer and the .sti asset container both use directly.
static bool parseColor(JsonVariantConst v, uint16_t& out) {
  if (!v.is<const char*>()) return false;
  JsonString s = v.as<JsonString>();
  if (s.size() != 7 || s.c_str()[0] != '#') return false;
  uint32_t rgb = 0;
  for (int i = 1; i < 7; ++i) {
    char c = s.c_str()[i];
    int n = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    if (n < 0) return false;
    rgb = (rgb << 4) | n;
  }
  out = ((rgb >> 8) & 0xf800) | ((rgb >> 5) & 0x07e0) | ((rgb >> 3) & 0x001f);
  return true;
}
// An unknown key as it appears in a diagnostic: at most 64 bytes, with
// anything outside printable ASCII written as \u00XX.
static std::string printableKey(const char* raw, size_t size) {
  std::string key;
  for (size_t i = 0; i < std::min<size_t>(size, 64); ++i) {
    unsigned char c = raw[i];
    if (c >= 32 && c <= 126) key += char(c);
    else {
      char hex[7];
      snprintf(hex, sizeof(hex), "\\u%04x", c);
      key += hex;
    }
  }
  return key;
}
// The device and desktop tool share both validation rules and field diagnostics.
class Fields {
 public:
  Fields(JsonObjectConst object, std::string path, std::string& error)
    : object_(object), path_(std::move(path)), error_(error) {}
  bool fail(const char* key, const std::string& reason) const { return fail(key, reason.c_str()); }
  // `reason` may be in flash (PSTR).
  bool fail(const char* key, const char* reason) const {
    std::string path = path_;
    if (key && *key) {
      if (!path.empty()) path += '.';
      path += key;
    }
    error_ = (path.empty() ? "theme.json" : path) + ": ";
    appendFlash(error_, reason);
    return false;
  }
  // "<head>LO to HI". Out of line, as failLength(): the strings of the message
  // stay off the caller's frame.
  __attribute__((noinline)) bool failRange(const char* key, const char* head, int lo, int hi) const {
    std::string reason = fromFlash(head);
    reason += std::to_string(lo);
    reason += " to ";
    reason += std::to_string(hi);
    return fail(key, reason);
  }
  __attribute__((noinline)) bool failLength(const char* key, size_t max) const {
    std::string reason = fromFlash(PSTR("expected 1 to "));
    reason += std::to_string(max);
    reason += " bytes";
    return fail(key, reason);
  }
  // Rejects any object key not present in `allowed`, a '|'-delimited list
  // like "|id|type|x|y|" (leading/trailing '|' so every entry, including the
  // first and last, matches the same "|name|" scan). This is what makes an
  // unknown field a manifest error instead of a silently ignored one, and
  // what makes the allowed-key set differ per layer type/shape.
  bool keys(const char* allowed) const {
    if (object_.isNull()) return fail("", PSTR("expected an object"));
    for (JsonPairConst p : object_) {
      bool found = false;
      for (const char* start = allowed + 1; pgm_read_byte(start);) {
        const char* end = start;
        while (pgm_read_byte(end) && pgm_read_byte(end) != '|') ++end;
        if (!pgm_read_byte(end)) break;
        if (p.key().size() == size_t(end - start) && !memcmp_P(p.key().c_str(), start, end - start)) {
          found = true;
          break;
        }
        start = end + 1;
      }
      if (!found) return fail(printableKey(p.key().c_str(), p.key().size()).c_str(), PSTR("unknown field"));
    }
    return true;
  }
  // `T` may be narrower than int (Layer stores bytes and 16-bit fields); the
  // range check happens on the int, so `lo`..`hi` must fit in `T`: a range
  // that does not is refused before anything is stored, so that static_cast<T>
  // below never wraps a number. (Every range the parser uses fits.)
  template <typename T>
  bool number(const char* key, int lo, int hi, T& value, bool required = true) const {
    auto v = object_[key];
    if (v.isNull() && !required) return true;
    if (!rangeFits<T>(lo, hi) || !v.is<int>() || v.as<int>() < lo || v.as<int>() > hi)
      return failRange(key, PSTR("expected an integer from "), lo, hi);
    value = static_cast<T>(v.as<int>());
    return true;
  }
  bool text(const char* key, std::string& value, size_t max, bool required = true) const {
    auto v = object_[key];
    if (v.isNull() && !required) return true;
    if (!v.is<const char*>()) return fail(key, PSTR("expected a string"));
    JsonString s = v.as<JsonString>();
    value.assign(s.c_str(), s.size());
    if (value.empty() || value.size() > max) return failLength(key, max);
    for (unsigned char c : value) if (c < 32 || c == 127) return fail(key, PSTR("control characters are not allowed"));
    return true;
  }
  bool boolean(const char* key, bool& value, bool required = true) const {
    auto v = object_[key];
    if (v.isNull() && !required) return true;
    if (!v.is<bool>()) return fail(key, PSTR("expected a boolean"));
    value = v.as<bool>();
    return true;
  }
  bool color(const char* key, uint16_t& value) const {
    return parseColor(object_[key], value) || fail(key, PSTR("expected a color in #RRGGBB form"));
  }
  bool real(const char* key, double& value) const {
    JsonVariantConst v = object_[key];
    if (!v.is<double>() && !v.is<long>() && !v.is<int>())
      return fail(key, PSTR("expected a finite number"));
    value = v.as<double>();
    return std::isfinite(value) || fail(key, PSTR("expected a finite number"));
  }
  // Used to distinguish "field omitted" from "field present with its default
  // value" for the handful of optional fields (pause, gap, clamp, ...) whose
  // absence should keep a struct default rather than overwrite it with 0.
  bool has(const char* key) const {
    for (JsonPairConst pair : object_) if (pair.key().size() == strlen(key) && !memcmp(pair.key().c_str(), key, pair.key().size())) return true;
    return false;
  }
 private:
  JsonObjectConst object_;
  std::string path_;
  std::string& error_;
};
// What ManifestScanner records for parseTheme() to read the layers one at a
// time instead of as one large document: the byte range of every element of
// the root `layers` array (of its last occurrence, matching ArduinoJson) and
// the root keys, whose check the filtered first pass cannot do itself.
struct ManifestLayout {
  struct Range {
    size_t begin, end;
  };
  // Root `layers` elements, or none when the root has no `layers` array.
  bool layersFound = false;
  std::vector<Range> layerRanges;
  size_t layerCount = 0;
  std::vector<std::string> rootKeys;
};
// ArduinoJson retains only the last duplicate object member. Scan binding keys
// in the raw manifest so that a manifest cannot silently replace a target.
// The same walk fills in the ManifestLayout.
// Run only after the first JSON pass (including its eight-level nesting
// limit). The manifest byte limit bounds string storage; at most eight
// binding keys, 33 layer ranges and the root keys are kept.
class ManifestScanner {
 public:
  ManifestScanner(ManifestSource& input, ManifestLayout& layout, std::string& error)
    : input_(input, 0, input.size()), layout_(layout), error_(error) {}
  bool valid() {
    const bool scanned = scanRoot();
    space();
    if (scanned && input_.peek() < 0 && !input_.failed()) return true;
    if (error_.empty()) assignFlash(error_, input_.failed() ? PSTR("theme.json: could not be read") : PSTR("theme.json: expected standard JSON object syntax"));
    return false;
  }
 private:
  // This is a minimal, purpose-built JSON walker: it only needs to reach
  // every `bind` object's keys in source order, so it does not build any
  // value representation, just skips over whatever it is not looking at.
  bool more() { return input_.peek() >= 0; }
  bool at(char c) { return input_.peek() == static_cast<unsigned char>(c); }
  void space() { while (at(' ') || at('\n') || at('\r') || at('\t')) input_.read(); }
  bool take(char expected) {
    space();
    if (!at(expected)) return false;
    input_.read();
    return true;
  }
  bool string(std::string& output) {
    space();
    if (input_.read() != '\"') return false;
    output.clear();
    for (int raw; (raw = input_.read()) >= 0;) {
      unsigned char c = raw;
      if (c == '\"') return true;
      if (c < 32) return false;
      if (c != '\\') {
        output += char(c);
        continue;
      }
      int escaped = input_.read();
      if (escaped < 0) return false;
      c = escaped;
      if (c == '\"' || c == '\\' || c == '/') output += char(c);
      else if (c == 'b' || c == 'f' || c == 'n' || c == 'r' || c == 't') output += '?';
      else if (c == 'u') {
        unsigned value = 0;
        for (int i = 0; i < 4; ++i) {
          int hex = input_.read();
          int digit = hex >= '0' && hex <= '9' ? hex - '0' : hex >= 'a' && hex <= 'f' ? hex - 'a' + 10 : hex >= 'A' && hex <= 'F' ? hex - 'A' + 10 : -1;
          if (digit < 0) return false;
          value = (value << 4) | unsigned(digit);
        }
        output += value <= 127 ? char(value) : '?';
      } else return false;
    }
    return false;
  }
  // Skips one JSON value without interpreting it -- used for every value this
  // scanner does not otherwise care about (anything outside `layers[].bind`).
  bool value() {
    space();
    if (!more()) return false;
    if (at('{') || at('[')) {
      if (depth_ == 8) return false;
      ++depth_;
      const bool valid = at('{') ? object() : array();
      --depth_;
      return valid;
    }
    if (at('\"')) {
      std::string ignored;
      return string(ignored);
    }
    const size_t start = input_.position();
    while (more() && !at(',') && !at(']') && !at('}') && !at(' ') && !at('\n') && !at('\r') && !at('\t')) input_.read();
    return input_.position() > start;
  }
  bool object() {
    if (!take('{')) return false;
    space();
    if (at('}')) {
      input_.read();
      return true;
    }
    for (;;) {
      std::string key;
      if (!string(key) || !take(':') || !value()) return false;
      space();
      if (!more()) return false;
      if (at('}')) {
        input_.read();
        return true;
      }
      if (input_.read() != ',') return false;
    }
  }
  bool array() {
    if (!take('[')) return false;
    space();
    if (at(']')) {
      input_.read();
      return true;
    }
    for (;;) {
      if (!value()) return false;
      space();
      if (!more()) return false;
      if (at(']')) {
        input_.read();
        return true;
      }
      if (input_.read() != ',') return false;
    }
  }
  // The one object this whole scanner exists for: walks a layer's `bind`
  // object key by key, in source order, so a repeated key is caught before
  // ArduinoJson's parsed representation has already silently kept only the
  // last occurrence.
  bool bindings(size_t layer) {
    if (!take('{')) return false;
    std::vector<std::string> seen;
    space();
    if (at('}')) {
      input_.read();
      return true;
    }
    for (;;) {
      std::string key;
      if (!string(key) || !take(':')) return false;
      for (const auto& old : seen) if (old == key) {
        error_ = "layers[" + std::to_string(layer) + "].bind." + key;
        appendFlash(error_, PSTR(": duplicate binding target"));
        return false;
      }
      if (seen.size() == 8) {
        error_ = "layers[" + std::to_string(layer);
        appendFlash(error_, PSTR("].bind: expected at most 8 bindings"));
        return false;
      }
      seen.push_back(key);
      if (!value()) return false;
      space();
      if (!more()) return false;
      if (at('}')) {
        input_.read();
        return true;
      }
      if (input_.read() != ',') return false;
    }
  }
  // Walks one layer object, descending into `bind` specifically and skipping
  // every other key via value().
  bool layer(size_t index) {
    if (!take('{')) return false;
    space();
    if (at('}')) {
      input_.read();
      return true;
    }
    for (;;) {
      std::string key;
      if (!string(key) || !take(':')) return false;
      if (key == "bind") {
        space();
        if (at('{')) {
          if (!bindings(index)) return false;
        } else if (!value()) return false;
      } else if (!value()) return false;
      space();
      if (!more()) return false;
      if (at('}')) {
        input_.read();
        return true;
      }
      if (input_.read() != ',') return false;
    }
  }
  // Records every element's byte range, objects or not, so parseTheme()
  // reports a non-object layer exactly as before. Ranges are kept for the
  // layers that are kept, at most MaxLayers: the count refuses a longer array
  // (parseHeader checks `layerCount` first), so a range past the limit is
  // never read.
  bool layers() {
    if (!take('[')) return false;
    layout_.layersFound = true;
    layout_.layerRanges.clear();
    layout_.layerCount = 0;
    size_t index = 0;
    space();
    if (at(']')) {
      input_.read();
      return true;
    }
    for (;;) {
      space();
      const size_t begin = input_.position();
      if (at('{')) {
        if (!layer(index)) return false;
      } else if (!value()) return false;
      if (layout_.layerRanges.size() < MaxLayers) layout_.layerRanges.push_back({begin, input_.position()});
      ++layout_.layerCount;
      ++index;
      space();
      if (!more()) return false;
      if (at(']')) {
        input_.read();
        return true;
      }
      if (input_.read() != ',') return false;
    }
  }
  // Entry point: descends into the root object's `layers` array specifically
  // and skips everything else, since only layers can declare `bind`.
  bool scanRoot() {
    if (!take('{')) return false;
    space();
    if (at('}')) {
      input_.read();
      return true;
    }
    for (;;) {
      std::string key;
      if (!string(key) || !take(':')) return false;
      bool known = false;
      for (const auto& old : layout_.rootKeys) if (old == key) known = true;
      if (!known) layout_.rootKeys.push_back(key);
      if (key == "layers") {
        space();
        if (at('[')) {
          if (!layers()) return false;
        } else {
          layout_.layersFound = false;
          if (!value()) return false;
        }
      } else if (!value()) return false;
      space();
      if (!more()) return false;
      if (at('}')) {
        input_.read();
        return true;
      }
      if (input_.read() != ',') return false;
    }
  }
  ManifestReader input_;
  ManifestLayout& layout_;
  std::string& error_;
  unsigned depth_ = 0;
};
// Out of line, so the scanner and its reader are on the stack only while it
// walks; parseTheme() keeps just the layout.
__attribute__((noinline)) static bool scanManifest(ManifestSource& json, ManifestLayout& layout, std::string& error) {
  ManifestScanner scanner(json, layout, error);
  return scanner.valid();
}
// Maps a `bind` object's key to the numeric BoundProperty it names, or false
// if the name is not a numeric property at all (it might still be a color
// one -- see colorProperty below).
static bool numericProperty(const std::string& name, BoundProperty& property) {
  struct Name {
    const char* name;
    BoundProperty property;
  };
  static const Name names[] = {
    {"x", BoundProperty::X}, {"y", BoundProperty::Y}, {"width", BoundProperty::Width},
    {"height", BoundProperty::Height}, {"radius", BoundProperty::Radius},
    {"cornerRadius", BoundProperty::CornerRadius}, {"x2", BoundProperty::X2},
    {"y2", BoundProperty::Y2}, {"size", BoundProperty::Size},
    {"strokeWidth", BoundProperty::StrokeWidth}, {"scroll.width", BoundProperty::ScrollWidth},
    {"scroll.speed", BoundProperty::ScrollSpeed}, {"angle", BoundProperty::Angle},
    {"sweep", BoundProperty::Sweep}, {"frame", BoundProperty::Frame}
  };
  for (const auto& item : names) if (name == item.name) {
    property = item.property;
    return true;
  }
  return false;
}
static bool colorProperty(const std::string& name, BoundProperty& property) {
  // Only the three properties every color-capable layer type already has
  // statically are bindable -- see applicable() for the per-layer-type gate.
  if (name == "color") {
    property = BoundProperty::Color;
    return true;
  }
  if (name == "fill") {
    property = BoundProperty::Fill;
    return true;
  }
  if (name == "stroke") {
    property = BoundProperty::Stroke;
    return true;
  }
  return false;
}
// The mandatory safe [lo, hi] clamp for each bindable numeric property (see
// resolveNumericBinding). These match the manifest's own static ranges for
// the same field, so a binding can never produce a value the static field
// itself could not have declared.
static bool propertyRange(BoundProperty property, int& lo, int& hi) {
  switch (property) {
    case BoundProperty::X: case BoundProperty::Y: case BoundProperty::X2: case BoundProperty::Y2:
      lo = -240;
      hi = 479;
      return true;
    case BoundProperty::Width: case BoundProperty::Height: case BoundProperty::Radius:
      lo = 0;
      hi = 240;
      return true;
    case BoundProperty::CornerRadius:
      lo = 0;
      hi = 120;
      return true;
    case BoundProperty::Size:
      lo = 8;
      hi = 96;
      return true;
    case BoundProperty::StrokeWidth:
      lo = 1;
      hi = 32;
      return true;
    case BoundProperty::ScrollWidth: case BoundProperty::ScrollSpeed:
      lo = 1;
      hi = 240;
      return true;
    case BoundProperty::Angle: case BoundProperty::Sweep:
      lo = -360;
      hi = 360;
      return true;
    default:
      return false;
  }
}
// The full layer/property matrix from docs/features/themes.md, enforced here
// rather than only documented: a color property needs the matching static
// field already set (binding `stroke` cannot conjure a stroke into existence
// on a shape declared without one), and scroll.width/scroll.speed need a
// static `scroll` object already present.
static bool applicable(const Layer& layer, BoundProperty property, bool color) {
  if (color) {
    if (property == BoundProperty::Color) return layer.type == LayerType::Text;
    if (property == BoundProperty::Fill) return layer.type == LayerType::Shape && layer.hasFill;
    return property == BoundProperty::Stroke && layer.type == LayerType::Shape && layer.hasStroke;
  }
  if (property == BoundProperty::X || property == BoundProperty::Y) return true;
  if (property == BoundProperty::Frame) return layer.type == LayerType::Animation;
  if (property == BoundProperty::ScrollWidth || property == BoundProperty::ScrollSpeed)
    return layer.type == LayerType::Text && layer.scroll.enabled;
  if (layer.type == LayerType::Text) return property == BoundProperty::Size && !layer.font;
  if (layer.type != LayerType::Shape) return false;
  if (property == BoundProperty::StrokeWidth) return true;
  if (layer.shape == Shape::Rectangle)
    return property == BoundProperty::Width || property == BoundProperty::Height || property == BoundProperty::CornerRadius;
  if (layer.shape == Shape::Circle) return property == BoundProperty::Radius;
  if (layer.shape == Shape::Arc) return property == BoundProperty::Radius || property == BoundProperty::Sweep;
  if (layer.shape == Shape::Hand) return property == BoundProperty::Angle;
  if (layer.shape == Shape::Ticks) return property == BoundProperty::Radius;
  return property == BoundProperty::X2 || property == BoundProperty::Y2;
}
// Built-in names, spec 2 only. `time.*` is fixed; the five `device.*` names are
// the ones a firmware may provide (docs/features/themes.md).
// The tables and the messages sit in flash on the ESP8266, where a string
// literal would otherwise take RAM; the host tests see plain arrays.
static const char timeNames[9][12] PROGMEM = {"second", "minute", "hour", "hour12", "secondOfDay", "day", "month", "weekday", "moon"};
static const char needSpec2[] PROGMEM = "time.* and device.* sources need \"spec\": 2";
static const char unknownBuiltIn[] PROGMEM = "unknown time.* or device.* name";
static const char unknownTimeName[] PROGMEM = "unknown time.* name";
static const char everyTimeOnly[] PROGMEM = "only for a time.* source";
static const char showSourceKind[] PROGMEM = "expected a declared data field or a time.* source";
static const char reservedId[] PROGMEM = "time and device are the names of built-in sources";
static const char fontNeedsSpec2[] PROGMEM = "needs \"spec\": 2";
static const char urlOnlyLatLon[] PROGMEM = "only {lat} and {lon} may be used in the URL";
static const char urlNeedsPlaceholder[] PROGMEM = "\"location\" needs {lat} or {lon} in the URL";
static const char urlNeedsLocation[] PROGMEM = "add \"location\": true to use {lat} or {lon}";
static const char urlTooLong[] PROGMEM = "too long once {lat} and {lon} are filled in (at most 200 bytes)";
static const char urlAuthorityChars[] PROGMEM = "the host of a \"location\" source is the text before the first /, and it has none of @ ? # \\ { } [ ]";
static const char urlHostEmpty[] PROGMEM = "the host of a \"location\" source is empty";
static const char urlHostTooLong[] PROGMEM = "the host of a \"location\" source is at most 96 bytes";
static const char urlHostChars[] PROGMEM = "the host of a \"location\" source has a character that is not allowed in a host name";
static const char sizeWithFont[] PROGMEM = "not allowed with a font, which sets the size";
static const char tooManyFonts[] PROGMEM = "expected at most 4 fonts per theme";
static const char pauseNeedsLoop[] PROGMEM = "only for looping animations";
static const char pauseFrameBound[] PROGMEM = "not for a frame-bound animation";
void appendFlash(std::string& to, const char* text) {
  const size_t at = to.size();
  to.resize(at + strlen_P(text));
  memcpy_P(&to[at], text, to.size() - at);
}
void assignFlash(std::string& to, const char* text) {
  to.clear();
  appendFlash(to, text);
}
std::string fromFlash(const char* text) {
  std::string out;
  appendFlash(out, text);
  return out;
}
BuiltIn builtInSource(const std::string& source) {
  if (source.compare(0, 5, "time.") == 0) {
    for (size_t i = 0; i < 9; ++i)
      if (strcmp_P(source.c_str() + 5, timeNames[i]) == 0) return static_cast<BuiltIn>(static_cast<int>(BuiltIn::TimeSecond) + i);
  } else if (source.compare(0, 7, "device.") == 0) {
    for (size_t i = 0; i < 6; ++i) if (strcmp_P(source.c_str() + 7, deviceNames[i]) == 0) return BuiltIn::Device;
  }
  return BuiltIn::None;
}
// Age of the moon in whole days, 0-29: the time since the reference new moon
// (2000-01-06 18:14 UTC) modulo the mean synodic month (29.530588 d, rounded to
// 2551443 s). Integers only, no floating point. The clock's fields are read as
// UTC; the configured timezone's offset adds to the error (docs/features/themes.md).
static int moonAge(const tm& t) {
  // Days since 1970-01-01 of the proleptic Gregorian date (Howard Hinnant's algorithm).
  int32_t y = t.tm_year + 1900;
  const int32_t m = t.tm_mon + 1;
  if (m <= 2) --y;
  const int32_t era = (y >= 0 ? y : y - 399) / 400;
  const int32_t yoe = y - era * 400;
  const int32_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + t.tm_mday - 1;
  const int32_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  const int32_t days = era * 146097 + doe - 719468;
  const int64_t seconds = static_cast<int64_t>(days) * 86400 + t.tm_hour * 3600 + t.tm_min * 60 + t.tm_sec;
  const int64_t sinceNewMoon = seconds - 947182440;     // 2000-01-06 18:14:00 UTC
  int32_t into = static_cast<int32_t>(sinceNewMoon % 2551443);
  if (into < 0) into += 2551443;                        // before the reference: count back from it
  return into / 86400;
}
double timeValue(BuiltIn which, const tm& time) {
  switch (which) {
    case BuiltIn::TimeSecond: return time.tm_sec;
    case BuiltIn::TimeMinute: return time.tm_min;
    case BuiltIn::TimeHour: return time.tm_hour;
    case BuiltIn::TimeHour12: return time.tm_hour % 12;
    case BuiltIn::TimeSecondOfDay: return time.tm_hour * 3600 + time.tm_min * 60 + time.tm_sec;
    case BuiltIn::TimeDay: return time.tm_mday;
    case BuiltIn::TimeMonth: return time.tm_mon + 1;
    case BuiltIn::TimeWeekday: return time.tm_wday;
    case BuiltIn::TimeMoon: return moonAge(time);
    default: return 0;
  }
}
// A binding source is a declared data field or, under spec 2, a built-in
// value. Spec 1 keeps its exact rule: a name that is not a declared field is
// refused, and for a time./device. name the message says why.
static bool declaredSource(const Theme& theme, Binding& binding, const Fields& fields) {
  const bool dotted = binding.source.compare(0, 5, "time.") == 0 || binding.source.compare(0, 7, "device.") == 0;
  if (dotted && theme.spec < 2) {
    if (validFieldToken(binding.source, theme)) return true;
    return fields.fail("source", needSpec2);
  }
  if (dotted) {
    binding.builtin = builtInSource(binding.source);
    if (binding.builtin == BuiltIn::None) return fields.fail("source", unknownBuiltIn);
    return true;
  }
  return validFieldToken(binding.source, theme) || fields.fail("source", PSTR("expected a declared data field"));
}
// Shared by `input` (two finite doubles) and, via twoIntegers below, `output`
// (two ranged ints) -- both binding schemas need exactly a two-element array.
static bool twoReals(JsonVariantConst value, const Fields& fields, const char* key, double& first, double& second) {
  JsonArrayConst values = value.as<JsonArrayConst>();
  if (values.isNull() || values.size() != 2) return fields.fail(key, PSTR("expected exactly two finite numbers"));
  JsonVariantConst a = values[0], b = values[1];
  if ((!a.is<double>() && !a.is<long>() && !a.is<int>()) || (!b.is<double>() && !b.is<long>() && !b.is<int>()))
    return fields.fail(key, PSTR("expected exactly two finite numbers"));
  first = a.as<double>();
  second = b.as<double>();
  return (std::isfinite(first) && std::isfinite(second)) || fields.fail(key, PSTR("expected exactly two finite numbers"));
}
static bool twoIntegers(JsonVariantConst value, const Fields& fields, const char* key, int lo, int hi, int& first, int& second) {
  JsonArrayConst values = value.as<JsonArrayConst>();
  if (values.isNull() || values.size() != 2 || !values[0].is<int>() || !values[1].is<int>())
    return fields.failRange(key, PSTR("expected exactly two integers from "), lo, hi);
  first = values[0].as<int>();
  second = values[1].as<int>();
  if (first < lo || first > hi || second < lo || second > hi)
    return fields.failRange(key, PSTR("expected exactly two integers from "), lo, hi);
  return true;
}
// `bind.frame` on an animation (spec 2): the value picks the frame instead of
// the clock. Either the numeric mapping (`input`, `output`, `clamp`; the
// output ends are frame numbers) or `stops` (the last stop whose `at` is <= the
// value gives its `frame`; below the first stop, the first stop's frame). A
// moon cycle of 8 pictures needs 9 stops, so the limit is 16, not the color
// stops' 8. The stops reuse ColorStop: `value` holds the frame number.
// An optional `group` (frames per group; `frames` must be a multiple of it)
// makes the value pick a group instead of a frame, and the group then plays at
// the layer's fps and loop. The output ends and the stops' frames are then
// group numbers. The group size lives in Layer::group (no per-layer RAM: it
// takes a padding byte); the current group is state.frame / group.
static const char frameStopCount[] PROGMEM = "expected 1 to 16 stops";
static bool parseFrameBinding(JsonObjectConst declaration, const Fields& fields, const std::string& path, std::string& error,
                              const Theme& theme, Layer& layer, Binding& binding) {
  binding.stepped = fields.has("stops");
  if (!fields.keys(binding.stepped ? PSTR("|source|stops|group|") : PSTR("|source|input|output|clamp|group|")) || !fields.text("source", binding.source, 64)) return false;
  if (!declaredSource(theme, binding, fields)) return false;
  // With `group` the value picks a group of that many frames and the group
  // plays; the output ends and the stops' frames are group numbers.
  int last = layer.frames - 1;
  if (fields.has("group")) {
    if (!fields.number("group", 1, layer.frames, layer.group)) return false;
    if (layer.frames % layer.group) return fields.fail("group", PSTR("frames must be a multiple of group"));
    last = layer.frames / layer.group - 1;
  }
  if (!binding.stepped) {
    if (!twoReals(declaration["input"], fields, "input", binding.numeric.input0, binding.numeric.input1)) return false;
    if (binding.numeric.input0 == binding.numeric.input1) return fields.fail("input", PSTR("endpoints must differ"));
    if (!twoIntegers(declaration["output"], fields, "output", 0, last, binding.numeric.output0, binding.numeric.output1)) return false;
    return !fields.has("clamp") || fields.boolean("clamp", binding.numeric.clamp);
  }
  JsonArrayConst stops = declaration["stops"].as<JsonArrayConst>();
  if (stops.isNull() || stops.size() == 0 || stops.size() > 16) return fields.fail("stops", frameStopCount);
  double previous = 0;
  // One block of exactly the declared stops: push_back alone would grow the
  // table 1, 2, 4, 8, 16 and hold the old and the new block while it copies.
  binding.colors.stops.reserve(stops.size());
  for (size_t i = 0; i < stops.size(); ++i) {
    JsonObjectConst item = stops[i].as<JsonObjectConst>();
    Fields stop(item, path + ".stops[" + std::to_string(i) + "]", error);
    ColorStop step;
    if (!stop.keys(PSTR("|at|frame|")) || !stop.real("at", step.at) || !stop.number("frame", 0, last, step.value)) return false;
    if (i && step.at <= previous) return stop.fail("at", PSTR("stops must be strictly increasing"));
    previous = step.at;
    binding.colors.stops.push_back(step);
  }
  return true;
}
// Parses a text layer's `scroll` object. `mode` and `speed` are required;
// `pause` and `gap` keep their Scroll struct defaults when omitted. `gap` is
// rejected outright in bounce mode, where it has no effect (bounce only ever
// shows one copy of the text).
static bool parseScroll(JsonObjectConst object, const std::string& path, std::string& error, Layer& result) {
  JsonObjectConst scroll = object["scroll"].as<JsonObjectConst>();
  Fields fields(scroll, path + ".scroll", error);
  if (!fields.keys(PSTR("|width|mode|speed|pause|gap|"))) return false;
  if (!fields.number("width", 1, 240, result.scroll.width)) return false;
  std::string mode;
  if (!fields.text("mode", mode, 6) || !fields.number("speed", 1, 240, result.scroll.speed)) return false;
  if (mode == "loop") result.scroll.mode = ScrollMode::Loop;
  else if (mode == "bounce") result.scroll.mode = ScrollMode::Bounce;
  else return fields.fail("mode", PSTR("expected loop or bounce"));
  if (fields.has("pause") && !fields.number("pause", 0, 10000, result.scroll.pauseMs)) return false;
  if (fields.has("gap") && !fields.number("gap", 0, 240, result.scroll.gap)) return false;
  if (result.scroll.mode == ScrollMode::Bounce && fields.has("gap")) return fields.fail("gap", PSTR("not allowed in bounce mode"));
  result.scroll.enabled = true;
  return true;
}
// parseShow's messages and its key list, in flash like the ones above.
static const char showRulesMsg[] PROGMEM = "expected 1 to 4 rules";
static const char showRangesMsg[] PROGMEM = "expected 1 to 4 ranges";
static const char showPairMsg[] PROGMEM = "expected [low, high]";
static const char showNumbersMsg[] PROGMEM = "expected numbers or null";
static const char showSizeMsg[] PROGMEM = "expected numbers from -3.4e38 to 3.4e38, or null";
static const char showTooManyMsg[] PROGMEM = "expected at most " SMALLTV_STRINGIFY(THEME_MAX_SHOW_RULES) " rules in a theme";
static const char showOneNullMsg[] PROGMEM = "at most one end may be null";
static const char showOrderMsg[] PROGMEM = "low must not be above high";
static const char showKeys[] PROGMEM = "|source|every|in|missing|";
// True when `key` is "<source id>.<field id>" of a show rule's source and
// field (ShowAgeField: "<source id>.age"), compared in place so that no key
// string is built for each rule of each frame.
static bool isShowKey(const std::string& key, const ThemeDataSource& source, uint8_t field) {
  const std::string* name = field == ShowAgeField ? nullptr : &source.fields[field].id;
  const size_t length = name ? name->size() : 3;
  const size_t dot = source.id.size();
  if (key.size() != dot + 1 + length || key.compare(0, dot, source.id) != 0 || key[dot] != '.') return false;
  return (name ? key.compare(dot + 1, length, *name) : key.compare(dot + 1, length, "age")) == 0;
}
// Parses the `show` list of layer `layer` into t.show (see ShowRule): 1 to
// 4 rules, each a declared data field (or a time.* source, with an optional
// "every") and 1 to 4 inclusive [low, high] ranges, where null is an open end;
// spec 2 only, and at most MaxShowRules rules in all. The rules are put on
// layer 0: parseLayer() gives them their layer (a call with one argument
// fewer, which the stack of the load's loop needs).
__attribute__((noinline)) static bool parseShow(JsonObjectConst object, Theme& t, Layer& layer, const std::string& path, std::string& error) {
  Fields field(object, path, error);
  if (t.spec < 2) return field.fail("show", fontNeedsSpec2);
  JsonArrayConst rules = object["show"].as<JsonArrayConst>();
  if (rules.isNull() || rules.size() == 0 || rules.size() > 4) return field.fail("show", showRulesMsg);
  if (t.show.size() + rules.size() > MaxShowRules) return field.fail("show", showTooManyMsg);
  for (size_t i = 0; i < rules.size(); ++i) {
    const std::string rulePath = path + ".show[" + std::to_string(i) + "]";
    JsonObjectConst item = rules[i].as<JsonObjectConst>();
    Fields fields(item, rulePath, error);
    if (item.isNull()) return fields.fail("", PSTR("expected an object"));
    ShowRule& rule = t.show.emplace_back();
    rule.layer = 0;
    std::string source;
    if (!fields.keys(showKeys) || !fields.text("source", source, 64) || !fields.boolean("missing", rule.missing, false)) return false;
    if (source.compare(0, 5, "time.") == 0) {
      // A time.* source (spec 2, checked above), with the optional modulus. device.* is not offered to `show`.
      rule.builtin = builtInSource(source);
      if (rule.builtin == BuiltIn::None) return fields.fail("source", unknownTimeName);
      if (fields.has("every") && !fields.number("every", 2, 3600, rule.every)) return false;
      layer.timeBound = true;   // update() checks the layer again as the clock moves
    } else {
      if (fields.has("every")) return fields.fail("every", everyTimeOnly);
      if (!validFieldToken(source, t, &rule.source, &rule.field)) return fields.fail("source", showSourceKind);
    }
    JsonArrayConst ranges = item["in"].as<JsonArrayConst>();
    if (ranges.isNull() || ranges.size() == 0 || ranges.size() > 4) return fields.fail("in", showRangesMsg);
    rule.count = static_cast<uint8_t>(ranges.size());   // 1 to 4, checked above
    for (size_t r = 0; r < ranges.size(); ++r) {
      Fields range(item, rulePath + ".in[" + std::to_string(r) + "]", error);
      JsonArrayConst ends = ranges[r].as<JsonArrayConst>();
      if (ends.isNull() || ends.size() != 2) return range.fail("", showPairMsg);
      float value[2];
      for (size_t e = 0; e < 2; ++e) {
        JsonVariantConst end = ends[e];
        if (end.isNull()) value[e] = e ? INFINITY : -INFINITY;
        else if (end.is<double>() || end.is<long>() || end.is<int>()) {
          // A number that is infinite, or too big for a float, is not an open end: null is.
          const double number = end.as<double>();
          // (FLT_MAX, not 3.4e38: the float nearest to 3.4e38 is a little above it, and must pass.)
          if (!(std::fabs(number) <= static_cast<double>(FLT_MAX))) return range.fail("", showSizeMsg);
          value[e] = static_cast<float>(number);
        } else return range.fail("", showNumbersMsg);
      }
      if (std::isinf(value[0]) && std::isinf(value[1])) return range.fail("", showOneNullMsg);
      if (value[0] > value[1]) return range.fail("", showOrderMsg);
      rule.low[r] = value[0];
      rule.high[r] = value[1];
    }
  }
  return true;
}
// Parses a layer's `bind` object: at most 8 entries (already enforced key-by-
// key by ManifestScanner, but re-checked here on the parsed count),
// each either a numeric mapping or a color-stop table depending on which
// property it names.
static bool parseBindings(JsonObjectConst object, const Theme& theme, const std::string& path, std::string& error, Layer& layer) {
  JsonObjectConst objectBindings = object["bind"].as<JsonObjectConst>();
  Fields bindings(objectBindings, path + ".bind", error);
  if (objectBindings.isNull()) return bindings.fail("", PSTR("expected an object"));
  if (objectBindings.size() > 8) return bindings.fail("", PSTR("expected at most 8 bindings"));
  layer.bindings.reserve(objectBindings.size());
  for (JsonPairConst pair : objectBindings) {
    std::string name(pair.key().c_str(), pair.key().size());
    Binding binding;
    if (numericProperty(name, binding.property)) binding.color = false;
    else if (colorProperty(name, binding.property)) binding.color = true;
    else return bindings.fail(name.c_str(), PSTR("unknown binding target"));
    if (!applicable(layer, binding.property, binding.color)) return bindings.fail(name.c_str(), PSTR("binding is not applicable to this layer"));
    JsonObjectConst declaration = pair.value().as<JsonObjectConst>();
    Fields fields(declaration, path + ".bind." + name, error);
    if (declaration.isNull()) return fields.fail("", PSTR("expected an object"));
    if (binding.property == BoundProperty::Frame) {
      if (theme.spec < 2) return bindings.fail("frame", fontNeedsSpec2);
      if (!parseFrameBinding(declaration, fields, path + ".bind.frame", error, theme, layer, binding)) return false;
      layer.frameBound = true;
    } else if (binding.color) {
      if (!fields.keys(PSTR("|source|stops|")) || !fields.text("source", binding.source, 64)) return false;
      if (!declaredSource(theme, binding, fields)) return false;
      JsonArrayConst stops = declaration["stops"].as<JsonArrayConst>();
      if (stops.isNull() || stops.size() == 0 || stops.size() > 8) return fields.fail("stops", PSTR("expected 1 to 8 stops"));
      double previous = 0;
      binding.colors.stops.reserve(stops.size());   // as for the frame stops: one block, no growth by doubling
      for (size_t i = 0; i < stops.size(); ++i) {
        JsonObjectConst item = stops[i].as<JsonObjectConst>();
        Fields stop(item, path + ".bind." + name + ".stops[" + std::to_string(i) + "]", error);
        ColorStop color;
        if (!stop.keys(PSTR("|at|value|")) || !stop.real("at", color.at) || !stop.color("value", color.value)) return false;
        if (i && color.at <= previous) return stop.fail("at", PSTR("stops must be strictly increasing"));
        previous = color.at;
        binding.colors.stops.push_back(color);
      }
    } else {
      int lo = 0, hi = 0;
      if (!propertyRange(binding.property, lo, hi)) return fields.fail("", PSTR("expected a numeric binding target"));
      if (!fields.keys(PSTR("|source|input|output|clamp|")) || !fields.text("source", binding.source, 64)) return false;
      if (!declaredSource(theme, binding, fields)) return false;
      if (!twoReals(declaration["input"], fields, "input", binding.numeric.input0, binding.numeric.input1)) return false;
      if (binding.numeric.input0 == binding.numeric.input1) return fields.fail("input", PSTR("endpoints must differ"));
      if (!twoIntegers(declaration["output"], fields, "output", lo, hi, binding.numeric.output0, binding.numeric.output1)) return false;
      if (fields.has("clamp") && !fields.boolean("clamp", binding.numeric.clamp)) return false;
    }
    if (binding.builtin != BuiltIn::None && binding.builtin != BuiltIn::Device) layer.timeBound = true;
    layer.bindings.push_back(std::move(binding));
  }
  return true;
}
// Strictly parses a manifest into an immutable Theme, or fails closed with a
// diagnostic naming the offending field (`layers[2].bind.width: ...`). This
// is the single source of truth for the format: the device and the desktop
// tools (theme_native.cpp) both call this exact function, so validation can
// never drift between them. Every unknown field, wrong type, out-of-range
// value, or structural inconsistency (duplicate ID, undeclared binding
// source, ...) is rejected rather than coerced or ignored.
bool parseTheme(const std::string& json, Theme& out, std::string& error) {
  StringManifest source(json);
  return parseTheme(source, out, error);
}
__attribute__((noinline)) static bool parseLayer(JsonObjectConst o, Theme& t, Layer& l, BlockList<std::string>& ids, std::string& error);
// A JSON pass's failure as a diagnostic: an unreadable source, or the
// ArduinoJson error with the absolute byte it stopped at.
// `overflowed`: the filter ran out of memory. ArduinoJson then reports success
// and the keys the filter lost are missing, so the manifest looks invalid
// ("spec: expected an integer"); say NoMemory instead, as it does when a
// document runs out (which it reports itself).
static bool jsonFailed(DeserializationError err, const ManifestReader& reader, std::string& error, bool overflowed = false) {
  if (reader.failed()) assignFlash(error, PSTR("theme.json: could not be read"));
  else if (err) error = fromFlash(PSTR("theme.json: ")) + err.c_str() + " at byte " + std::to_string(reader.position());
  else if (overflowed) error = fromFlash(PSTR("theme.json: NoMemory at byte ")) + std::to_string(reader.position());
  else return false;
  return true;
}
// On the ESP8266 the loop stack is 4 KiB, and parsing JSON recurses: one
// frame per nesting level, in ArduinoJson and in ManifestScanner alike. So
// every recursive step runs from a small frame, and the validation, whose
// field checkers need large frames, runs only after it has returned. Each
// is a separate out-of-line function that parseTheme() calls in turn.

// The first pass's JSON: everything except the layers, which the scanner
// locates for parseLayers() to read one at a time.
__attribute__((noinline)) static bool readHeader(ManifestSource& json, JsonDocument& doc, std::string& error) {
  JsonDocument filter;
  for (const char* key : {"spec", "theme", "display", "data"}) filter[key] = true;
  ManifestReader reader(json, 0, json.size());
  auto err = deserializeJson(doc, reader, DeserializationOption::Filter(filter), DeserializationOption::NestingLimit(8));
  if (jsonFailed(err, reader, error, filter.overflowed())) return false;
  for (int c; (c = reader.read()) >= 0;) {
    if (c != ' ' && c != '\n' && c != '\r' && c != '\t') {
      assignFlash(error, PSTR("theme.json: trailing content after manifest"));
      return false;
    }
  }
  return !jsonFailed(err, reader, error);
}
// Validates the first pass's document and the root keys `scan` found.
__attribute__((noinline)) static bool parseHeader(JsonObjectConst root, const ManifestLayout& scan, Theme& t, std::string& error) {
  for (const auto& key : scan.rootKeys) {
    if (key != "spec" && key != "theme" && key != "display" && key != "layers" && key != "data") {
      error = printableKey(key.data(), key.size());
      appendFlash(error, PSTR(": unknown field"));
      return false;
    }
  }
  Fields r(root, "", error);
  // Spec 2 (#31) also allows STI2 images. Firmware up to 3.1.1 refuses it:
  // here, or already at the first STI2 image (readIndex() runs first).
  int spec = 0;
  if (!r.number("spec", 1, 2, spec)) return false;
  t.spec = static_cast<uint8_t>(spec);
  // ---- theme metadata ----
  auto meta = root["theme"].as<JsonObjectConst>();
  Fields m(meta, "theme", error);
  if (!m.keys(PSTR("|id|name|author|version|")) || !m.text("id", t.id, 48)) return false;
  if (!validId(t.id)) return m.fail("id", PSTR("use ASCII letters, digits, '-' or '_'"));
  if (!m.text("name", t.name, 96) || !m.text("author", t.author, 96) || !m.text("version", t.version, 32)) return false;
  // ---- display: width/height are fixed at 240x240 but still required, so a
  // manifest is explicit about the canvas it was authored for ----
  auto display = root["display"].as<JsonObjectConst>();
  Fields d(display, "display", error);
  int w = 0, h = 0;
  if (!d.keys(PSTR("|width|height|background|")) || !d.number("width", 240, 240, w) || !d.number("height", 240, 240, h) || !d.color("background", t.background)) return false;
  // ---- data sources: optional, at most 4, each with 1-8 fields ----
  bool hasData = false;
  for (JsonPairConst pair : root) if (pair.key() == "data") hasData = true;
  if (hasData) {
    auto sources = root["data"].as<JsonArrayConst>();
    if (sources.isNull()) return r.fail("data", PSTR("expected an array of sources"));
    if (sources.size() > MaxDataSources) return r.fail("data", PSTR("expected at most 4 sources"));
    t.data.reserve(sources.size());
    for (JsonObjectConst source : sources) {
      ThemeDataSource data;
      Fields sf(source, "data[" + std::to_string(t.data.size()) + "]", error);
      int interval = 0;
      if (!sf.keys(PSTR("|id|url|interval|insecureTls|location|fields|")) || !sf.text("id", data.id, 32) || !sf.text("url", data.url, MaxDataUrl) || !sf.number("interval", 10, 86400, interval) || !sf.boolean("insecureTls", data.insecureTls, false) || !sf.boolean("location", data.location, false)) return false;
      if (data.location && t.spec < 2) return sf.fail("location", fontNeedsSpec2);
      if (!validId(data.id) || data.id.find('.') != std::string::npos) return sf.fail("id", PSTR("use ASCII letters, digits, '-' or '_'"));
      if (t.spec >= 2 && (data.id == "time" || data.id == "device")) return sf.fail("id", reservedId);
      // The embedded TLS client cannot validate a server certificate, so an
      // https:// source must explicitly acknowledge that with `insecureTls`
      // rather than the firmware silently accepting unauthenticated TLS.
      size_t hostStart = data.url.rfind("https://", 0) == 0 ? 8 : data.url.rfind("http://", 0) == 0 ? 7 : std::string::npos;
      if (hostStart == std::string::npos) return sf.fail("url", PSTR("only http:// and https:// URLs are supported"));
      if (hostStart == 8 && !data.insecureTls) return sf.fail("insecureTls", PSTR("set true to acknowledge that HTTPS certificate validation is unavailable"));
      size_t hostEnd = data.url.find('/', hostStart);
      if (hostStart == data.url.size() || (hostEnd == hostStart) || (data.url[hostStart] == '?' || data.url[hostStart] == '#')) return sf.fail("url", PSTR("URL must include a host"));
      // {lat} and {lon} (the device location, filled in at each fetch) belong to a
      // source that says so; the width counts each one at its longest value
      // (-90.00 is 6 bytes, -180.00 is 7). Without the key the URL is read as it always was,
      // except for the two names that only a "location" source may use.
      size_t lats, lons;
      const bool clean = urlPlaceholders(data.url, lats, lons);
      if (data.location) {
        if (!clean) return sf.fail("url", urlOnlyLatLon);
        if (lats + lons == 0) return sf.fail("url", urlNeedsPlaceholder);
        if (data.url.size() + (LocationLatBytes - 5) * lats + (LocationLonBytes - 5) * lons > MaxDataUrl) return sf.fail("url", urlTooLong);
        // The theme list shows the host to the user, who decides whether the location may go there: it
        // must be the host the client connects to, so the authority has no character that two readers of
        // the URL could read in two ways (no user info, no {lat}, no IPv6 brackets: locationAuthorityChars).
        if (!locationAuthorityChars(data.url)) return sf.fail("url", urlAuthorityChars);
        const std::string host = urlHost(data.url);
        // `http://:80/f?q={lat}` has a port and no name: nothing for the list to show, nothing for the user to agree to.
        if (host.empty()) return sf.fail("url", urlHostEmpty);
        if (host.size() > MaxLocationHost) return sf.fail("url", urlHostTooLong);
        if (!locationHostChars(host)) return sf.fail("url", urlHostChars);
      } else if (lats + lons != 0) return sf.fail("url", urlNeedsLocation);
      data.interval = static_cast<uint32_t>(interval);
      data.listIndexes = t.spec >= 2;
      auto fields = source["fields"].as<JsonArrayConst>();
      if (fields.isNull() || fields.size() == 0 || fields.size() > MaxDataFields) return sf.fail("fields", PSTR("expected 1 to 8 fields"));
      data.fields.reserve(fields.size());
      for (JsonObjectConst field : fields) {
        ThemeDataField item;
        Fields ff(field, "data[" + std::to_string(t.data.size()) + "].fields[" + std::to_string(data.fields.size()) + "]", error);
        if (!ff.keys(PSTR("|id|path|decimals|")) || !ff.text("id", item.id, 24) || !ff.text("path", item.path, 96)) return false;
        // `decimals` rounds the text of a fetched number (spec 2 only).
        if (ff.has("decimals") && t.spec < 2) return ff.fail("decimals", fontNeedsSpec2);
        if (!ff.number("decimals", 0, 3, item.decimals, false)) return false;
        if (!validId(item.id) || item.id.find('.') != std::string::npos) return ff.fail("id", PSTR("use ASCII letters, digits, '-' or '_'"));
        for (const auto& old : data.fields) if (old.id == item.id) return ff.fail("id", PSTR("duplicate field ID"));
        size_t pathPart = 0;
        for (size_t p = 0; p <= item.path.size(); ++p) {
          if (p == item.path.size() || item.path[p] == '.') {
            if (p == pathPart) return ff.fail("path", PSTR("use non-empty dotted JSON object keys"));
            pathPart = p + 1;
            continue;
          }
          char c = item.path[p];
          if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return ff.fail("path", PSTR("use a dotted JSON object path"));
        }
        data.fields.push_back(std::move(item));
      }
      for (const auto& old : t.data) if (old.id == data.id) return sf.fail("id", PSTR("duplicate data source ID"));
      t.data.push_back(std::move(data));
    }
  }
  // ---- layers: 0 to MaxLayers (40 by default), drawn back to front in array order ----
  if (!scan.layersFound || scan.layerCount > MaxLayers) return r.fail("layers", PSTR("expected an array of at most " SMALLTV_STRINGIFY(THEME_MAX_LAYERS) " layers"));
  return true;
}
// One element of the root `layers` array, as its own document.
__attribute__((noinline)) static bool readLayer(ManifestSource& json, const ManifestLayout::Range& range, JsonDocument& doc, std::string& error) {
  ManifestReader reader(json, range.begin, range.end);
  // The root object and the layers array are two of the eight levels. The
  // first pass already enforces the limit on the whole document (a looser
  // value here changes no test result); this keeps a layer's parse from
  // depending on that.
  auto err = deserializeJson(doc, reader, DeserializationOption::NestingLimit(6));
  return !jsonFailed(err, reader, error);
}
// A spec 2 theme's translations are counted before its layers are parsed, so
// the list reserves exactly that many entries. Left to open its blocks as the
// layers come, the first translation would take a whole block (issue #30),
// about 750 bytes for a text of two letters. The count is capped at what
// MaxTranslationBytes can hold at the least, and parseTextValue() still checks
// every text against it, so a manifest over the limit is refused there.
// The same pass counts the `show` rules, for the same reason: the first rule
// would open a whole block (768 bytes). That count is capped at MaxShowRules,
// which parseShow() enforces.
__attribute__((noinline)) static bool reserveCounted(ManifestSource& json, const ManifestLayout& scan, Theme& t, std::string& error) {
  JsonDocument filter;
  filter["value"] = true;
  filter["show"] = true;
  size_t count = 0, rules = 0;
  for (const auto& range : scan.layerRanges) {
    JsonDocument doc;
    ManifestReader reader(json, range.begin, range.end);
    auto err = deserializeJson(doc, reader, DeserializationOption::Filter(filter), DeserializationOption::NestingLimit(6));
    if (jsonFailed(err, reader, error)) return false;
    for (JsonPairConst p : doc["value"].as<JsonObjectConst>())
      if (languageIndex(p.key().c_str(), p.key().size()) > 0) ++count;
    rules += doc["show"].as<JsonArrayConst>().size();
  }
  size_t most = MaxTranslationBytes / sizeof(LocalizedText);
  t.translations.reserve(count < most ? count : most);
  t.show.reserve(rules < MaxShowRules ? rules : MaxShowRules);
  return true;
}
// A layer in the same place, as new: the one layer a check keeps is used
// again for each layer of the manifest, so no block is given back and asked
// for again.
static Layer& renew(Layer& layer) {
  layer.~Layer();
  return *new (&layer) Layer();
}
// The second pass: each layer `scan` found, parsed on its own and its JSON
// freed before the next. A load keeps the layers in `t`. A check (`check` is
// set) keeps one: the first goes into a list that has room for one, each
// later layer takes its place, and each is shown to `check` with its JSON
// already freed. What the layers share stays in `t` as in a load (the data
// sources, the fonts, the IDs, the show rules and the translations that
// count against the theme's limits), so the answer is the same, and so is the
// error text of a manifest that is refused. The frame of this function is on
// every chain of the load's loop stack: it holds no more than it did.
__attribute__((noinline)) static bool parseLayers(ManifestSource& json, const ManifestLayout& scan, Theme& t, LayerCheck* check, std::string& error) {
  t.layers.reserve(check ? 1 : scan.layerRanges.size());
  if (t.spec >= 2 && !reserveCounted(json, scan, t, error)) return false;
  // The layer IDs seen so far, for the duplicate check; Layer does not keep
  // its ID, so they exist only while the layers are parsed.
  BlockList<std::string> ids;
  ids.reserve(scan.layerRanges.size());
  for (size_t index = 0; index < scan.layerRanges.size(); ++index) {
    {
      JsonDocument doc;
      if (!readLayer(json, scan.layerRanges[index], doc, error)) return false;
      Layer& layer = check && index ? renew(t.layers[0]) : t.layers.emplace_back();
      if (!parseLayer(doc.as<JsonObjectConst>(), t, layer, ids, error)) return false;
    }
    if (check) check->layer(index, t.layers[0], t);
  }
  return true;
}
// The manifest is never held as one document, which on the ESP8266 would
// not fit next to a running theme (issue #30). A first pass parses
// everything except the layers; the scanner then finds each layer's bytes,
// and every layer is parsed on its own. This function holds only what the
// passes share, so its own stack frame stays small.
// With `check` set (Package::validate()) the layers are not kept: see
// parseLayers(). Everything else is the same function, so a check and a load
// give the same answer and the same text.
bool parseTheme(ManifestSource& json, Theme& out, std::string& error, LayerCheck* check) {
  error.clear();
  if (json.size() == 0 || json.size() > MaxManifest) {
    assignFlash(error, PSTR("theme.json: expected 1 to 16384 bytes"));
    return false;
  }
  ManifestLayout scan;
  // On the heap: 132 bytes that every pass would otherwise carry on the
  // stack, and the stack is the tighter limit here.
  std::unique_ptr<Theme> t(new Theme());
  {
    // Freed at the end of this block, before the layers are read.
    JsonDocument doc;
    if (!readHeader(json, doc, error)) return false;
    // ArduinoJson has already validated syntax and nesting depth at this
    // point; only now is it safe to re-walk the raw text for what the
    // filtered pass cannot see (see ManifestScanner's own comment).
    if (!scanManifest(json, scan, error) || !parseHeader(doc.as<JsonObjectConst>(), scan, *t, error)) return false;
  }
  if (!parseLayers(json, scan, *t, check, error)) return false;
  out = std::move(*t);
  error.clear();
  return true;
}
// Each shape's allowed keys. In flash on the ESP8266, where a string literal
// would take RAM; Fields::keys() reads them with the _P functions.
static const char rectangleKeys[] PROGMEM = "|id|type|shape|x|y|width|height|fill|stroke|strokeWidth|cornerRadius|scroll|bind|show|";
static const char circleKeys[] PROGMEM = "|id|type|shape|x|y|radius|fill|stroke|strokeWidth|scroll|bind|show|";
static const char lineKeys[] PROGMEM = "|id|type|shape|x|y|x2|y2|stroke|strokeWidth|scroll|bind|show|";
static const char arcKeys[] PROGMEM = "|id|type|shape|x|y|radius|start|sweep|stroke|strokeWidth|bind|show|";
static const char handKeys[] PROGMEM = "|id|type|shape|x|y|length|tail|angle|stroke|strokeWidth|bind|show|";
static const char ticksKeys[] PROGMEM = "|id|type|shape|x|y|radius|count|length|stroke|strokeWidth|bind|show|";
static const char textKeys[] PROGMEM = "|id|type|x|y|anchor|value|size|font|color|scroll|bind|show|";
static const char imageKeys[] PROGMEM = "|id|type|x|y|source|scroll|bind|show|";
static const char animationKeys[] PROGMEM = "|id|type|x|y|width|height|source|frames|fps|loop|pause|scroll|bind|show|";
// What one translation holds while the theme runs: its entry and, once the
// text outgrows the string's inline buffer, the heap block behind it. This is
// what MaxTranslationBytes bounds -- the text alone says nothing of the entry,
// which dwarfs a two-letter text -- and what reserveCounted() sets aside.
static size_t translationCost(size_t length) {
  return sizeof(LocalizedText) + (length > std::string().capacity() ? length + 1 : 0);
}
// The two translation messages that are put together, out of parseTextValue()'s
// frame (the loop stack).
__attribute__((noinline)) static bool failLanguage(const Fields& f, const char* code, size_t size) {
  std::string reason = fromFlash(PSTR("unknown language "));
  reason += printableKey(code, size);
  appendFlash(reason, PSTR(", expected en, pt, es, fr, de, it or ru"));
  return f.fail("value", reason);
}
__attribute__((noinline)) static bool failTranslationBytes(const Fields& f) {
  std::string reason = fromFlash(PSTR("the translations of a theme share "));
  reason += std::to_string(MaxTranslationBytes);
  appendFlash(reason, PSTR(" bytes of RAM, "));
  reason += std::to_string(sizeof(LocalizedText));
  appendFlash(reason, PSTR(" for each plus its text past "));
  reason += std::to_string(std::string().capacity());
  appendFlash(reason, PSTR(" characters"));
  return f.fail("value", reason);
}
// A text layer's `value`: a string, or under spec 2 an object of strings by
// language code. `en` is required, so there is always a text to fall back to;
// every code must be a known one, at most once, and every string passes the
// same checks as a plain value.
__attribute__((noinline)) static bool parseTextValue(JsonObjectConst o, Theme& t, const Fields& f, Layer& l) {
  JsonObjectConst languages = o["value"].as<JsonObjectConst>();
  if (languages.isNull()) {
    if (!f.text("value", l.content, 128)) return false;
    return validText(l.content, t) || f.fail("value", PSTR("use printable ASCII and declared clock/data variables only"));
  }
  if (t.spec < 2) return f.fail("value", PSTR("a text per language needs spec 2"));
  bool english = false;
  for (JsonPairConst p : languages) {
    int index = languageIndex(p.key().c_str(), p.key().size());
    if (index < 0) return failLanguage(f, p.key().c_str(), p.key().size());
    if (!p.value().is<const char*>()) return f.fail("value", PSTR("each language needs a string"));
    JsonString s = p.value().as<JsonString>();
    std::string text(s.c_str(), s.size());
    if (text.empty() || text.size() > 128) return f.fail("value", PSTR("each language expects 1 to 128 bytes"));
    if (!validText(text, t)) return f.fail("value", PSTR("use printable ASCII and declared clock/data variables only"));
    if (index == 0) {
      english = true;
      l.content = std::move(text);
    } else {
      size_t cost = translationCost(text.size());
      if (t.translationBytes + cost > MaxTranslationBytes)
        return failTranslationBytes(f);
      t.translationBytes = static_cast<uint16_t>(t.translationBytes + cost);
      if (!l.translationCount) l.firstTranslation = static_cast<uint16_t>(t.translations.size());
      ++l.translationCount;
      LocalizedText& item = t.translations.emplace_back();
      item.language = static_cast<uint8_t>(index);
      item.text = std::move(text);
    }
  }
  return english || f.fail("value", PSTR("the en text is required"));
}
// Parses one element of the root `layers` array into `l`, which parseLayers()
// made in place (in the theme's list, or where a check keeps its one layer): a
// Layer is over 100 bytes, too many for the ESP8266's loop stack this deep in
// a parse. The layer is checked against the data sources of `t`; `ids` holds
// the earlier layers' IDs, so its size is this layer's number. A failure
// leaves the layer half-filled, which is harmless because the parse then ends
// and its theme is discarded.
__attribute__((noinline)) static bool parseLayer(JsonObjectConst o, Theme& t, Layer& l, BlockList<std::string>& ids, std::string& error) {
  std::string type, id;
  const size_t index = ids.size();
  std::string layerPath = "layers[" + std::to_string(index) + "]";
  Fields f(o, layerPath, error);
  if (o.isNull()) return f.fail("", PSTR("expected an object"));
  if (!f.text("id", id, 48)) return false;
  if (!validId(id)) return f.fail("id", PSTR("use ASCII letters, digits, '-' or '_'"));
  for (const auto& old : ids) if (old == id) return f.fail("id", PSTR("duplicate layer ID"));
  ids.push_back(std::move(id));
  if (!f.text("type", type, 16) || !f.number("x", -240, 479, l.x) || !f.number("y", -240, 479, l.y)) return false;
  if (type == "text") {
    l.type = LayerType::Text;
    if (!f.keys(textKeys) || !parseTextValue(o, t, f, l)) return false;
    if (f.has("font")) {
      // A package font (#31): fonts/<name>.stf, whose line height is the
      // layer's size, so `size` is not given.
      std::string name;
      if (t.spec < 2) return f.fail("font", fontNeedsSpec2);
      if (!f.text("font", name, 32)) return false;
      if (!validId(name)) return f.fail("font", PSTR("use ASCII letters, digits, '-' or '_'"));
      if (f.has("size")) return f.fail("size", sizeWithFont);
      size_t i = 0;
      while (i < t.fonts.size() && t.fonts[i].name != name) ++i;
      if (i == MaxFonts) return f.fail("font", tooManyFonts);
      if (i == t.fonts.size()) {
        t.fonts.emplace_back();
        t.fonts.back().name = std::move(name);
      }
      l.font = static_cast<uint8_t>(i + 1);
    } else if (!f.number("size", 8, 96, l.size)) return false;
    if (!f.color("color", l.color)) return false;
    std::string anchor = "top-left";
    if (!f.text("anchor", anchor, 20, false)) return false;
    // The 9 anchor names are a 3x3 grid in row-major order (left/center/right
    // columns, top/center/bottom rows), so its index decomposes directly
    // into the 0/1/2 column and row bounds() later uses to offset the text
    // cell by half its width/height per axis.
    const char* anchors[] = {"top-left", "top-center", "top-right", "center-left", "center", "center-right", "bottom-left", "bottom-center", "bottom-right"};
    int a = 0;
    for (; a < 9; ++a) if (anchor == anchors[a]) break;
    if (a == 9) return f.fail("anchor", PSTR("unsupported text anchor"));
    l.anchorX = a % 3;
    l.anchorY = a / 3;
  } else if (type == "image" || type == "animation") {
    l.type = type == "image" ? LayerType::Image : LayerType::Animation;
    if (!f.keys(type == "image" ? imageKeys : animationKeys) || !f.text("source", l.content, 110)) return false;
    if (!validPath(l.content)) return f.fail("source", PSTR("expected a safe relative asset path"));
    if (type == "animation") {
      int frames = 0, fps = 0;
      if (!f.number("width", 1, 240, l.width) || !f.number("height", 1, 240, l.height) || !f.number("frames", 1, 240, frames) || !f.number("fps", 1, 15, fps)) return false;
      if (!o["loop"].is<bool>()) return f.fail("loop", PSTR("expected true or false"));
      l.frames = frames;
      l.fps = fps;
      l.loop = o["loop"].as<bool>();
      // `pause`: milliseconds hidden after the last frame, kept as whole
      // frames (rounded up) so the frame clock below steps through them.
      int pause = 0;
      if (!f.number("pause", 0, 60000, pause, false)) return false;
      if (pause && !l.loop) return f.fail("pause", pauseNeedsLoop);
      l.pauseFrames = (pause * fps + 999) / 1000;
    }
    // assetPath() appends a per-frame suffix; the *compiled* path (what
    // ends up inside the .stheme container) must itself fit the package
    // format's 120-byte path limit, not just the declared `source`.
    if (assetPath(l, l.frames - 1).size() > 120) return f.fail("source", PSTR("compiled asset path exceeds 120 bytes"));
  } else if (type == "shape") {
    l.type = LayerType::Shape;
    std::string shape;
    if (!f.text("shape", shape, 16)) return false;
    const bool rotation = shape == "arc" || shape == "hand" || shape == "ticks";
    if (rotation && t.spec < 2) return f.fail("shape", PSTR("arc, hand and ticks need \"spec\": 2"));
    if (shape != "rectangle" && shape != "circle" && shape != "line" && !rotation)
      return f.fail("shape", t.spec < 2 ? PSTR("expected rectangle, circle or line") : PSTR("expected rectangle, circle, line, arc, hand or ticks"));
    const char* allowed = shape == "rectangle" ? rectangleKeys : shape == "circle" ? circleKeys :
      shape == "arc" ? arcKeys : shape == "hand" ? handKeys : shape == "ticks" ? ticksKeys : lineKeys;
    if (!f.keys(allowed)) return false;
    l.hasFill = !o["fill"].isNull();
    l.hasStroke = !o["stroke"].isNull();
    if (!l.hasFill && !l.hasStroke) return f.fail(shape == "line" || rotation ? "stroke" : "fill", PSTR("provide a fill or stroke color"));
    if ((l.hasFill && !f.color("fill", l.fill)) || (l.hasStroke && !f.color("stroke", l.stroke)) || !f.number("strokeWidth", 1, 32, l.strokeWidth, false)) return false;
    if (rotation) {
      // Every pixel of an arc, hand or tick is `stroke`; `fill` is not a key.
      if (shape == "arc") {
        l.shape = Shape::Arc;
        if (!f.number("radius", 1, 240, l.radius) || !f.number("start", -360, 360, l.x2) || !f.number("sweep", -360, 360, l.y2)) return false;
      } else if (shape == "hand") {
        l.shape = Shape::Hand;
        if (!f.number("length", 1, 240, l.radius) || !f.number("tail", 0, 240, l.cornerRadius, false) || !f.number("angle", -360, 360, l.x2)) return false;
      } else {
        l.shape = Shape::Ticks;
        if (!f.number("radius", 1, 240, l.radius) || !f.number("count", 1, 60, l.x2) || !f.number("length", 1, 240, l.y2)) return false;
      }
    } else if (shape == "rectangle") {
      if (!f.number("width", 1, 240, l.width) || !f.number("height", 1, 240, l.height)) return false;
      if (f.has("cornerRadius") && !f.number("cornerRadius", 0, 120, l.cornerRadius)) return false;
    } else if (shape == "circle") {
      l.shape = Shape::Circle;
      if (!f.number("radius", 1, 240, l.radius)) return false;
    } else {
      l.shape = Shape::Line;
      if (!l.hasStroke) return f.fail("stroke", PSTR("required for a line"));
      if (!f.number("x2", -240, 479, l.x2) || !f.number("y2", -240, 479, l.y2)) return false;
    }
  } else return f.fail("type", PSTR("expected text, image, animation or shape"));
  // `scroll`, `bind` and `show` are common to every layer type's own `keys()`
  // list above, so they are parsed once here rather than duplicated per branch.
  if (f.has("scroll")) {
    if (l.type != LayerType::Text) return f.fail("scroll", PSTR("only allowed on text layers"));
    if (!parseScroll(o, layerPath, error, l)) return false;
  }
  if (f.has("bind") && !parseBindings(o, t, layerPath, error, l)) return false;
  if (f.has("show")) {
    const size_t first = t.show.size();
    if (!parseShow(o, t, l, layerPath, error)) return false;
    for (size_t rule = first; rule < t.show.size(); ++rule) t.show[rule].layer = static_cast<uint8_t>(index);
  }
  // A frame picked by a value never runs past its last frame, and a group has
  // no "after the last frame" of its own, so there is nothing to pause.
  if (l.frameBound && l.pauseFrames) return f.fail("pause", pauseFrameBound);
  return true;
}
// A fetched value as text: strings are cut to 31 bytes, numbers and booleans
// are written as JSON, everything else (null, list, object) is "--".
static std::string dataValue(JsonVariantConst value) {
  if (value.isNull()) return "--";
  if (value.is<const char*>()) {
    std::string s = value.as<const char*>();
    if (s.size() > 31) s.resize(31);
    return s;
  }
  if (!value.is<bool>() && !value.is<int>() && !value.is<long>() && !value.is<float>() && !value.is<double>()) return "--";
  char encoded[40] = {};
  size_t n = serializeJson(value, encoded, sizeof(encoded) - 1);
  encoded[n] = 0;
  if (n >= sizeof(encoded) - 1) return "--";
  return std::string(encoded);
}
// A path part that picks a list element: one or two digits, no leading zero,
// 0 to 23 (a 24-hour hourly list). (A digit key on an object stays a key; see dataPath.)
static bool listIndex(const std::string& part, size_t& index) {
  if (part.empty() || part.size() > 2 || (part.size() > 1 && part[0] == '0')) return false;
  index = 0;
  for (char c : part) {
    if (c < '0' || c > '9') return false;
    index = index * 10 + (c - '0');
  }
  return index <= 23;
}
// Follows a dotted path through objects, and through lists when `lists` is set
// (spec 2); null when a part is missing or the value at that step is neither.
static JsonVariantConst dataPath(JsonVariantConst root, const std::string& path, bool lists) {
  size_t start = 0;
  while (start < path.size()) {
    size_t dot = path.find('.', start);
    std::string part = path.substr(start, dot == std::string::npos ? std::string::npos : dot - start);
    size_t index = 0;
    if (part.empty()) return JsonVariantConst();
    if (root.is<JsonObjectConst>()) root = root[part.c_str()];
    else if (lists && root.is<JsonArrayConst>() && listIndex(part, index)) root = root[index];
    else return JsonVariantConst();
    if (dot == std::string::npos) break;
    start = dot + 1;
  }
  return root;
}
namespace {
// Builds the filter for a source: a tree with `true` where a field's path ends.
// (A path with an empty part finds nothing in dataPath; here it only adds a key
// that nothing has.)
static void addFieldFilter(JsonVariant node, const std::string& path, bool lists) {
  size_t start = 0;
  for (;;) {
    if (node.is<bool>() && node.as<bool>()) return;   // everything under here is kept already
    const size_t dot = path.find('.', start);
    const std::string part = path.substr(start, dot == std::string::npos ? std::string::npos : dot - start);
    size_t index = 0;
    // A filter cannot pick one list element, and a digit may be an object key:
    // keep all of what is here and let dataPath choose.
    if (lists && listIndex(part, index)) {
      node.set(true);
      return;
    }
    JsonObject object = node.is<JsonObject>() ? node.as<JsonObject>() : node.to<JsonObject>();
    // Bound to the member itself (a JsonVariant assigned from another would
    // copy its value instead).
    JsonVariant member = object[part].isNull() ? object[part].to<JsonVariant>() : object[part].as<JsonVariant>();
    if (dot == std::string::npos) {
      member.set(true);
      return;
    }
    // Assigning a JsonVariant copies the value it points to; to walk on, the
    // handle itself is rebuilt in place (it holds two pointers and needs no
    // destructor), which keeps this loop at one frame whatever the path's depth.
    new (&node) JsonVariant(member);
    start = dot + 1;
  }
}
// A reply held in a string, in the reader form ArduinoJson takes.
class StringReply : public DataReply {
 public:
  explicit StringReply(const std::string& text) : text_(text) {}
  int read() override { return at_ < text_.size() ? static_cast<unsigned char>(text_[at_++]) : -1; }
  size_t readBytes(char* dest, size_t count) override {
    const size_t n = std::min(count, text_.size() - at_);
    memcpy(dest, text_.data() + at_, n);
    at_ += n;
    return n;
  }
 private:
  const std::string& text_;
  size_t at_ = 0;
};
// Passes the bytes on and remembers the first one that is not white space.
// With a filter, ArduinoJson skips what no field names and does not look at
// what it skips: a root that is no JSON at all (an error page) passes as an
// empty object. A reply must be an object or a list, so this says which it is.
class RootWatch {
 public:
  explicit RootWatch(DataReply& reply) : reply_(reply) {}
  int read() {
    const int c = reply_.read();
    if (c >= 0) see(static_cast<char>(c));
    return c;
  }
  // (ArduinoJson reads JSON one byte at a time through read(); readBytes() is
  // only for MessagePack, so a use of it would not compile here.)
  bool container() const { return first_ == '{' || first_ == '['; }
 private:
  void see(char c) {
    if (!first_ && c != ' ' && c != '\t' && c != '\r' && c != '\n') first_ = c;
  }
  DataReply& reply_;
  char first_ = 0;
};
// The two steps around the parse are out of line, siblings of it: their
// locals (path parts, the strings of a value) are gone while the parse runs
// and the reader waits on the network, which is the deep part of the loop
// stack (4 KB on the ESP8266; a called function's frame stacks on top of its
// caller's whole frame, so work split into siblings costs less than nested).
__attribute__((noinline)) bool buildFilter(JsonDocument& filter, const ThemeDataSource& source) {
  for (const auto& field : source.fields) addFieldFilter(filter.as<JsonVariant>(), field.path, source.listIndexes);
  return !filter.overflowed();
}
__attribute__((noinline)) void appendValues(const JsonDocument& doc, const ThemeDataSource& source, std::vector<ThemeValue>& values) {
  values.reserve(values.size() + source.fields.size());
  for (const auto& field : source.fields)
    values.push_back({source.id + "." + field.id, dataValue(dataPath(doc.as<JsonVariantConst>(), field.path, source.listIndexes))});
}
// The filter, the parse and the values, for any reply that ArduinoJson can read.
bool extractFiltered(DataReply& reply, const ThemeDataSource& source, std::vector<ThemeValue>& values, size_t budget) {
  BudgetAllocator allocator(budget);
  JsonDocument filter(&allocator);
  if (!buildFilter(filter, source)) return false;
  JsonDocument doc(&allocator);
  RootWatch input(reply);
  if (deserializeJson(doc, input, DeserializationOption::Filter(filter), DeserializationOption::NestingLimit(8)) || !input.container()) return false;
  appendValues(doc, source, values);
  return true;
}
}
bool extractThemeValues(const std::string& body, const ThemeDataSource& source, std::vector<ThemeValue>& values, size_t budget) {
  StringReply reply(body);
  return extractFiltered(reply, source, values, budget);
}
bool extractThemeValues(DataReply& reply, const ThemeDataSource& source, std::vector<ThemeValue>& values, size_t budget) {
  return extractFiltered(reply, source, values, budget);
}
std::string expandText(const std::string& value, const tm* t) {
  static const std::vector<ThemeValue> empty;
  return expandText(value, t, empty);
}
// Russian date words share a packed table. Each BMP letter occupies one
// char16_t, so the byte-sized offsets count letters, not UTF-8 bytes.
enum : uint8_t { ruMonths = 0, ruDateMonths = 12, ruWeekdays = 24, ruWD = 31 };
static const char16_t ruLetters[] PROGMEM =
    u"Январь" u"Февраль" u"Март" u"Апрель" u"Май" u"Июнь" u"Июль" u"Август" u"Сентябрь" u"Октябрь" u"Ноябрь" u"Декабрь"
    u"января" u"февраля" u"марта" u"апреля" u"мая" u"июня" u"июля" u"августа" u"сентября" u"октября" u"ноября" u"декабря"
    u"Воскресенье" u"Понедельник" u"Вторник" u"Среда" u"Четверг" u"Пятница" u"Суббота"
    u"Вс" u"Пн" u"Вт" u"Ср" u"Чт" u"Пт" u"Сб";
static const uint8_t ruOffsets[] PROGMEM = {
    0, 6, 13, 17, 23, 26, 30, 34, 40, 48, 55, 61,
    68, 74, 81, 86, 92, 95, 99, 103, 110, 118, 125, 131,
    138, 149, 160, 167, 172, 179, 186,
    193, 195, 197, 199, 201, 203, 205,
    sizeof(ruLetters) / sizeof(ruLetters[0]) - 1
};

__attribute__((noinline)) static bool russianName(const ThemeFont* font, unsigned word, std::string& value, bool shortMonth = false) {
  if (!font || !font->sparse) return false;
  unsigned first = pgm_read_byte(ruOffsets + word);
  // Each Russian month abbreviation is the first three letters of its standalone name.
  unsigned end = shortMonth ? first + 3 : pgm_read_byte(ruOffsets + word + 1);
  char buf[12]; // longest date word is 11 letters
  if (end >= sizeof(ruLetters) / sizeof(ruLetters[0]) || end - first > sizeof(buf)) return false;
  size_t used = 0;
  for (unsigned i = first; i < end; ++i) {
    uint16_t code = pgm_read_word(ruLetters + i);
    uint8_t glyph = font->sparseGlyph(code);
    if (!glyph) return false;
    buf[used++] = char(glyph);
  }
  value.assign(buf, used);
  return true;
}
constexpr size_t MonthSlot = 11, DaySlot = 14, ShortSlot = 5;
static const char monthNames[kRussian][12][MonthSlot] PROGMEM = {
  {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"},
  {"Janeiro", "Fevereiro", "Marco", "Abril", "Maio", "Junho", "Julho", "Agosto", "Setembro", "Outubro", "Novembro", "Dezembro"},
  {"Enero", "Febrero", "Marzo", "Abril", "Mayo", "Junio", "Julio", "Agosto", "Septiembre", "Octubre", "Noviembre", "Diciembre"},
  {"Janvier", "Fevrier", "Mars", "Avril", "Mai", "Juin", "Juillet", "Aout", "Septembre", "Octobre", "Novembre", "Decembre"},
  {"Januar", "Februar", "Maerz", "April", "Mai", "Juni", "Juli", "August", "September", "Oktober", "November", "Dezember"},
  {"Gennaio", "Febbraio", "Marzo", "Aprile", "Maggio", "Giugno", "Luglio", "Agosto", "Settembre", "Ottobre", "Novembre", "Dicembre"}};
static const char monthShort[kRussian][12][ShortSlot] PROGMEM = {
  {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"},
  {"Jan", "Fev", "Mar", "Abr", "Mai", "Jun", "Jul", "Ago", "Set", "Out", "Nov", "Dez"},
  {"Ene", "Feb", "Mar", "Abr", "May", "Jun", "Jul", "Ago", "Sep", "Oct", "Nov", "Dic"},
  {"Janv", "Fevr", "Mars", "Avr", "Mai", "Juin", "Juil", "Aout", "Sept", "Oct", "Nov", "Dec"},
  {"Jan", "Feb", "Mar", "Apr", "Mai", "Jun", "Jul", "Aug", "Sep", "Okt", "Nov", "Dez"},
  {"Gen", "Feb", "Mar", "Apr", "Mag", "Giu", "Lug", "Ago", "Set", "Ott", "Nov", "Dic"}};
static const char dayNames[kRussian][7][DaySlot] PROGMEM = {
  {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"},
  {"Domingo", "Segunda-feira", "Terca-feira", "Quarta-feira", "Quinta-feira", "Sexta-feira", "Sabado"},
  {"Domingo", "Lunes", "Martes", "Miercoles", "Jueves", "Viernes", "Sabado"},
  {"Dimanche", "Lundi", "Mardi", "Mercredi", "Jeudi", "Vendredi", "Samedi"},
  {"Sonntag", "Montag", "Dienstag", "Mittwoch", "Donnerstag", "Freitag", "Samstag"},
  {"Domenica", "Lunedi", "Martedi", "Mercoledi", "Giovedi", "Venerdi", "Sabato"}};
static const char dayShort[kRussian][7][ShortSlot] PROGMEM = {
  {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"},
  {"Dom", "Seg", "Ter", "Qua", "Qui", "Sex", "Sab"},
  {"Dom", "Lun", "Mar", "Mie", "Jue", "Vie", "Sab"},
  {"Dim", "Lun", "Mar", "Mer", "Jeu", "Ven", "Sam"},
  {"Son", "Mon", "Die", "Mit", "Don", "Fre", "Sam"},
  {"Dom", "Lun", "Mar", "Mer", "Gio", "Ven", "Sab"}};
// The name held in a flash slot of `width` bytes.
static std::string localName(const char* slot, size_t width) {
  char b[DaySlot];
  memcpy_P(b, slot, width);
  b[width - 1] = 0;
  return std::string(b);
}
// The text of a layer in `language`: its translation, else the English text (`content`).
// A reference into the theme, so a re-expansion copies nothing.
const std::string& layerText(const Theme& theme, const Layer& l, uint8_t language) {
  if (language)
    for (size_t i = 0; i < l.translationCount; ++i) {
      const LocalizedText& item = theme.translations[l.firstTranslation + i];
      if (item.language == language) return item.text;
    }
  return l.content;
}
// How many ISO weeks `year` has: 53 when it ends on a Thursday, or when the
// year before ends on a Wednesday (a leap year that starts on a Thursday).
static int isoWeeks(int year) {
  // Weekday of 31 December, 0 = Sunday.
  auto lastDay = [](int y) { return (y + y / 4 - y / 100 + y / 400) % 7; };
  return lastDay(year) == 4 || lastDay(year - 1) == 3 ? 53 : 52;
}
// The ISO 8601 week number (1-53) of `t`, or -1 when its day fields are out
// of range. Weeks start on Monday and week 1 holds the year's first Thursday,
// so early January can belong to the previous year's last week and late
// December to the next year's week 1.
static int isoWeek(const tm& t) {
  if (t.tm_yday < 0 || t.tm_yday > 365 || t.tm_wday < 0 || t.tm_wday > 6) return -1;
  const int year = t.tm_year + 1900, monday = (t.tm_wday + 6) % 7;
  const int week = (t.tm_yday - monday + 10) / 7;
  if (week < 1) return isoWeeks(year - 1);
  return week > isoWeeks(year) ? 1 : week;
}
// Rounds a plain decimal number written as text to `places` decimals, half
// away from zero. It works on the digits, so the result is what the text
// says (1.15 -> 1.2) and not what the nearest double says (1.1499... -> 1.1).
// Returns false and leaves `out` alone for anything else: words, "--", and
// numbers with an exponent, which ArduinoJson writes only below 1e-5 or from
// 1e9 up.
static const size_t kRoundDigits = 34;   // 31 characters of a fetched value and 3 places
static bool roundDecimal(const std::string& value, int places, std::string& out) {
  const char* begin = value.c_str();
  const char* end = begin + value.size();
  while (begin != end && asciiSpace(*begin)) ++begin;
  while (begin != end && asciiSpace(end[-1])) --end;
  if (begin == end || !decimalSyntax(begin, end) || std::find_if(begin, end, [](char c) { return c == 'e' || c == 'E'; }) != end) return false;
  const bool negative = *begin == '-';
  if (*begin == '+' || *begin == '-') ++begin;
  const char* point = std::find(begin, end, '.');
  const char* fraction = point == end ? end : point + 1;
  const size_t fractionSize = static_cast<size_t>(end - fraction), kept = static_cast<size_t>(places);
  // The integer digits, then exactly `places` fraction digits, in a buffer on
  // the stack (no allocation for it). A fetched value has at most 31
  // characters, so 31 digits and 3 places is the most there is; a longer text
  // (never fetched) is shown as it is.
  char digits[kRoundDigits];
  size_t size = static_cast<size_t>(point - begin);
  if (size + kept > sizeof(digits)) return false;
  std::copy(begin, point, digits);
  for (size_t i = 0; i < kept; ++i) digits[size++] = i < fractionSize ? fraction[i] : '0';
  // A carry out of the first digit becomes a leading "1" (`carry`). The
  // result is written with push-back only (no string erase or insert, whose
  // error messages cost static RAM on the ESP8266): `skip` leading zeros are
  // left out, and `pad` zeros are added, so one digit stands before the point.
  bool carry = false;
  if (kept < fractionSize && fraction[kept] >= '5') {
    size_t i = size;
    while (i > 0 && digits[i - 1] == '9') digits[--i] = '0';
    if (i == 0) carry = true;
    else ++digits[i - 1];
  }
  size_t skip = 0, pad = 0;
  if (!carry) {
    while (size - skip > kept + 1 && digits[skip] == '0') ++skip;
    if (size < kept + 1) pad = kept + 1 - size;
  }
  bool nonZero = carry;
  for (size_t k = skip; k < size && !nonZero; ++k) nonZero = digits[k] != '0';
  const size_t lead = carry ? 1 : 0, total = lead + pad + size - skip;
  out = negative && nonZero ? "-" : "";
  for (size_t k = 0; k < total; ++k) {
    if (k == total - kept) out += '.';
    out += k < lead ? '1' : k < lead + pad ? '0' : digits[skip + k - lead - pad];
  }
  return true;
}
// The `decimals` of the field that a "<source>.<field>" key names, or -1.
// `data` is null when the caller has no data block.
static int fieldDecimals(const std::vector<ThemeDataSource>* data, const std::string& key) {
  const size_t dot = key.find('.');
  if (!data || dot == std::string::npos) return -1;
  for (const auto& source : *data) {
    if (key.compare(0, dot, source.id) != 0) continue;
    for (const auto& field : source.fields) if (key.compare(dot + 1, std::string::npos, field.id) == 0) return field.decimals;
  }
  return -1;
}
static std::string expandTextWith(const std::string& value, const tm* t, const std::vector<ThemeValue>& values, const std::vector<ThemeDataSource>* data, const std::vector<ThemeValue>& device, uint8_t language, const ThemeFont* font = nullptr);
// Substitutes every {token} in a validated text template: clock/date tokens
// first (only when `t` is non-null and the field is in range), then a
// matching fetched value, and "--" if neither resolves -- the same fallback
// an unsynchronized clock or a field that has never been fetched produces.
std::string expandText(const std::string& value, const tm* t, const std::vector<ThemeValue>& values) {
  static const std::vector<ThemeValue> noDevice;
  return expandText(value, t, values, noDevice, 0);
}
std::string expandText(const std::string& value, const tm* t, const std::vector<ThemeValue>& values, const std::vector<ThemeValue>& device) {
  return expandText(value, t, values, device, 0);
}
std::string expandText(const std::string& value, const tm* t, const std::vector<ThemeValue>& values, uint8_t language) {
  static const std::vector<ThemeValue> noDevice;
  return expandText(value, t, values, noDevice, language);
}
std::string expandText(const std::string& value, const tm* t, const std::vector<ThemeValue>& values, const std::vector<ThemeValue>& device, uint8_t language) {
  return expandTextWith(value, t, values, nullptr, device, language);
}
// `data` is the theme's data block: a field's "decimals" rounds its text.
std::string expandText(const std::string& value, const tm* t, const std::vector<ThemeValue>& values, const std::vector<ThemeDataSource>& data) {
  static const std::vector<ThemeValue> noDevice;
  return expandText(value, t, values, data, noDevice, 0);
}
std::string expandText(const std::string& value, const tm* t, const std::vector<ThemeValue>& values, const std::vector<ThemeDataSource>& data, const std::vector<ThemeValue>& device) {
  return expandText(value, t, values, data, device, 0);
}
// `device` holds the firmware's values keyed "device.<name>"; a name it does
// not provide stays "--". Validation only lets a spec 2 theme use them.
// `language` is the index of Languages.h whose month and weekday names {MON},
// {MONTH}, {WD} and {WEEKDAY} use.
std::string expandText(const std::string& value, const tm* t, const std::vector<ThemeValue>& values, const std::vector<ThemeDataSource>& data, const std::vector<ThemeValue>& device, uint8_t language) {
  return expandTextWith(value, t, values, &data, device, language);
}
static std::string expandTextWith(const std::string& value, const tm* t, const std::vector<ThemeValue>& values, const std::vector<ThemeDataSource>* data, const std::vector<ThemeValue>& device, uint8_t language, const ThemeFont* font) {
  const bool ru = language == kRussian;
  if (language >= kRussian) language = 0;  // ASCII fallback table
  // No "{": nothing to look up, so the text is the value. A copy holds exactly its length (one allocation
  // of length + 1 bytes over 15 characters), where a string built one character at a time grows 15, 30, 60, ...
  if (value.find('{') == std::string::npos) return value;
  std::string out;
  for (size_t i = 0; i < value.size();) {
    if (value[i] != '{') {
      out += value[i++];
      continue;
    }
    size_t end = value.find('}', i);
    if (end == std::string::npos) {
      out += value.substr(i);
      break;
    }
    std::string key = value.substr(i + 1, end - i - 1), v = "--";
    if (t) {
      char b[16];
      int n = -1;
      if (key == "HH") n = t->tm_hour;
      else if (key == "hh") n = t->tm_hour % 12 ? t->tm_hour % 12 : 12;
      else if (key == "MM") n = t->tm_min;
      else if (key == "SS") n = t->tm_sec;
      else if (key == "DD") n = t->tm_mday;
      else if (key == "YYYY") n = t->tm_year + 1900;
      else if (key == "MO" && t->tm_mon >= 0 && t->tm_mon < 12) n = t->tm_mon + 1;
      else if (key == "WW") n = isoWeek(*t);
      // Two digits of the year; a year below 0 stays "--" (its remainder could be 0).
      else if (key == "YY" && t->tm_year >= -1900) n = (t->tm_year + 1900) % 100;
      if (n >= 0) {
        snprintf(b, sizeof(b), key == "YYYY" ? "%04d" : "%02d", n);
        v = b;
      } else if (key == "H" && t->tm_hour >= 0 && t->tm_hour < 24) {
        snprintf(b, sizeof(b), "%d", t->tm_hour);
        v = b;
      } else if (key == "AMPM" && t->tm_hour >= 0 && t->tm_hour < 24) {
        v = t->tm_hour < 12 ? "AM" : "PM";
      } else if ((key == "MON" || key == "MONTH") && t->tm_mon >= 0 && t->tm_mon < 12) {
        // Full month names take the genitive when the same template includes a day number.
        const int m = t->tm_mon;
        const bool abbreviated = key == "MON";
        if (!ru || !russianName(font, m + (!abbreviated && value.find("{DD}") != std::string::npos
                                           ? ruDateMonths : ruMonths), v, abbreviated))
          v = key == "MON" ? localName(monthShort[language][t->tm_mon], ShortSlot) : localName(monthNames[language][t->tm_mon], MonthSlot);
      } else if ((key == "WD" || key == "WEEKDAY") && t->tm_wday >= 0 && t->tm_wday < 7) {
        if (!ru || !russianName(font, (key == "WD" ? ruWD : ruWeekdays) + t->tm_wday, v))
          v = key == "WD" ? localName(dayShort[language][t->tm_wday], ShortSlot) : localName(dayNames[language][t->tm_wday], DaySlot);
      }
    }
    // External bytes must never be treated as private glyph slots.
    const bool external = v == "--";
    if (external) for (const auto& item : values) if (item.key == key) {
      v = item.value;
      const int places = fieldDecimals(data, key);
      if (places >= 0) roundDecimal(item.value, places, v);
      break;
    }
    if (v == "--") for (const auto& item : device) if (item.key == key) {
      v = item.value;
      break;
    }
    if (external && font && font->sparse)
      for (char& c : v) if (static_cast<uint8_t>(c) >= ThemeFont::FirstSparse) c = char(font->fallback);
    out += v;
    i = end + 1;
  }
  return out;
}
// Maps a layer's logical `source` (its `content`) to the compiled .sti path inside the
// package: an image is exactly "<source>.sti", an animation frame is
// "<source>/<3-digit frame>.png.sti" -- the same convention theme_pack.py
// uses when building the container, so the two never drift apart.
std::string assetPath(const Layer& l, uint16_t frame) {
  if (l.type == LayerType::Image) return l.content + ".sti";
  char b[24];
  snprintf(b, sizeof(b), "/%03u.png.sti", frame);
  return l.content + b;
}
// The one place a bound size is narrowed to the byte a ResolvedLayer keeps. A bound
// size is never above 240 as resolveNumericBinding() leaves it, so this saturates at
// 0 and 255 only as a guard, and never wraps. A Layer's own sizes are bytes already
// and are assigned as they are.
static uint8_t narrowToByte(int value) {
  return value < 0 ? 0 : value > 255 ? 255 : static_cast<uint8_t>(value);
}
// Recomputes one layer's ResolvedLayer from scratch: start from the static
// manifest values, then let each binding whose source currently has a valid
// finite value override its one property. A binding whose source is missing
// or non-finite is simply skipped (`continue`), which is exactly what leaves
// the static fallback in effect -- there is no separate "use default" branch.
void Engine::resolveLayer(size_t index) {
  const Layer& layer = theme_.layers[index];
  ResolvedLayer resolved;
  resolved.x = layer.x;
  resolved.y = layer.y;
  resolved.width = layer.width;
  resolved.height = layer.height;
  resolved.x2 = layer.x2;
  resolved.y2 = layer.y2;
  resolved.radius = layer.radius;
  resolved.cornerRadius = layer.cornerRadius;
  resolved.size = layer.size;
  resolved.strokeWidth = layer.strokeWidth;
  resolved.scrollWidth = layer.scroll.width;
  resolved.scrollSpeed = layer.scroll.speed;
  resolved.color = layer.color;
  resolved.fill = layer.fill;
  resolved.stroke = layer.stroke;
  // A frame-bound animation shows frame 0 (group 0) until its value is there.
  // Without `group` it does not play (update() skips the clock for it).
  uint16_t frame = 0;
  for (const auto& binding : layer.bindings) {
    double value = 0;
    if (binding.builtin == BuiltIn::None || binding.builtin == BuiltIn::Device) {
      const auto& pool = binding.builtin == BuiltIn::Device ? device_ : values_;
      const std::string* source = nullptr;
      for (const auto& item : pool) if (item.key == binding.source) {
        source = &item.value;
        break;
      }
      if (!source || !parseFiniteNumber(*source, value)) continue;
    } else {
      // time.*: until the clock is set there is no value, so the static one stays.
      if (!hadTime_) continue;
      value = timeValue(binding.builtin, lastTime_);
    }
    if (binding.property == BoundProperty::Frame) {
      frame = binding.stepped ? resolveColorBinding(binding.colors, value)
                              : resolveNumericBinding(binding.numeric, value, 0,
                                                      // With `group` the number counts groups, so the last one ends it.
                                                      layer.group ? layer.frames / layer.group - 1 : layer.frames - 1);
      continue;
    }
    if (binding.color) {
      const uint16_t color = resolveColorBinding(binding.colors, value);
      if (binding.property == BoundProperty::Color) resolved.color = color;
      else if (binding.property == BoundProperty::Fill) resolved.fill = color;
      else if (binding.property == BoundProperty::Stroke) resolved.stroke = color;
      continue;
    }
    int lo = 0, hi = 0;
    if (!propertyRange(binding.property, lo, hi)) continue;
    const int number = resolveNumericBinding(binding.numeric, value, lo, hi);
    switch (binding.property) {
      case BoundProperty::X: resolved.x = number; break;
      case BoundProperty::Y: resolved.y = number; break;
      case BoundProperty::Width: resolved.width = narrowToByte(number); break;
      case BoundProperty::Height: resolved.height = narrowToByte(number); break;
      case BoundProperty::Radius: resolved.radius = narrowToByte(number); break;
      case BoundProperty::CornerRadius: resolved.cornerRadius = narrowToByte(number); break;
      case BoundProperty::X2: resolved.x2 = number; break;
      case BoundProperty::Y2: resolved.y2 = number; break;
      case BoundProperty::Size: resolved.size = narrowToByte(number); break;
      case BoundProperty::StrokeWidth: resolved.strokeWidth = narrowToByte(number); break;
      case BoundProperty::ScrollWidth: resolved.scrollWidth = narrowToByte(number); break;
      case BoundProperty::ScrollSpeed: resolved.scrollSpeed = narrowToByte(number); break;
      case BoundProperty::Angle: resolved.x2 = number; break;
      case BoundProperty::Sweep: resolved.y2 = number; break;
      default: break;
    }
  }
  // The mandatory cornerRadius clamp: applied after bindings resolve width,
  // height, and cornerRadius, so a rectangle that shrinks (via a bound
  // dimension) never draws rounding outside its own resolved bounds.
  if (layer.type == LayerType::Shape && layer.shape == Shape::Rectangle)
    resolved.cornerRadius = std::min<int>(resolved.cornerRadius,
      std::max(0, std::min(resolved.width, resolved.height) / 2));
  // `show`: every rule of this layer must hold (see ShowRule).
  for (const auto& rule : theme_.show) {
    if (rule.layer != index || !resolved.visible) continue;
    double number = 0;
    if (rule.builtin != BuiltIn::None) {
      // time.*: until the clock is set there is no value.
      if (!hadTime_) {
        resolved.visible = rule.missing;
        continue;
      }
      number = timeValue(rule.builtin, lastTime_);
      if (rule.every) number = int32_t(number) % rule.every;   // whole numbers, no libm
    } else {
      const std::string* source = nullptr;
      for (const auto& item : values_) if (isShowKey(item.key, theme_.data[rule.source], rule.field)) {
        source = &item.value;
        break;
      }
      if (!source || !parseFiniteNumber(*source, number)) {
        resolved.visible = rule.missing;
        continue;
      }
    }
    // Compared as a float, the precision the bounds are kept in: a bound of
    // 9.49 holds for the value 9.49 whatever it rounds to.
    const float value = static_cast<float>(number);
    resolved.visible = false;
    for (size_t r = 0; r < rule.count; ++r)
      if (value >= rule.low[r] && value <= rule.high[r]) resolved.visible = true;
  }
  states_[index].resolved = resolved;
  if (layer.frameBound) {
    LayerState& state = states_[index];
    if (!layer.group) {
      state.frame = frame;
    } else if (state.frame / layer.group != frame) {
      // A different group: start it from its first frame. update() restarts
      // the frame clock (it knows the time).
      state.frame = frame * layer.group;
      state.finished = false;
    }
  }
}
// True once `now` is strictly past `deadline`; wrap-safe across millis() rollover.
static bool scrollDeadlinePassed(uint32_t now, uint32_t deadline) {
  return int32_t(now - deadline) > 0;
}
// Restarts a text layer's scroll at its initial position and pause, per the
// spec's "changing the expanded text, or a binding that affects size/
// scroll geometry, resets the scroll" rule (Engine::update decides when to
// call this; this function only applies the reset itself).
static void resetScroll(ScrollState& s, const Layer& l, uint32_t now) {
  s.scrollOffset = 0;
  s.scrollPhase = 0;
  s.scrollDirection = -1;
  s.scrollLastMs = now;
  s.scrollPauseUntil = now + l.scroll.pauseMs;
}
// Advances loop/bounce scroll state to `now`, resolving however many pause/leg
// boundaries fall within the elapsed interval without iterating per pixel.
//
// One "leg" is a single pass across `target` pixels: the full loop cycle
// (text width + gap) in loop mode, or one direction of travel (text width -
// viewport width) in bounce mode. Position within a leg is tracked in
// "ticks", milli-pixels (1000 ticks = 1 px), so that elapsed_ms * speed_px_per_s
// accumulates exact whole-pixel steps with the leftover fractional part kept
// in `scrollPhase` -- the same accumulator technique frame animation already
// uses in Engine::update. Carrying that leftover across leg boundaries (rather
// than resetting it to 0 each leg) is what keeps a non-integer travel
// duration (e.g. speed=7 px/s) from drifting: see the "fractional" scroll
// timing test in test_engine.cpp for a case that would otherwise mis-round.
//
// The loop below resolves one leg boundary per iteration instead of one pixel
// per iteration, so a single call can jump forward by many laps (e.g. after a
// long gap between update() calls, or a millis() wraparound) in O(laps), not
// O(pixels).
static void advanceScroll(const Layer& l, const ResolvedLayer& resolved, ScrollState& s, uint32_t now, int textWidth) {
  const int viewportWidth = resolved.scrollWidth;
  const int speed = resolved.scrollSpeed;
  const bool loop = l.scroll.mode == ScrollMode::Loop;
  const int target = loop ? (textWidth + l.scroll.gap) : (textWidth - viewportWidth);
  if (textWidth <= viewportWidth || target <= 0 || speed <= 0) return;
  for (;;) {
    if (!scrollDeadlinePassed(now, s.scrollPauseUntil)) return;
    // While still within the pause that follows a completed leg, `scrollLastMs`
    // has not advanced past `scrollPauseUntil` yet; once the pause has ended,
    // elapsed time is measured from the later of the two.
    const uint32_t base = scrollDeadlinePassed(s.scrollLastMs, s.scrollPauseUntil) ? s.scrollLastMs : s.scrollPauseUntil;
    const uint32_t elapsed = now - base;
    const uint64_t ticksAvailable = uint64_t(elapsed) * speed + s.scrollPhase;
    // In bounce mode, `scrollOffset` itself measures distance from the near
    // edge on the way out (direction -1) but distance *remaining* to the near
    // edge on the way back (direction +1), so progress into the current leg
    // is `target - scrollOffset` on the return trip.
    const int legProgress = loop ? s.scrollOffset : (s.scrollDirection < 0 ? s.scrollOffset : target - s.scrollOffset);
    const uint64_t neededTicks = uint64_t(target - legProgress) * 1000;
    if (ticksAvailable < neededTicks) {
      // This call's elapsed time does not finish the current leg: apply a
      // partial step and stop.
      const uint64_t newProgressTicks = uint64_t(legProgress) * 1000 + ticksAvailable;
      const int newProgressPixels = int(newProgressTicks / 1000);
      s.scrollPhase = uint32_t(newProgressTicks % 1000);
      s.scrollOffset = loop ? newProgressPixels : (s.scrollDirection < 0 ? newProgressPixels : target - newProgressPixels);
      s.scrollLastMs = now;
      return;
    }
    // The leg completes before `now`; find the exact millisecond it did, so the
    // leftover sub-pixel remainder and the next pause carry no rounding drift.
    const uint64_t remainingTicks = neededTicks - s.scrollPhase;
    const uint64_t msNeeded = (remainingTicks + uint64_t(speed) - 1) / speed;
    const uint32_t completion = base + uint32_t(msNeeded);
    const uint64_t leftover = msNeeded * speed + s.scrollPhase - neededTicks;
    s.scrollPhase = uint32_t(leftover);
    s.scrollLastMs = completion;
    s.scrollPauseUntil = completion + l.scroll.pauseMs;
    // Loop always wraps back to 0 (the same conveyor repeats); bounce clamps
    // at whichever edge it just reached and reverses for the next leg. The
    // loop then re-checks the new scrollPauseUntil against `now`, so a jump
    // spanning several legs keeps resolving one leg at a time above.
    if (loop) {
      s.scrollOffset = 0;
    } else if (s.scrollDirection < 0) {
      s.scrollOffset = target;
      s.scrollDirection = 1;
    } else {
      s.scrollOffset = 0;
      s.scrollDirection = -1;
    }
  }
}
// Used by Engine::update to decide whether a binding change actually needs a
// repaint. Deliberately excludes scrollSpeed: a speed-only change alone does
// not move any pixel by itself (see the scroll reset trigger below, which
// checks it separately for the unrelated "restart scrolling" decision).
static bool sameGeometry(const ResolvedLayer& a, const ResolvedLayer& b) {
  return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height &&
    a.x2 == b.x2 && a.y2 == b.y2 && a.radius == b.radius &&
    a.cornerRadius == b.cornerRadius && a.size == b.size &&
    a.strokeWidth == b.strokeWidth && a.scrollWidth == b.scrollWidth && a.visible == b.visible;
}
static bool sameColors(const ResolvedLayer& a, const ResolvedLayer& b) {
  return a.color == b.color && a.fill == b.fill && a.stroke == b.stroke;
}
// The built-in bitmap font's cell width scales with `size`: each glyph is
// drawn in a 5-of-6-pixel-wide cell (the 6th pixel is inter-character
// spacing), sized in eighths of `size` so the whole font scales uniformly.
// A package font's text is as wide as its glyphs' advances.
static int textPixelWidth(const Theme& theme, const Layer& l, int size, const std::string& text) {
  if (!l.font) return static_cast<int>(text.size()) * ((size * 6 + 7) / 8);
  int width = 0;
  for (unsigned char c : text) width += theme.fonts[l.font - 1].advance(c);
  return width;
}
// ---- Rotation shapes (spec 2, #31) ----
// Angles are kept in sixteenths of a degree, 0 at 12 o'clock, growing
// clockwise. There is no sine table and no floating point: sin comes from
// Bhaskara I's rational approximation (error under 0.002) and a pixel's angle
// from a quadratic arctangent (error under 0.2 degrees), which keeps both
// within about a pixel at the edge of the canvas.
constexpr int Turn16 = 5760;
static int wrap16(int a) {
  a %= Turn16;
  return a < 0 ? a + Turn16 : a;
}
// sin(a / 16 degrees) in Q14. 10368000 is 40500 * 256, the approximation's
// denominator for angles in sixteenths.
static int sinQ14(int a) {
  a = wrap16(a);
  const bool negative = a >= Turn16 / 2;
  if (negative) a -= Turn16 / 2;
  const int64_t k = int64_t(a) * (Turn16 / 2 - a), den = 10368000 - k;
  const int v = int((4 * k * 16384 + den / 2) / den);
  return negative ? -v : v;
}
// Unit vector of a clockwise-from-12-o'clock angle in screen coordinates.
static void direction(int a, int& dx, int& dy) {
  dx = sinQ14(a);
  dy = -sinQ14(a + Turn16 / 4);
}
static int roundQ14(int v) {
  return v >= 0 ? (v + 8192) >> 14 : -((8192 - v) >> 14);
}
// atan(a / b) in sixteenths of a degree for 0 <= a <= b, b > 0.
static int arctan16(int a, int b) {
  const int r = a * 1024 / b;
  return (r * (737280 + 250 * (1024 - r))) >> 20;
}
// The angle of the pixel (dx, dy) from a center, same convention as above.
static int pixelAngle16(int dx, int dy) {
  const int u = abs(dx), v = abs(dy);
  if (!u && !v) return 0;
  const int base = u <= v ? arctan16(u, v) : Turn16 / 4 - arctan16(v, u);
  if (dx >= 0) return dy <= 0 ? base : Turn16 / 2 - base;
  return dy > 0 ? Turn16 / 2 + base : Turn16 - base;
}
struct Segment {
  int x0, y0, x1, y1;
};
// A hand runs from `tail` behind the pivot to `length` in front of it. The
// renderer and bounds() both come here, so the box always holds the ink.
static Segment handSegment(const Layer& l, const ResolvedLayer& r) {
  int dx, dy;
  direction(r.x2 * 16, dx, dy);
  return Segment{r.x - roundQ14(dx * l.cornerRadius), r.y - roundQ14(dy * l.cornerRadius),
    r.x + roundQ14(dx * l.radius), r.y + roundQ14(dy * l.radius)};
}
// Tick `k` of `count`: a radial segment from radius - length to radius.
static Segment tickSegment(const Layer& l, const ResolvedLayer& r, int k) {
  int dx, dy;
  direction((k * Turn16 + l.x2 / 2) / l.x2, dx, dy);
  const int inner = std::max(0, r.radius - l.y2);
  return Segment{r.x + roundQ14(dx * inner), r.y + roundQ14(dy * inner),
    r.x + roundQ14(dx * r.radius), r.y + roundQ14(dy * r.radius)};
}
static bool rotationShape(Shape shape) {
  return shape == Shape::Arc || shape == Shape::Hand || shape == Shape::Ticks;
}
// An arc's start in [0, Turn16) and its sweep, always clockwise from there
// (a negative sweep is the same arc started at its far end).
static void arcRange(const ResolvedLayer& r, int& start, int& sweep) {
  start = r.x2 * 16;
  sweep = r.y2 * 16;
  if (sweep < 0) {
    start += sweep;
    sweep = -sweep;
  }
  start = wrap16(start);
}
// An arc's two edges as unit vectors, so a pixel is tested against the wedge
// with two cross products and no division. Up to half a turn the pixel must be
// clockwise of the start edge and counter-clockwise of the end edge; past half
// a turn it must not be in the gap between the end edge and the start edge.
struct ArcWedge {
  int sx, sy, ex, ey;
  bool full, reflex;
};
static ArcWedge arcWedge(const ResolvedLayer& r) {
  int start, sweep;
  arcRange(r, start, sweep);
  ArcWedge w{};
  direction(start, w.sx, w.sy);
  direction(start + sweep, w.ex, w.ey);
  w.full = sweep >= Turn16;
  w.reflex = sweep > Turn16 / 2;
  return w;
}
static bool inWedge(const ArcWedge& w, int dx, int dy) {
  if (w.full) return true;
  const int fromStart = w.sx * dy - w.sy * dx, toEnd = dx * w.ey - dy * w.ex;
  if (!w.reflex) return fromStart >= 0 && toEnd >= 0;
  return !(toEnd < 0 && fromStart < 0);
}
// The box of an arc: its ends (inner and outer), the compass points inside
// its sweep and, in the pad, the approximations' error. Only this box turns
// dirty when the sweep changes.
static Rect arcBounds(const ResolvedLayer& r) {
  if (r.radius <= 0 || r.y2 == 0) return Rect(r.x, r.y, 0, 0);
  int start, sweep;
  arcRange(r, start, sweep);
  int x0 = r.x - r.radius, x1 = r.x + r.radius, y0 = r.y - r.radius, y1 = r.y + r.radius;
  if (sweep < Turn16) {
    x0 = x1 = r.x;
    y0 = y1 = r.y;
    const int inner = std::max(0, r.radius - r.strokeWidth);
    auto grow = [&](int radius, int angle) {
      int dx, dy;
      direction(angle, dx, dy);
      const int x = r.x + roundQ14(dx * radius), y = r.y + roundQ14(dy * radius);
      x0 = std::min(x0, x);
      x1 = std::max(x1, x);
      y0 = std::min(y0, y);
      y1 = std::max(y1, y);
    };
    for (int angle : {start, start + sweep}) {
      grow(r.radius, angle);
      grow(inner, angle);
    }
    for (int compass = 0; compass < 4; ++compass)
      if (wrap16(compass * (Turn16 / 4) - start) <= sweep) grow(r.radius, compass * (Turn16 / 4));
  }
  return Rect(x0 - 2, y0 - 2, x1 - x0 + 5, y1 - y0 + 5);
}
// The rectangle render() (and Engine::update's dirty-region union) treats as
// this layer's footprint. For scrolling text this is the fixed viewport, not
// the full (possibly much wider) expanded text -- render() maps viewport-
// local pixels back to a position in the text itself via scrollContentColumn.
static Rect bounds(const Theme& theme, const Layer& l, const ResolvedLayer& resolved, const std::string* text) {
  // A hidden layer (`show`) covers nothing, so it is neither drawn nor repainted.
  if (!resolved.visible) return Rect(resolved.x, resolved.y, 0, 0);
  if (l.type == LayerType::Text) {
    int w = l.scroll.enabled ? resolved.scrollWidth : textPixelWidth(theme, l, resolved.size, *text);
    return Rect(resolved.x - w * l.anchorX / 2, resolved.y - resolved.size * l.anchorY / 2, w, resolved.size);
  }
  if (l.type == LayerType::Shape && l.shape == Shape::Circle && resolved.radius == 0)
    return Rect(resolved.x, resolved.y, 0, 0);
  if (l.type == LayerType::Shape && l.shape == Shape::Circle)
    return Rect(resolved.x - resolved.radius, resolved.y - resolved.radius, 2 * resolved.radius + 1, 2 * resolved.radius + 1);
  if (l.type == LayerType::Shape && l.shape == Shape::Line) {
    int pad = (resolved.strokeWidth + 1) / 2;
    return Rect(std::min(resolved.x, resolved.x2) - pad, std::min(resolved.y, resolved.y2) - pad,
      abs(resolved.x - resolved.x2) + 2 * pad + 1, abs(resolved.y - resolved.y2) + 2 * pad + 1);
  }
  if (l.type == LayerType::Shape && l.shape == Shape::Arc) return arcBounds(resolved);
  if (l.type == LayerType::Shape && l.shape == Shape::Hand) {
    const Segment h = handSegment(l, resolved);
    const int pad = (resolved.strokeWidth + 1) / 2;
    return Rect(std::min(h.x0, h.x1) - pad, std::min(h.y0, h.y1) - pad,
      abs(h.x0 - h.x1) + 2 * pad + 1, abs(h.y0 - h.y1) + 2 * pad + 1);
  }
  if (l.type == LayerType::Shape && l.shape == Shape::Ticks) {
    if (resolved.radius <= 0) return Rect(resolved.x, resolved.y, 0, 0);
    const int reach = resolved.radius + (resolved.strokeWidth + 1) / 2 + 1;
    return Rect(resolved.x - reach, resolved.y - reach, 2 * reach + 1, 2 * reach + 1);
  }
  return Rect(resolved.x, resolved.y, resolved.width, resolved.height);
}
// Installs a new theme and resets all runtime state (scroll, animation,
// resolved geometry) from scratch. The next update() reports a full-canvas
// dirty rectangle, since every layer's previous on-screen footprint is gone.
void Engine::setTheme(Theme theme, uint32_t now) {
  theme_ = std::move(theme);
  states_.assign(theme_.layers.size(), LayerState{});
  // A text for each text layer and a schedule for each scrolling one, each list in blocks of exactly that many
  // (engineBytes() charges them). The old lists are freed first so the heap never holds both.
  texts_ = BlockList<std::string>();
  scrolls_ = BlockList<ScrollState>();
  size_t textLayers = 0, scrollingLayers = 0;
  for (const Layer& layer : theme_.layers) {
    if (layer.type != LayerType::Text) continue;
    ++textLayers;
    if (layer.scroll.enabled) ++scrollingLayers;
  }
  texts_.reserve(textLayers);
  scrolls_.reserve(scrollingLayers);
  // A slot for each picture layer, in one block of exactly that many (engineBytes()
  // charges it), all empty: the old ones are freed first so the heap never holds both.
  std::vector<AssetSlot>().swap(slots_);
  size_t pictures = 0;
  for (const Layer& layer : theme_.layers) if (layer.type == LayerType::Image || layer.type == LayerType::Animation) ++pictures;
  if (pictures) slots_.assign(pictures, AssetSlot{});
  pictures = 0;
  for (size_t i = 0; i < states_.size(); ++i) {
    states_[i].lastMs = now;
    const Layer& layer = theme_.layers[i];
    if (layer.type == LayerType::Image || layer.type == LayerType::Animation) states_[i].slot = static_cast<uint8_t>(pictures++);
    if (layer.type == LayerType::Text) {
      states_[i].textSlot = static_cast<uint8_t>(texts_.size());
      texts_.emplace_back();
      if (layer.scroll.enabled) {
        states_[i].scrollSlot = static_cast<uint8_t>(scrolls_.size());
        scrolls_.emplace_back();
      }
    }
    resolveLayer(i);
  }
  // The next update() is a full one: it expands every text from values_ whatever it was told. ThemeMode
  // relies on that for the reload of a released theme (the list stays, and nothing announces it again).
  full_ = true;
}
// The device language for {MON}, {WD} and the text of localized layers; the
// next update() re-expands every text layer when it changed.
void Engine::setLanguage(uint8_t language) {
  if (language >= kLanguageCount) language = 0;
  if (language == language_) return;
  language_ = language;
  languageChanged_ = true;
}
// Records the latest fetched values for the next update() to resolve
// bindings against. Reinstalling an identical set is a deliberate no-op
// (including for scroll's "reinstalling the same values must not restart the
// pause" rule) rather than a wasted resolve pass every call.
void Engine::setValues(std::vector<ThemeValue> values) {
  if (values_ == values) return;
  values_ = std::move(values);
  valuesChanged_ = true;
}
// Same as setValues(), for the firmware's `device.*` values.
void Engine::setDeviceValues(std::vector<ThemeValue> values) {
  if (device_ == values) return;
  device_ = std::move(values);
  valuesChanged_ = true;
}
// Merges a newly dirty region into the accumulated list, absorbing any
// existing rectangle it overlaps so update() never reports two overlapping
// regions (which would otherwise make render() redraw the overlap twice).
static void addDirty(std::vector<Rect>& dirty, Rect r) {
  r = intersect(r, Rect(0, 0, 240, 240));
  if (r.empty()) return;
  for (size_t i = 0; i < dirty.size();) {
    if (!intersect(r, dirty[i]).empty()) {
      r = unite(r, dirty[i]);
      dirty.erase(dirty.begin() + i);
      i = 0;
    } else ++i;
  }
  dirty.push_back(r);
}
// Advances every layer to `now`/`time` and returns the regions that actually
// need repainting. This is the engine's one time-stepping entry point:
// resolving bindings, expanding text, advancing animation frames, and
// scheduling scroll all happen here, each only when its own trigger fired, so
// a static theme with unchanged data produces zero display writes.
std::vector<Rect> Engine::update(uint32_t now, const tm* time) {
  std::vector<Rect> dirty;
  // A full second-granularity clock comparison, not just tm_sec, because a
  // caller can hand in noon-to-midnight or DST-boundary jumps between calls.
  const bool timeChanged = full_ || bool(time) != hadTime_ || (time &&
    (time->tm_sec != lastTime_.tm_sec || time->tm_min != lastTime_.tm_min ||
     time->tm_hour != lastTime_.tm_hour || time->tm_mday != lastTime_.tm_mday ||
     time->tm_mon != lastTime_.tm_mon || time->tm_year != lastTime_.tm_year || time->tm_wday != lastTime_.tm_wday));
  hadTime_ = bool(time);
  if (time) lastTime_ = *time;
  for (size_t i = 0; i < states_.size(); ++i) {
    auto& s = states_[i];
    const auto& l = theme_.layers[i];
    bool changed = full_;
    const ResolvedLayer previous = s.resolved;
    const uint16_t previousFrame = s.frame;
    // Re-resolve bindings only when fetched values actually changed; a
    // geometry or color change (but not a scrollSpeed-only change, see
    // sameGeometry's own comment) marks this layer dirty.
    // A layer bound to time.* also re-resolves when the clock moved; the
    // result only marks it dirty if a property really changed (a minute
    // binding does nothing on 59 of 60 seconds).
    if (valuesChanged_ || (timeChanged && l.timeBound)) {
      resolveLayer(i);
      changed = changed || !sameGeometry(previous, s.resolved) || !sameColors(previous, s.resolved) ||
        s.frame != previousFrame;
      // A new group starts playing now, with no half frame left over.
      if (l.group && s.frame != previousFrame) {
        s.lastMs = now;
        s.phase = 0;
      }
    }
    bool textChanged = false;
    if (l.type == LayerType::Text && (timeChanged || valuesChanged_ || languageChanged_)) {
      // Only spec 2 reads device.* values and follows the device language: a
      // spec 1 `device` data source with no fetched value shows "--", never
      // what the firmware supplies, and spec 1 names stay English. Only spec 2
      // rounds a field with `decimals`, which a spec 1 theme cannot have.
      // A text with no "{" reads neither the clock nor a value: it is built when the theme is installed (full_,
      // the first update) and when the language changes (a localized layer shows another text), and not again
      // every second.
      const std::string& source = theme_.spec >= 2 ? layerText(theme_, l, language_) : l.content;
      if (full_ || languageChanged_ || source.find('{') != std::string::npos) {
        std::string text = theme_.spec >= 2 ? expandTextWith(source, time, values_, &theme_.data, device_, language_, l.font ? &theme_.fonts[l.font - 1] : nullptr) : expandText(source, time, values_);
        std::string& shown = texts_[s.textSlot];
        if (text != shown) {
          shown = std::move(text);
          changed = true;
          textChanged = true;
        }
      }
    } else if (l.type == LayerType::Animation && !s.finished && (!l.frameBound || l.group)) {
      // Same milli-frame accumulator technique as scroll's ticks: elapsed_ms *
      // fps accumulates exact whole frames, with the remainder kept in
      // `phase` so a late update() jumps straight to the due frame instead of
      // replaying skipped ones.
      uint64_t ticks = uint64_t(uint32_t(now - s.lastMs)) * l.fps + s.phase;
      uint64_t step = ticks / 1000;
      s.phase = ticks % 1000;
      s.lastMs = now;
      // A grouped layer plays only inside its group (group 0 = all the frames).
      // `pauseFrames` is 0 for a grouped layer (the parser refuses `pause`
      // there), so the loop length below is the group, or frames + pause.
      const uint16_t count = l.group ? l.group : l.frames;
      const uint16_t first = l.group ? s.frame / l.group * l.group : 0;
      const uint16_t at = s.frame - first;
      uint16_t next = first + (l.loop ? (at + step) % (count + l.pauseFrames) : std::min<uint64_t>(at + step, count - 1u));
      if (!l.loop && next == first + count - 1) s.finished = true;
      if (next != s.frame) {
        s.frame = next;
        changed = true;
      }
    }
    if (l.type == LayerType::Text && l.scroll.enabled) {
      // Reset triggers on changed text or a binding affecting size/scroll
      // geometry (per docs/features/themes.md); anything else -- an unrelated
      // data value, a position/color binding, invalidate() -- must not
      // disturb an in-progress scroll.
      const bool scrollResetNeeded = textChanged || previous.size != s.resolved.size ||
        previous.scrollWidth != s.resolved.scrollWidth || previous.scrollSpeed != s.resolved.scrollSpeed;
      ScrollState& scroll = scrolls_[s.scrollSlot];
      if (scrollResetNeeded) {
        resetScroll(scroll, l, now);
        changed = true;
      } else {
        const int textWidth = textPixelWidth(theme_, l, s.resolved.size, texts_[s.textSlot]);
        const int previousOffset = scroll.scrollOffset;
        advanceScroll(l, s.resolved, scroll, now, textWidth);
        if (scroll.scrollOffset != previousOffset) changed = true;
      }
    }
    // The dirty region is the union of this layer's old and new footprint, so
    // moving/shrinking/hiding a layer also erases wherever it used to be.
    // An animation in its `pause` (frames past the last) covers nothing.
    Rect next = l.type == LayerType::Animation && s.frame >= l.frames ? Rect(s.resolved.x, s.resolved.y, 0, 0) : bounds(theme_, l, s.resolved, l.type == LayerType::Text ? &texts_[s.textSlot] : nullptr);
    // A rotation shape sweeps a thin diagonal: its old and new boxes are
    // repainted apart, since their union would also cover everything between.
    if (changed && !full_) {
      if (l.type == LayerType::Shape && rotationShape(l.shape)) {
        addDirty(dirty, s.bounds.rect());
        addDirty(dirty, next);
      } else addDirty(dirty, unite(s.bounds.rect(), next));
    }
    s.bounds = Box::from(next);
  }
  if (full_) {
    dirty.assign(1, Rect(0, 0, 240, 240));
    full_ = false;
  }
  valuesChanged_ = false;
  languageChanged_ = false;
  return dirty;
}
// The base class's blendRow(): row() in pieces of 16 pixels (48 bytes of
// buffer), blended over `pixels`.
bool Assets::blendRow(AssetHandle handle, int y, int x, int count, uint16_t* pixels) {
  uint16_t colors[16];
  uint8_t alpha[16];
  for (int done = 0; done < count; done += 16) {
    const int piece = std::min(16, count - done);
    if (!row(handle, y, x + done, piece, colors, alpha)) return false;
    for (int i = 0; i < piece; ++i) pixels[done + i] = blend(pixels[done + i], colors[i], alpha[i]);
  }
  return true;
}
bool Assets::blendRow(AssetHandle handle, AssetSlot&, int y, int x, int count, uint16_t* pixels) {
  return blendRow(handle, y, x, count, pixels);
}
// True if (x, y) falls within strokeWidth/2 of the segment (lx,ly)-(lx2,ly2),
// giving it round ends (a "capsule" shape): project the pixel onto the
// segment via the dot product, and if that projection falls before the start
// or past the end, test distance to the nearest endpoint instead of to the
// infinite line. All distances are compared squared (and doubled, `4 *`, to
// compare against strokeWidth rather than strokeWidth/2) to avoid a sqrt, and
// widened to int64_t since squaring a 240-range coordinate can exceed 32 bits.
static bool linePixel(int lx, int ly, int lx2, int ly2, int strokeWidth, int x, int y) {
  int64_t dx = lx2 - lx, dy = ly2 - ly, px = x - lx, py = y - ly;
  int64_t len = dx * dx + dy * dy, dot = px * dx + py * dy;
  int64_t sw = strokeWidth;
  if (dot <= 0 || len == 0) return 4 * (px * px + py * py) <= sw * sw;
  if (dot >= len) {
    px = x - lx2;
    py = y - ly2;
    return 4 * (px * px + py * py) <= sw * sw;
  }
  // Perpendicular distance from the line, via the cross product magnitude
  // divided by the segment length -- kept as cross^2 vs sw^2*len to stay in
  // integer arithmetic (no division, no sqrt).
  int64_t cross = px * dy - py * dx;
  return 4 * cross * cross <= sw * sw * len;
}
// Classifies a pixel against a rounded rectangle's outer outline (fill) and the
// outer-minus-inner ring (stroke), where the inner radius is max(0,radius-strokeWidth).
//
// A pixel outside all four corner quadrants (i.e. in the straight top/bottom/
// left/right bands) uses the same fast distance-to-edge test as the
// radius==0 case, since rounding only ever affects the corners. Only a pixel
// inside a corner quadrant needs the squared-distance circle test, against a
// center placed `radius` pixels in from that corner -- the outer and inner
// arcs share that same center, just at radius and radius-strokeWidth, so one
// distance computation classifies both.
static void roundedRectHit(int x, int y, int rx, int ry, int rw, int rh, int radius, int strokeWidth,
                            bool& inside, bool& edge) {
  if (radius <= 0) {
    inside = true;
    edge = x - rx < strokeWidth || rx + rw - x <= strokeWidth || y - ry < strokeWidth || ry + rh - y <= strokeWidth;
    return;
  }
  const bool left = x < rx + radius, right = x >= rx + rw - radius;
  const bool top = y < ry + radius, bottom = y >= ry + rh - radius;
  if (!((left || right) && (top || bottom))) {
    inside = true;
    edge = x - rx < strokeWidth || rx + rw - x <= strokeWidth || y - ry < strokeWidth || ry + rh - y <= strokeWidth;
    return;
  }
  const int64_t cx = left ? rx + radius : rx + rw - radius - 1;
  const int64_t cy = top ? ry + radius : ry + rh - radius - 1;
  const int64_t ddx = x - cx, ddy = y - cy;
  const int64_t dist = ddx * ddx + ddy * ddy;
  inside = dist <= int64_t(radius) * radius;
  const int inner = std::max(0, radius - strokeWidth);
  edge = inside && (inner == 0 || dist > int64_t(inner) * inner);
}
// Maps a scrolling text layer's viewport-local x to its position within the
// full expanded text, or returns false when that position falls in the gap
// (loop mode) between repeated copies.
static bool scrollContentColumn(const Layer& l, int scrollOffset, int textWidth, int local, int& contentX) {
  if (!l.scroll.enabled) {
    contentX = local;
    return true;
  }
  if (l.scroll.mode == ScrollMode::Loop) {
    const int cycle = textWidth + l.scroll.gap;
    if (cycle <= 0) return false;
    contentX = (local + scrollOffset) % cycle;
    return contentX < textWidth;
  }
  contentX = local + scrollOffset;
  return contentX < textWidth;
}
// The x of the first column of a text layer's text. For a text that does not scroll it is where
// the text's Rect began (bounds()): the layer's x less its anchor's share of the text's width.
// It is worked out from those and not read from the stored box, because the box of a text wider
// than 16 bits is cut (Box) and its left edge is then not where the text begins. A scrolling
// text's box is its viewport, which is small and kept as it is.
static int textOriginX(const Layer& l, const LayerState& s, int textWidth) {
  return l.scroll.enabled ? s.bounds.x : s.resolved.x - textWidth * l.anchorX / 2;
}
// Draws the part `r` (one row) of a text layer in a package font into
// `pixels`, which starts at r.x. Every glyph's ink lies within its advance
// (the package check makes sure), so walking the advances from the left
// finds the one glyph under each pixel; only that glyph's row is read, into
// `coverage`, and blended with the layer's colour over what is below.
// Out of line, and the coverage row is its own: it is not on the image path
// (render() -> Package::blendRow()), the deepest one, so it costs no stack there.
__attribute__((noinline)) static bool fontRow(const Engine& e, const Layer& l, const LayerState& s, Rect r,
                                              AssetHandle& handle, Assets& assets, uint16_t* pixels) {
  uint8_t coverage[MaxGlyphWidth];
  const Theme& theme = e.theme();
  if (l.font > theme.fonts.size()) return false;
  const ThemeFont& font = theme.fonts[l.font - 1];
  if (handle == InvalidAsset) handle = assets.resolve("fonts/" + font.name + ".stf");
  if (handle == InvalidAsset) return false;
  const std::string& text = e.textOf(s);
  const int scrollOffset = l.scroll.enabled ? e.scrollOf(s).scrollOffset : 0;
  const int width = textPixelWidth(theme, l, s.resolved.size, text), line = r.y - s.bounds.y, originX = textOriginX(l, s, width);
  size_t index = 0, loaded = SIZE_MAX;
  int pen = 0, left = 0, inked = 0;
  for (int x = r.x; x < r.x + r.w; ++x) {
    int contentX = 0;
    if (!scrollContentColumn(l, scrollOffset, width, x - originX, contentX)) continue;
    if (contentX < pen) {   // the next copy of a looping scroll
      index = 0;
      pen = 0;
    }
    while (index < text.size() && contentX >= pen + font.advance(text[index])) pen += font.advance(text[index++]);
    if (index == text.size()) continue;
    if (index != loaded) {
      if (!assets.glyphRow(handle, font.glyph(text[index]), line, coverage, left, inked)) return false;
      loaded = index;
    }
    const int column = contentX - pen - left;
    if (column >= 0 && column < inked) pixels[x - r.x] = blend(pixels[x - r.x], s.resolved.color, coverage[column]);
  }
  return true;
}
// Draws the part `r` (one row) of a text layer in the built-in font into `pixels`, which
// starts at r.x. `local` is the pixel's position within the text's origin; scrollContentColumn
// maps it to `contentX`, its position within the full expanded text, or reports "no ink here"
// for a loop mode's inter-copy gap. From there it is an ordinary glyph-cell lookup: which
// character (charIndex), which column within its 6-wide cell (col, with column 5 always blank
// as spacing), and which row within the glyph (scaled from pixel row to the font's fixed 8-row
// bitmap by `resolved.size`). Out of line, like fontRow(): the text's own locals are not in
// render()'s frame, which is the one under the image path.
__attribute__((noinline)) static void textRow(const Engine& e, const Layer& l, const LayerState& s, Display& display,
                                              int y, Rect r, uint16_t* pixels) {
  const std::string& text = e.textOf(s);
  const int scrollOffset = l.scroll.enabled ? e.scrollOf(s).scrollOffset : 0;
  const int width = textPixelWidth(e.theme(), l, s.resolved.size, text), originX = textOriginX(l, s, width);
  const int cell = (s.resolved.size * 6 + 7) / 8;
  for (int x = r.x; x < r.x + r.w; ++x) {
    int contentX = 0;
    if (!scrollContentColumn(l, scrollOffset, width, x - originX, contentX)) continue;
    const int col = (contentX % cell) * 6 / cell, charIndex = contentX / cell;
    const int row = (y - s.bounds.y) * 8 / s.resolved.size;
    if (col < 5 && charIndex < static_cast<int>(text.size()) && (display.glyphColumn(text[charIndex], col) & (1 << row)))
      pixels[x - r.x] = s.resolved.color;
  }
}
// Rebuilds every dirty row from scratch, in layer order back to front, and
// streams each finished row straight to `display` -- there is no persistent
// 240x240 framebuffer anywhere in this path. `handles` caches one resolved
// AssetHandle per layer for the whole call, so a layer touched by several
// disjoint dirty regions (or several rows of the same region) still resolves
// its asset exactly once.
bool render(const Engine& e, const std::vector<Rect>& dirty, Assets& assets, Display& display) {
  uint16_t pixels[240];
  if (e.theme().layers.size() > MaxLayers || e.layerCount() != e.theme().layers.size()) return false;
  AssetHandle handles[MaxLayers];
  std::fill(handles, handles + MaxLayers, InvalidAsset);
  for (Rect region : dirty) {
    region = intersect(region, Rect(0, 0, 240, 240));
    for (int y = region.y; y < region.y + region.h; ++y) {
      std::fill(pixels, pixels + region.w, e.theme().background);
      for (size_t i = 0; i < e.theme().layers.size(); ++i) {
        const auto& l = e.theme().layers[i];
        const LayerState& s = e.layerState(i);
        Rect r = intersect(s.bounds.rect(), Rect(region.x, y, region.w, 1));
        if (r.empty()) continue;
        if (l.type == LayerType::Image || l.type == LayerType::Animation) {
          // Assets stream by row too: only the `r.w` pixels this dirty region
          // actually needs are ever read, never a whole image or frame.
          if (handles[i] == InvalidAsset) handles[i] = assets.resolve(assetPath(l, s.frame));
          // The asset blends the row over `pixels` itself: no colour and alpha
          // rows here (720 bytes of the 4 KB loop stack, TRAPS T12).
          // The layer's own slot keeps the picture's header between rows, frames and
          // the other layers' pictures: it is read once, not on every row.
          if (handles[i] == InvalidAsset || s.slot >= e.slotCount() ||
              !assets.blendRow(handles[i], e.slots()[s.slot], y - s.resolved.y, r.x - s.resolved.x, r.w, pixels + (r.x - region.x))) return false;
          continue;
        }
        if (l.type == LayerType::Text && l.font) {
          if (!fontRow(e, l, s, r, handles[i], assets, pixels + (r.x - region.x))) return false;
          continue;
        }
        if (l.type == LayerType::Text) {
          textRow(e, l, s, display, y, r, pixels + (r.x - region.x));
          continue;
        }
        // The rotation shapes' per-row setup: one sine for a whole row of
        // pixels instead of one per pixel.
        int tickIndex = -1;
        ArcWedge wedge{};
        Segment hand{}, tick{};
        if (l.type == LayerType::Shape && l.shape == Shape::Arc) wedge = arcWedge(s.resolved);
        if (l.type == LayerType::Shape && l.shape == Shape::Hand) hand = handSegment(l, s.resolved);
        for (int x = r.x; x < r.x + r.w; ++x) {
          uint16_t c = 0;
          bool draw = false;
          if (rotationShape(l.shape)) {
            const int dx = x - s.resolved.x, dy = y - s.resolved.y, dist = dx * dx + dy * dy;
            if (l.shape == Shape::Arc) {
              const int outer = s.resolved.radius, inner = std::max(0, outer - s.resolved.strokeWidth);
              draw = s.resolved.y2 != 0 && dist <= outer * outer && (inner == 0 || dist > inner * inner) &&
                inWedge(wedge, dx, dy);
            } else if (l.shape == Shape::Hand) {
              draw = linePixel(hand.x0, hand.y0, hand.x1, hand.y1, s.resolved.strokeWidth, x, y);
            } else {
              // Only the tick nearest in angle can reach this pixel: the
              // distance to a radial line grows with the angle away from it.
              const int pad = (s.resolved.strokeWidth + 1) / 2 + 1, near = std::max(0, s.resolved.radius - l.y2 - pad),
                far = s.resolved.radius + pad;
              if (dist <= far * far && dist >= near * near) {
                const int k = ((pixelAngle16(dx, dy) * l.x2 + Turn16 / 2) / Turn16) % l.x2;
                if (k != tickIndex) {
                  tickIndex = k;
                  tick = tickSegment(l, s.resolved, k);
                }
                draw = linePixel(tick.x0, tick.y0, tick.x1, tick.y1, s.resolved.strokeWidth, x, y);
              }
            }
            c = s.resolved.stroke;
          } else {
            bool inside = false, edge = false;
            if (l.shape == Shape::Rectangle) {
              roundedRectHit(x, y, s.resolved.x, s.resolved.y, s.resolved.width, s.resolved.height,
                              s.resolved.cornerRadius, s.resolved.strokeWidth, inside, edge);
            } else if (l.shape == Shape::Circle) {
              int dx = x - s.resolved.x, dy = y - s.resolved.y, dist = dx * dx + dy * dy, inner = std::max(0, s.resolved.radius - s.resolved.strokeWidth);
              inside = dist <= s.resolved.radius * s.resolved.radius;
              edge = inside && (inner == 0 || dist > inner * inner);
            } else {
              inside = edge = linePixel(s.resolved.x, s.resolved.y, s.resolved.x2, s.resolved.y2, s.resolved.strokeWidth, x, y);
            }
            // Fill first, stroke second and unconditionally overwriting: a
            // pixel that is both `inside` and `edge` (the stroke band) ends
            // up stroke-colored, exactly as if fill were painted first and
            // the stroke ring painted on top of it.
            if (inside && l.hasFill) {
              draw = true;
              c = s.resolved.fill;
            }
            if (edge && l.hasStroke) {
              draw = true;
              c = s.resolved.stroke;
            }
          }
          if (draw) pixels[x - region.x] = c;
        }
      }
      display.row(region.x, y, pixels, region.w);
    }
  }
  return true;
}
}
#endif
