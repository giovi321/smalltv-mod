// Package::validate() must give the same verdict as Package::load() and, for a package that is refused, the same
// error text; for one that loads, the same spec, ID, name, author, version and location hosts. It is run over
//   - the made-up packages of package_cases.h (good ones, and one fault at a time, and two at once),
//   - the files named on the command line (the bundled themes, the series of tools/make_oom_theme.py),
//   - a sweep: each of a few packages cut at every length, and with single bytes changed (a fixed seed).
// The sweep is what finds a check that load() makes and validate() does not: a cut or a changed byte lands in the
// index, the manifest, a picture header, a font record, a glyph bitmap.
#include "package_cases.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
using namespace smalltv;

static int failures = 0, compared = 0, bothLoad = 0, bothRefuse = 0, hostsCompared = 0, hostsSeen = 0;
#define CHECK(cond, ...) do { if (!(cond)) { ++failures; if (failures <= 40) { printf("FAIL %s:%d: %s -- ", __FILE__, __LINE__, #cond); printf(__VA_ARGS__); printf("\n"); } } } while (0)

// One package through both. `what` names it in a failure.
static void same(const std::string& bytes, const std::string& what) {
  cases::MemSource source;
  source.bytes = bytes;
  Theme theme;
  ThemeSummary summary;
  std::string loadError = "stale-load", validateError = "stale-validate";
  bool loaded, validated;
  {
    Package package(source);
    loaded = package.load(theme, loadError);
  }
  {
    Package package(source);
    validated = package.validate(summary, validateError);
  }
  ++compared;
  CHECK(loaded == validated, "%s: load %s, validate %s (load: '%s', validate: '%s')", what.c_str(), loaded ? "ok" : "refused",
        validated ? "ok" : "refused", loadError.c_str(), validateError.c_str());
  if (loaded != validated) return;
  if (loaded) {
    ++bothLoad;
    CHECK(loadError.empty() && validateError.empty(), "%s: text left after a success: '%s' / '%s'", what.c_str(), loadError.c_str(), validateError.c_str());
    CHECK(summary.spec == theme.spec && summary.id == theme.id && summary.name == theme.name && summary.author == theme.author &&
              summary.version == theme.version,
          "%s: validate says spec %d id '%s' name '%s', load says spec %d id '%s' name '%s'", what.c_str(), summary.spec, summary.id.c_str(),
          summary.name.c_str(), theme.spec, theme.id.c_str(), theme.name.c_str());
    // The hosts the theme sends the device location to: what the theme list shows, the index keeps and the grant compares.
    // The load's theme says them (locationHosts(), as the firmware did before validate() kept them); validate() has to
    // give the same string, with no source ("") as well as one or several.
    CHECK(summary.hosts == locationHosts(theme), "%s: validate says the hosts are '%s', load's theme says '%s'", what.c_str(), summary.hosts.c_str(),
          locationHosts(theme).c_str());
    ++hostsCompared;
    hostsSeen += !summary.hosts.empty();
  } else {
    ++bothRefuse;
    CHECK(loadError == validateError, "%s: load says '%s', validate says '%s'", what.c_str(), loadError.c_str(), validateError.c_str());
    CHECK(summary.hosts.empty() && summary.id.empty(), "%s: a refused package left hosts '%s' and ID '%s' in the summary", what.c_str(), summary.hosts.c_str(),
          summary.id.c_str());
  }
}

