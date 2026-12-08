// The guard of Fields::number() (issue #183, pull request 3: a smaller Layer).
//
// The parser stores a manifest number into a field of the Layer with static_cast<T>, after it checked the number against the
// range the manifest allows. With a narrow T (the Layer now holds bytes) that cast wraps a number the type cannot hold, so a
// range that does not fit T must never be given to number(): it refuses, with the parser's usual message, before it stores
// anything. Today every range the parser uses fits its field, so no manifest can reach the refusal; this test calls number()
// itself, with ranges no manifest has, to hold the guard.
//
// Fields is the parser's own class and the header does not declare it, so this test includes the parser's source.
#include "ThemeEngine.cpp"
#include <cstdio>
#include <iostream>
using namespace smalltv;

static int failures = 0;
static void expect(const char* what, bool got, bool want) {
  if (got == want) return;
  fprintf(stderr, "FAIL %s: got %d, wanted %d\n", what, int(got), int(want));
  ++failures;
}
static void expectText(const char* what, const std::string& got, const std::string& want) {
  if (got == want) return;
  fprintf(stderr, "FAIL %s: got \"%s\", wanted \"%s\"\n", what, got.c_str(), want.c_str());
  ++failures;
}
template <typename T>
static void expectValue(const char* what, T got, long want) {
  if (long(got) == want) return;
  fprintf(stderr, "FAIL %s: got %ld, wanted %ld\n", what, long(got), want);
  ++failures;
}
// number() on {"k": <value>} with the range lo..hi into `out`; false with `error` set when it refuses.
template <typename T>
static bool number(const std::string& value, int lo, int hi, T& out, std::string& error, bool required = true) {
  JsonDocument doc;
  deserializeJson(doc, value.empty() ? std::string("{}") : "{\"k\":" + value + "}");
  Fields fields(doc.as<JsonObjectConst>(), "p", error);
  return fields.number("k", lo, hi, out, required);
}
static std::string message(int lo, int hi) { return "p.k: expected an integer from " + std::to_string(lo) + " to " + std::to_string(hi); }

template <typename T>
static void sentinelCase(const char* name, const std::string& value, int lo, int hi, bool accepted, long stored, T sentinel) {
  T out = sentinel;
  std::string error;
  const bool ok = number<T>(value, lo, hi, out, error);
  const std::string what = std::string(name) + " " + value + " in " + std::to_string(lo) + ".." + std::to_string(hi);
  expect((what + ": accepted").c_str(), ok, accepted);
  if (accepted) expectValue((what + ": stored").c_str(), out, stored);
  else {
    expectValue((what + ": left alone").c_str(), out, long(sentinel));
    expectText((what + ": message").c_str(), error, message(lo, hi));
  }
}

int main() {
  // uint8_t: 0..255 fits; one past it does not, and neither does a negative end.
  sentinelCase<uint8_t>("uint8_t", "5", 0, 255, true, 5, 77);
  sentinelCase<uint8_t>("uint8_t", "0", 0, 255, true, 0, 77);
  sentinelCase<uint8_t>("uint8_t", "255", 0, 255, true, 255, 77);
  sentinelCase<uint8_t>("uint8_t", "240", 1, 240, true, 240, 77);
  sentinelCase<uint8_t>("uint8_t", "300", 0, 255, false, 0, 77);           // outside the range, as before
  sentinelCase<uint8_t>("uint8_t", "5", 0, 256, false, 0, 77);             // a range past the type
  sentinelCase<uint8_t>("uint8_t", "260", 0, 300, false, 0, 77);           // 260 would be stored as 4
  sentinelCase<uint8_t>("uint8_t", "256", 0, 256, false, 0, 77);           // 256 would be stored as 0
  sentinelCase<uint8_t>("uint8_t", "5", -1, 10, false, 0, 77);             // -1 would be stored as 255
  sentinelCase<uint8_t>("uint8_t", "-1", -1, 10, false, 0, 77);
  // int16_t: Coord.
  sentinelCase<int16_t>("int16_t", "-240", -240, 479, true, -240, 77);
  sentinelCase<int16_t>("int16_t", "479", -240, 479, true, 479, 77);
  sentinelCase<int16_t>("int16_t", "-32768", -32768, 32767, true, -32768, 77);
  sentinelCase<int16_t>("int16_t", "32767", -32768, 32767, true, 32767, 77);
  sentinelCase<int16_t>("int16_t", "40000", 0, 65535, false, 0, 77);       // 40000 would be stored as -25536
  sentinelCase<int16_t>("int16_t", "32768", 0, 32768, false, 0, 77);
  sentinelCase<int16_t>("int16_t", "-32769", -32769, 0, false, 0, 77);
  // uint16_t: pause, frames, fps.
  sentinelCase<uint16_t>("uint16_t", "65535", 0, 65535, true, 65535, 77);
  sentinelCase<uint16_t>("uint16_t", "10000", 0, 10000, true, 10000, 77);
  sentinelCase<uint16_t>("uint16_t", "65536", 0, 65536, false, 0, 77);     // 65536 would be stored as 0
  sentinelCase<uint16_t>("uint16_t", "70000", 0, 100000, false, 0, 77);
  sentinelCase<uint16_t>("uint16_t", "0", -1, 100, false, 0, 77);
  // int: every range fits.
  sentinelCase<int>("int", "1000000", 0, 2000000, true, 1000000, 77);
  sentinelCase<int>("int", "-5", -100, 100, true, -5, 77);
  sentinelCase<int>("int", "101", -100, 100, false, 0, 77);
  // A missing key is fine when the key is not required, whatever the range; a required one is refused.
  {
    uint8_t out = 77;
    std::string error;
    expect("missing, not required, a range that does not fit", number<uint8_t>("", 0, 1000, out, error, false), true);
    expectValue("missing, not required: left alone", out, 77);
    expect("missing, required", number<uint8_t>("", 0, 200, out, error), false);
    expectText("missing, required: message", error, message(0, 200));
  }
  // The ranges of the parser fit their fields: a number in a range that fits is stored exactly, the whole way up.
  for (int v = 0; v <= 255; ++v) {
    uint8_t out = 0;
    std::string error;
    if (!number<uint8_t>(std::to_string(v), 0, 255, out, error) || out != v) { fprintf(stderr, "FAIL uint8_t %d\n", v); ++failures; break; }
  }
  if (failures) {
    fprintf(stderr, "%d checks failed\n", failures);
    return 1;
  }
  std::cout << "number guard tests passed\n";
  return 0;
}
