// A font whose glyph advances cannot be read: the check of a package says so (the follow-up of the review of #231).
//
// checkLayerFont() in ThemePackage.cpp reads the advances of the font a text layer names (the font file is checked
// whole when the index is read, so this is the second read of it). When that read failed, the check returned false
// with an empty error: the select answered 400 with no text, and the install the same. The text is now
// "fonts/<name>.stf: cannot read", like the other font faults ("layers[N].font: missing font: fonts/<name>.stf").
//
// A read that fails is made on the host: the source (or the file system of the handlers) fails the second read that
// starts at the font's glyph records, which is the read of the advances. The tests:
//   1. the check, validate() and load(), says the text; selectVerdict() calls it a load error with that text;
//   2. the select and the install handlers answer 400 with that text and change nothing;
//   3. no single failing read of any of these packages (made-up, the bundled themes) leaves a refusal without a
//      text: every read of the package is failed in turn, for validate() and for load().
//
// Build: the line in tests/theme/run.sh (the one of test_validate_floor.cpp).
#include "webdrive.h"
#include "ThemeCatalog.h"
#include "package_cases.h"

static const char* const CannotRead = "fonts/test.stf: cannot read";

// A package with one text layer in a font, the font a test of the font checks builds.
static std::string fontPackage() {
  return cases::package({{"theme.json", cases::head(2, "font-01") + cases::fontText("t", "test") + "]}"}, {"fonts/test.stf", cases::font()}});
}
// Where the glyph records of its font start: what the second read of the font starts at.
static uint32_t recordsAt(const std::string& bytes) { return uint32_t(bytes.find("STF1")) + 12; }

// Fails the `nth` read that starts at `at`, and no other.
struct FailAt : cases::MemSource {
  uint32_t at = 0;
  long nth = 0, seen = 0;
  bool read(uint32_t offset, void* dest, size_t count) override {
    if (offset == at && ++seen == nth) return false;
    return MemSource::read(offset, dest, count);
  }
};
// Fails the k-th read (counting from 0), whatever it reads.
struct FailKth : cases::MemSource {
  long k = -1, count = 0;
  bool read(uint32_t offset, void* dest, size_t n) override {
    if (count++ == k) return false;
    return MemSource::read(offset, dest, n);
  }
};

static void testCheck() {
  const std::string pkg = fontPackage();
  {
    FailAt source;
    source.bytes = pkg;
    source.at = recordsAt(pkg);
    source.nth = 2;
    smalltv::ThemeSummary summary;
    std::string error;
    CHECK(!smalltv::Package(source).validate(summary, error));
    CHECKF(source.seen >= 2, "the read of the advances was not made (%ld reads at the records)", source.seen);
    std::printf("validate, the advances cannot be read: [%s]\n", error.c_str());
    CHECKF(error == CannotRead, "validate: the text is [%s]", error.c_str());
  }
  {
    FailAt source;
    source.bytes = pkg;
    source.at = recordsAt(pkg);
    source.nth = 2;
    smalltv::Theme theme;
    std::string error;
    CHECK(!smalltv::Package(source).load(theme, error));
    std::printf("load, the advances cannot be read: [%s]\n", error.c_str());
    CHECKF(error == CannotRead, "load: the text is [%s]", error.c_str());
  }
  {
    FailAt source;
    source.bytes = pkg;
    source.at = recordsAt(pkg);
    source.nth = 2;
    std::string error;
    const smalltv::SelectVerdict verdict = smalltv::selectVerdict(source, "font-01", error);
    CHECKF(verdict == smalltv::SelectVerdict::LoadError && error == CannotRead, "selectVerdict: %d [%s]", int(verdict), error.c_str());
  }
  {
    // The same package, every read working: valid, and the failing read was the only fault.
    cases::MemSource source;
    source.bytes = pkg;
    smalltv::ThemeSummary summary;
    std::string error;
    CHECKF(smalltv::Package(source).validate(summary, error) && summary.id == "font-01", "the package does not validate: [%s]", error.c_str());
  }
}

// The read that fails in the stand-in file system: the second read of `path` that starts at `at`.
static void failAdvancesOf(const char* path, uint32_t at) {
  auto seen = std::make_shared<int>(0);
  fsReadFault() = [path, at, seen](const std::string& p, uint32_t pos, size_t) { return p == path && pos == at && ++*seen == 2; };
}