// The layers a check is shown against the layers a load keeps. validate() drops each layer after it has been checked,
// so what it checks has to be what a load would have kept, field for field; and a `show` rule has to name the
// same layer. (A layer that is not fresh when it is parsed, or the wrong layer number, is no verdict, so only this
// finds it.)
struct StringManifest : ManifestSource {
  std::string text;
  size_t size() const override { return text.size(); }
  bool read(size_t offset, char* out, size_t count) override {
    if (offset > text.size() || count > text.size() - offset) return false;
    memcpy(out, text.data() + offset, count);
    return true;
  }
};
struct Recorder : LayerCheck {
  std::vector<Layer> seen;
  std::vector<size_t> indexes;
  void layer(size_t index, Layer& l, Theme&) override {
    seen.push_back(l);
    indexes.push_back(index);
  }
};
static bool sameLayer(const Layer& a, const Layer& b) {
  if (a.content != b.content || a.bindings.size() != b.bindings.size() || a.type != b.type || a.shape != b.shape) return false;
  for (size_t i = 0; i < a.bindings.size(); ++i)
    if (a.bindings[i].property != b.bindings[i].property || a.bindings[i].source != b.bindings[i].source || a.bindings[i].color != b.bindings[i].color) return false;
  return a.color == b.color && a.fill == b.fill && a.stroke == b.stroke && a.x == b.x && a.y == b.y && a.x2 == b.x2 && a.y2 == b.y2 &&
         a.frames == b.frames && a.fps == b.fps && a.pauseFrames == b.pauseFrames && a.firstTranslation == b.firstTranslation &&
         a.width == b.width && a.height == b.height && a.radius == b.radius && a.size == b.size && a.strokeWidth == b.strokeWidth &&
         a.cornerRadius == b.cornerRadius && a.anchorX == b.anchorX && a.anchorY == b.anchorY && a.translationCount == b.translationCount &&
         a.font == b.font && a.group == b.group && a.hasFill == b.hasFill && a.hasStroke == b.hasStroke && a.loop == b.loop &&
         a.timeBound == b.timeBound && a.frameBound == b.frameBound;
}
static int layersCompared = 0, rulesCompared = 0;
static void sameLayers(const std::string& manifest, const std::string& what) {
  StringManifest a, b;
  a.text = b.text = manifest;
  Theme full, header;
  Recorder recorder;
  std::string fullError, checkError;
  const bool parsed = parseTheme(a, full, fullError);
  const bool checked = parseTheme(b, header, checkError, &recorder);
  CHECK(parsed == checked && fullError == checkError, "%s: parseTheme says %d '%s', with a check %d '%s'", what.c_str(), parsed, fullError.c_str(), checked, checkError.c_str());
  if (!parsed || !checked) return;
  CHECK(recorder.seen.size() == full.layers.size() && header.layers.size() <= 1, "%s: the check saw %zu layers of %zu and kept %zu (at most 1)", what.c_str(),
        recorder.seen.size(), full.layers.size(), header.layers.size());
  if (recorder.seen.size() != full.layers.size()) return;
  for (size_t i = 0; i < full.layers.size(); ++i) {
    ++layersCompared;
    CHECK(recorder.indexes[i] == i && sameLayer(recorder.seen[i], full.layers[i]), "%s: layer %zu as the check saw it is not the one a load keeps", what.c_str(), i);
  }
  // What the layers share is the same too: the rules (and the layer each one is of), the translations, fonts and data.
  CHECK(header.show.size() == full.show.size() && header.translations.size() == full.translations.size() && header.fonts.size() == full.fonts.size() &&
            header.data.size() == full.data.size() && header.translationBytes == full.translationBytes,
        "%s: what the layers share differs", what.c_str());
  if (header.show.size() != full.show.size()) return;
  for (size_t i = 0; i < full.show.size(); ++i) {
    ++rulesCompared;
    CHECK(header.show[i].layer == full.show[i].layer && header.show[i].count == full.show[i].count && header.show[i].source == full.show[i].source &&
              header.show[i].field == full.show[i].field && header.show[i].builtin == full.show[i].builtin,
          "%s: show rule %zu is of layer %d (load: %d)", what.c_str(), i, header.show[i].layer, full.show[i].layer);
  }
}
// What `show` rules say, as numbers and not as a comparison of the two parses: the layers of the case "36 show
// rules in 9 layers" have 4 rules each (time.hour), so rule k is of layer k / 4, and every one of those layers
// follows the clock. A layer number passed down the parse wrong shows here, in a load and in a check alike.
static void absoluteRules(const std::string& manifest) {
  StringManifest a, b;
  a.text = b.text = manifest;
  Theme full, header;
  Recorder recorder;
  std::string error;
  CHECK(parseTheme(a, full, error) && parseTheme(b, header, error, &recorder), "the 9 layers of rules do not parse: %s", error.c_str());
  CHECK(full.show.size() == 36 && header.show.size() == 36 && full.layers.size() == 9 && recorder.seen.size() == 9, "36 rules in 9 layers: %zu and %zu rules", full.show.size(), header.show.size());
  for (size_t k = 0; k < full.show.size() && k < header.show.size(); ++k)
    CHECK(full.show[k].layer == k / 4 && header.show[k].layer == k / 4, "rule %zu is of layer %d (a load) and %d (a check), not %zu", k, full.show[k].layer, header.show[k].layer, k / 4);
  for (size_t i = 0; i < full.layers.size() && i < recorder.seen.size(); ++i)
    CHECK(full.layers[i].timeBound && recorder.seen[i].timeBound, "layer %zu does not follow the clock", i);
}
// The payload of the first file of a package, when that file is theme.json.
static bool manifestOf(const std::string& package, std::string& out) {
  if (package.size() < 14 || package.compare(0, 4, "STH1") != 0) return false;
  const size_t pathLength = uint8_t(package[8]) | uint8_t(package[9]) << 8;
  const size_t length = uint8_t(package[10]) | uint8_t(package[11]) << 8 | uint8_t(package[12]) << 16 | size_t(uint8_t(package[13])) << 24;
  if (package.compare(14, pathLength, "theme.json") != 0 || 14 + pathLength + length > package.size()) return false;
  out = package.substr(14 + pathLength, length);
  return true;
}

