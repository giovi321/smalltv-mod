// The heap that Package::validate() needs against what Package::load() needs, on the host with the ESP8266's
// charge for a block (the block's usable size plus 4, rounded up to 8), -m32 -malign-double. A check keeps one
// layer at a time, so its peak does not grow with the layers; a validate() that keeps them all, as load() does,
// goes over its budget here.
//
// Usage: test_validate_heap <package>=<budget> ...   a file, or case:<name> for a package of package_cases.h;
// the budget is the most bytes the peak of validate() may be. Each package must give the same verdict by both.
#include "ThemeCatalog.h"
#include "package_cases.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <malloc.h>
#include <new>
using namespace smalltv;

static size_t live = 0, peak = 0, largest = 0;
static bool counting = false;
static size_t charge(void* p) { return p ? (malloc_usable_size(p) + 4 + 7) / 8 * 8 : 0; }
static void* track(void* p, size_t asked) {
  if (counting && p) {
    live += charge(p);
    if (live > peak) peak = live;
    if (asked > largest) largest = asked;
  }
  return p;
}
extern "C" {
void* __real_malloc(size_t);
void* __real_realloc(void*, size_t);
void __real_free(void*);
void* __wrap_malloc(size_t n) { return track(__real_malloc(n), n); }
void __wrap_free(void* p) {
  if (counting && p) live -= charge(p);
  __real_free(p);
}
void* __wrap_realloc(void* p, size_t n) {
  if (counting && p) live -= charge(p);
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

static int failures = 0;
#define CHECK(cond, ...) do { if (!(cond)) { ++failures; printf("FAIL %s:%d: %s -- ", __FILE__, __LINE__, #cond); printf(__VA_ARGS__); printf("\n"); } } while (0)

// The floor the web handlers hold (ThemeMode::ValidateFreeHeap and ValidateLargestBlock, read from the header: the
// test_validate_floor.cpp has the same numbers pinned). What it must be: the peak of this check on the largest
// package of the set (below) plus 1 KB for what the network code may claim meanwhile (the allowance of ThemeMode::
// ParseFreeHeap), and the largest block the check asks for (1 KB) plus 512 B.
constexpr size_t NetworkSlack = 1024, BlockSlack = 512;
static size_t number(const std::string& text, const char* name) {
  const size_t at = text.find(std::string(name) + " = ");
  return at == std::string::npos ? 0 : strtoul(text.c_str() + at + strlen(name) + 3, nullptr, 10);
}

// The most a package that the format allows can make the check need: not held to the floor (the floor is for the
// packages of the set above; the others are answered by the check's own memory error, test_validate_oom.cpp). Printed
// so that the report has them, and held to a ceiling so that the check does not grow unseen.
struct Extreme { const char* name; std::string bytes; size_t ceiling; };
static std::vector<Extreme> extremes() {
  using namespace cases;
  std::vector<Extreme> out;
  {
    // 256 entries (MaxEntries), every picture a run of its own in the index, 40 picture layers.
    std::vector<std::string> layers;
    for (int i = 0; i < 40; ++i) layers.push_back(picture("p" + std::to_string(i), "i" + std::to_string(1000 + i) + ".png"));
    std::vector<File> files{{"theme.json", head(2) + join(layers) + "]}"}};
    for (int i = 0; i < 255; ++i) files.push_back({"i" + std::to_string(1000 + i) + ".png.sti", image(1, 1)});
    out.push_back({"256 entries, 40 pictures", package(files), 8192});
  }
  {
    // MaxDataSources sources of MaxDataFields fields, long URLs and paths, and 40 texts that use them.
    std::string data = ",\"data\":[";
    for (int s = 0; s < 4; ++s) {
      data += std::string(s ? "," : "") + "{\"id\":\"s" + std::to_string(s) + "\",\"url\":\"http://198.51.100.10:8765/" + std::string(150, 'u') + "\",\"interval\":60,\"fields\":[";
      for (int k = 0; k < 8; ++k) data += std::string(k ? "," : "") + "{\"id\":\"f" + std::to_string(k) + "\",\"path\":\"" + std::string(90, 'p') + "\"}";
      data += "]}";
    }
    data += "]";
    std::vector<std::string> layers;
    for (int i = 0; i < 40; ++i) layers.push_back(text("t" + std::to_string(i), std::string(100, 'x') + "{s0.f0}{s1.f1}"));
    out.push_back({"4 sources of 8 fields, 40 texts", package({{"theme.json", head(2, "par", data) + join(layers) + "]}"}}), 10240});
  }
  return out;
}

int main(int argc, char** argv) {
  std::string modeHeader;
  {
    std::ifstream in("src/features/theme/ThemeMode.h", std::ios::binary);
    modeHeader.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  }
  const size_t floorFree = number(modeHeader, "ValidateFreeHeap"), floorBlock = number(modeHeader, "ValidateLargestBlock");
  CHECK(floorFree && floorBlock, "ThemeMode.h has no ValidateFreeHeap and ValidateLargestBlock");
  size_t worstPeak = 0, worstBlock = 0;
  printf("%-44s %9s %9s %9s %9s %9s %9s %9s\n", "package", "load peak", "load blk", "validate", "valid blk", "select", "list", "budget");
  size_t packages = 0;
  for (int i = 1; i < argc; ++i) {
    const char* eq = strrchr(argv[i], '=');
    if (!eq) { CHECK(false, "'%s' is not <package>=<budget>", argv[i]); continue; }
    const std::string name(argv[i], eq - argv[i]);
    const size_t budget = strtoul(eq + 1, nullptr, 10);
    cases::MemSource source;
    if (name.compare(0, 5, "case:") == 0) {
      for (const cases::Case& c : cases::madeUp())
        if (c.name == name.substr(5)) source.bytes = c.bytes;
    } else {
      std::ifstream in(name, std::ios::binary);
      source.bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    CHECK(!source.bytes.empty(), "cannot read %s", name.c_str());
    ++packages;
    std::string loadError, checkError, id;
    bool loaded, checked;
    size_t loadPeak, loadLargest, checkPeak, checkLargest, selectPeak, listPeak;
    {
      live = peak = largest = 0;
      counting = true;
      {
        Theme theme;
        Package package(source);
        loaded = package.load(theme, loadError);
        id = theme.id;
      }
      counting = false;
      loadPeak = peak;
      loadLargest = largest;
    }
    // The callers: POST /api/themes/select (selectVerdict) and the list and delete (inspectInstalledTheme) read the
    // package through validate(), so what they need is what validate() needs. (The install is the same call in
    // ThemeWeb.cpp, which the host cannot run: tests/theme/test_install_scope.cpp measures it.)
    {
      live = peak = largest = 0;
      counting = true;
      {
        std::string error;
        const SelectVerdict verdict = selectVerdict(source, id.c_str(), error);
        CHECK(verdict == SelectVerdict::Ok, "%s: select answers %d", name.c_str(), int(verdict));
      }
      counting = false;
      selectPeak = peak;
      live = peak = largest = 0;
      counting = true;
      {
        const InstalledTheme entry = inspectInstalledTheme(source, id);
        CHECK(entry.valid, "%s: the list says '%s'", name.c_str(), entry.error.c_str());
      }
      counting = false;
      listPeak = peak;
    }
    {
      live = peak = largest = 0;
      counting = true;
      {
        ThemeSummary summary;
        Package package(source);
        checked = package.validate(summary, checkError);
      }
      counting = false;
      checkPeak = peak;
      checkLargest = largest;
    }
    const std::string shown = name.compare(0, 5, "case:") == 0 ? name.substr(5) : name.substr(name.rfind('/') + 1);
    printf("%-44s %9zu %9zu %9zu %9zu %9zu %9zu %9zu\n", shown.c_str(), loadPeak, loadLargest, checkPeak, checkLargest, selectPeak, listPeak, budget);
    CHECK(loaded && checked, "%s: load %s, validate %s ('%s', '%s')", name.c_str(), loaded ? "ok" : "refused", checked ? "ok" : "refused", loadError.c_str(), checkError.c_str());
    CHECK(checkPeak <= budget, "%s: validate peaks at %zu B, over its budget of %zu B", name.c_str(), checkPeak, budget);
    CHECK(selectPeak <= budget && listPeak <= budget, "%s: select peaks at %zu B and the list at %zu B, over the budget of %zu B", name.c_str(), selectPeak, listPeak, budget);
    CHECK(checkPeak <= loadPeak, "%s: validate peaks at %zu B, load at %zu B", name.c_str(), checkPeak, loadPeak);
    // No single allocation over 1 KB in the check (a block of the heap the ESP8266 may not have).
    CHECK(checkLargest <= 1024, "%s: validate asks for a block of %zu B", name.c_str(), checkLargest);
    // The floor of the handlers holds this peak and the slack (what select and the list need is the same call's peak).
    CHECK(std::max(checkPeak, std::max(selectPeak, listPeak)) + NetworkSlack <= floorFree, "%s: the peak is %zu B and the floor is %zu B (needs %zu B of slack)",
          name.c_str(), checkPeak, floorFree, NetworkSlack);
    CHECK(checkLargest + BlockSlack <= floorBlock, "%s: the largest block is %zu B and the floor is %zu B (needs %zu B of slack)", name.c_str(), checkLargest, floorBlock, BlockSlack);
    worstPeak = std::max(worstPeak, std::max(checkPeak, std::max(selectPeak, listPeak)));
    worstBlock = std::max(worstBlock, checkLargest);
  }
  CHECK(packages > 0, "no package given");
  printf("the set: the largest peak of validate is %zu B, the largest block %zu B; the floor is %zu B and %zu B (slack %zu B and %zu B)\n", worstPeak, worstBlock,
         floorFree, floorBlock, floorFree - std::min(floorFree, worstPeak), floorBlock - std::min(floorBlock, worstBlock));
  for (const Extreme& e : extremes()) {
    cases::MemSource source;
    source.bytes = e.bytes;
    std::string error;
    bool checked;
    live = peak = largest = 0;
    counting = true;
    {
      ThemeSummary summary;
      Package package(source);
      checked = package.validate(summary, error);
    }
    counting = false;
    printf("format maximum, %-34s %7zu B package: validate peaks at %zu B, largest block %zu B (ceiling %zu B)%s\n", e.name, e.bytes.size(), peak, largest, e.ceiling,
           peak + NetworkSlack > floorFree ? ", over the floor" : "");
    CHECK(checked, "%s: validate says '%s'", e.name, error.c_str());
    CHECK(peak <= e.ceiling, "%s: validate peaks at %zu B, over its ceiling of %zu B", e.name, peak, e.ceiling);
    CHECK(largest <= 1024, "%s: validate asks for a block of %zu B", e.name, largest);
  }
  printf("validate heap: %zu packages, %d failures\n", packages, failures);
  if (failures) return 1;
  puts("validate heap tests passed");
  return 0;
}
