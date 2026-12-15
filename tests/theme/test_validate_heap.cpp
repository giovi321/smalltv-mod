// The heap that Package::validate() needs against what Package::load() needs, on the host with the ESP8266's
// charge for a block (the block's usable size plus 4, rounded up to 8), -m32 -malign-double. A check keeps one
// layer at a time, so its peak does not grow with the layers; a validate() that keeps them all, as load() does,
// goes over its budget here.
//
// Usage: test_validate_heap <package>=<budget> ...   a file, or case:<name> for a package of package_cases.h;
// the budget is the most bytes the peak of validate() may be. Each package must give the same verdict by both.
#include "ThemeCatalog.h"
#include "package_cases.h"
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

int main(int argc, char** argv) {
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
  }
  CHECK(packages > 0, "no package given");
  printf("validate heap: %zu packages, %d failures\n", packages, failures);
  if (failures) return 1;
  puts("validate heap tests passed");
  return 0;
}