static std::string slurp(const char* path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}
// A fixed pseudo-random sequence (no <random>: the same numbers on every machine).
static uint32_t seed = 12345;
static uint32_t next() {
  seed = seed * 1664525u + 1013904223u;
  return seed >> 8;
}

int main(int argc, char** argv) {
  const auto start = std::chrono::steady_clock::now();
  const std::vector<cases::Case> all = cases::madeUp();
  for (const cases::Case& c : all) {
    same(c.bytes, c.name);
    std::string manifest;
    if (manifestOf(c.bytes, manifest)) {
      sameLayers(manifest, c.name);
      if (c.name == "36 show rules in 9 layers") absoluteRules(manifest);
    }
  }
  const int madeUpCompared = compared;
  // The hosts of the packages with location sources, as text: not only "validate() says what load()'s theme says" (above, for every
  // package that loads), but what the string is. A comma joins them, each host is there once, in the order of the sources, and the
  // host is read as the client reads it (lower case, no port). "" is a theme that sends nothing.
  struct HostCase { const char* name; const char* hosts; };
  const std::string longHost(96, 'h');
  const HostCase hostCases[] = {
      {"manifest, good", ""},
      {"a data source and a text that shows it", ""},
      {"two data sources, none sends the location", ""},
      {"one location source", "wx.example"},
      {"a plain source, then a location source", "wx.example"},
      {"two location sources, two hosts", "a.example,b.example"},
      {"a host that comes again", "a.example,b.example"},
      {"four location sources, four hosts", "a.example,b.example,c.example,d.example"},
      {"a location host of 96 bytes", longHost.c_str()},
  };
  int hostCasesChecked = 0;
  for (const HostCase& h : hostCases) {
    const cases::Case* found = nullptr;
    for (const cases::Case& c : all)
      if (c.name == h.name) found = &c;
    CHECK(found, "no package named '%s'", h.name);
    if (!found) continue;
    cases::MemSource source;
    source.bytes = found->bytes;
    Theme theme;
    ThemeSummary summary;
    std::string error;
    Package loading(source), checking(source);
    CHECK(loading.load(theme, error) && checking.validate(summary, error), "'%s' does not load: %s", h.name, error.c_str());
    CHECK(locationHosts(theme) == h.hosts && summary.hosts == h.hosts, "'%s': load's theme says '%s', validate says '%s', expected '%s'", h.name,
          locationHosts(theme).c_str(), summary.hosts.c_str(), h.hosts);
    ++hostCasesChecked;
  }
  {
    // 97 bytes is no host of a location source: refused by both, with the same text, and nothing of it in the summary
    cases::MemSource source;
    for (const cases::Case& c : all)
      if (c.name == "a location host of 97 bytes") source.bytes = c.bytes;
    Theme theme;
    ThemeSummary summary;
    std::string loadError, validateError;
    Package loading(source), checking(source);
    CHECK(!source.bytes.empty() && !loading.load(theme, loadError) && !checking.validate(summary, validateError) && loadError == validateError && summary.hosts.empty(),
          "a host of 97 bytes: load says '%s', validate says '%s', hosts '%s'", loadError.c_str(), validateError.c_str(), summary.hosts.c_str());
  }
  size_t files = 0;
  for (int i = 1; i < argc; ++i) {
    const std::string bytes = slurp(argv[i]);
    CHECK(!bytes.empty(), "cannot read %s", argv[i]);
    same(bytes, argv[i]);
    std::string manifest;
    if (manifestOf(bytes, manifest)) sameLayers(manifest, argv[i]);
    ++files;
  }
  const int filesCompared = compared - madeUpCompared;
  // The sweep: packages that carry every kind of check, each cut at every length, and with single bytes changed.
  // A byte is changed to a random value, to 0, or to 255; about as many changes as the package has bytes, at
  // random places (up to 1,500 for one package).
  std::vector<std::string> bases;
  for (const char* name : {"image with its asset", "animation of 3 frames", "STI2 picture on spec 2", "text with a font", "two text layers, one font",
                           "spec 1, text, image, animation, shape", "spec 2, circle, line, arc, hand, ticks", "a show rule on a declared field",
                           "a binding on a declared field", "a text in two languages", "36 show rules in 9 layers", "manifest, good",
                           "a data source and a text that shows it", "4 fonts"})
    for (const cases::Case& c : all)
      if (c.name == name) bases.push_back(c.bytes);
  CHECK(bases.size() == 14, "%zu sweep packages found", bases.size());
  // The bundled theme with a font (spec 2) is the real one: cut and changed only in its first 3,000 bytes (the
  // index, the manifest and the start of its first font), where the checks are.
  const std::string bebas = slurp("examples/themes/bebas-clock.stheme");
  CHECK(!bebas.empty(), "cannot read examples/themes/bebas-clock.stheme (run from the repository's root)");
  const int before = compared;
  for (const std::string& base : bases) {
    for (size_t n = 0; n < base.size(); ++n) same(base.substr(0, n), "cut to " + std::to_string(n));
    const size_t changes = std::min<size_t>(base.size(), 1500);
    for (size_t k = 0; k < changes; ++k) {
      std::string bytes = base;
      const size_t at = next() % bytes.size();
      const unsigned pick = next() % 3;
      bytes[at] = pick == 0 ? char(next()) : pick == 1 ? '\0' : char(255);
      same(bytes, "byte " + std::to_string(at) + " changed (run " + std::to_string(k) + ")");
    }
  }
  if (!bebas.empty()) {
    for (size_t n = 0; n < 3000 && n < bebas.size(); n += 3) same(bebas.substr(0, n), "bebas-clock cut to " + std::to_string(n));
    for (int k = 0; k < 600; ++k) {
      std::string bytes = bebas;
      bytes[next() % 3000] = char(next());
      same(bytes, "bebas-clock changed (run " + std::to_string(k) + ")");
    }
  }
  const int swept = compared - before;
  const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
  printf("validate parity: %d made-up packages, %d files, %d sweep cases; verdict and text equal in %d of %d (%d load, %d refused); "
         "%d layers and %d show rules the same as a load keeps them; the hosts of %d loaded packages the same as a load's theme says "
         "(%d with hosts), %d of them by name; %d failures; %.1f s\n",
         madeUpCompared, filesCompared, swept, compared - failures, compared, bothLoad, bothRefuse, layersCompared, rulesCompared, hostsCompared, hostsSeen,
         hostCasesChecked, failures, seconds);
  CHECK(layersCompared > 200 && rulesCompared > 30, "only %d layers and %d rules compared", layersCompared, rulesCompared);
  CHECK(hostsSeen >= 5 && hostCasesChecked == 9, "hosts seen with a value in %d packages, %d named cases checked", hostsSeen, hostCasesChecked);
  (void)files;
  if (failures) return 1;
  puts("validate parity tests passed");
  return 0;
}