static void testHandlers() {
  const std::string pkg = fontPackage();
  // select
  freshDevice();
  CHECK(install(pkg).code == 201);
  CHECK(install(makePackage("other-01", 2, 8)).code == 201);
  settings.mode = MODE_THEME;
  settings.themeId = "other-01";
  saves = reapplies = redraws = 0;
  const std::map<std::string, std::string> filesBefore = LittleFS.files;
  failAdvancesOf("/themes/font-01.stheme", recordsAt(pkg));
  const Reply s = select("font-01");
  fsReadFault() = nullptr;
  std::printf("select, the advances cannot be read: %d %s\n", s.code, s.body.c_str());
  CHECKF(s.code == 400 && s.body == "{\"error\":\"fonts/test.stf: cannot read\"}", "select: %d %s", s.code, s.body.c_str());
  CHECK(settings.themeId == "other-01" && settings.mode == MODE_THEME);
  CHECK(saves == 0 && reapplies == 0 && redraws == 0 && LittleFS.files == filesBefore);
  CHECKF(select("font-01").code == 200, "the same select, every read working");   // the package itself is fine
  // install
  freshDevice();
  CHECK(install(makePackage("other-01", 2, 8)).code == 201);
  const std::map<std::string, std::string> before = LittleFS.files;
  failAdvancesOf("/themes/.upload", recordsAt(pkg));
  const Reply i = install(pkg);
  fsReadFault() = nullptr;
  std::printf("install, the advances cannot be read: %d %s\n", i.code, i.body.c_str());
  CHECKF(i.code == 400 && i.body == "{\"error\":\"fonts/test.stf: cannot read\"}", "install: %d %s", i.code, i.body.c_str());
  CHECK(LittleFS.files == before);   // nothing installed, the staged upload gone, the index as it was
  CHECKF(install(pkg).code == 201, "the same install, every read working");
}

// Every read of a package failed in turn: a refusal always has a text.
static size_t emptyRefusals = 0, sweptReads = 0;
static void sweep(const std::string& name, const std::string& bytes) {
  FailKth probe;
  probe.bytes = bytes;
  {
    smalltv::Theme theme;
    std::string error;
    smalltv::Package(probe).load(theme, error);
  }
  const long total = probe.count;
  size_t empties = 0;
  for (long k = 0; k < total; ++k) {
    if (k > 400 && k % 29) continue;   // the first 400 reads and then a sample: the bundled themes read their pictures a row at a time
    ++sweptReads;
    for (int load = 0; load < 2; ++load) {
      FailKth source;
      source.bytes = bytes;
      source.k = k;
      std::string error;
      bool ok;
      if (load) {
        smalltv::Theme theme;
        ok = smalltv::Package(source).load(theme, error);
      } else {
        smalltv::ThemeSummary summary;
        ok = smalltv::Package(source).validate(summary, error);
      }
      if (!ok && error.empty()) {
        ++empties;
        std::printf("  a refusal with no text: %s, read %ld of %ld failed, %s\n", name.c_str(), k, total, load ? "load" : "validate");
      }
    }
  }
  emptyRefusals += empties;
  std::printf("%-44s %5ld reads, %zu refusals with no text\n", name.c_str(), total, empties);
}
static std::string readFile(const char* path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}
static void testSweep() {
  sweep("text with a font (test_font_read)", fontPackage());
  for (const cases::Case& c : cases::madeUp()) sweep(c.name, c.bytes);
  for (const char* path : {"examples/themes/pixel-room.stheme", "examples/themes/bebas-clock.stheme", "examples/themes/live-status.stheme",
                           "examples/themes/terminal-ops.stheme"}) {
    const std::string bytes = readFile(path);
    CHECK(!bytes.empty());
    sweep(path, bytes);
  }
  std::printf("%zu failing reads swept, %zu refusals with no text\n", sweptReads, emptyRefusals);
  CHECK(emptyRefusals == 0);
}

int main() {
  startDriving();
  testCheck();
  testHandlers();
  testSweep();
  if (failures) { std::printf("test_font_read: %d FAILED\n", failures); return 1; }
  std::printf("test_font_read: all checks passed\n");
  return 0;
}
