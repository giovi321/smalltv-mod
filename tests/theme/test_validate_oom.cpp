// Package::validate() when one allocation fails: every allocation of a check, in turn, is made to fail, and the
// answer of the check is read (selectVerdict(), the one that POST /api/themes/select uses, and
// inspectInstalledTheme(), the one the theme list and delete use).
//
// What the firmware does with a failed allocation: ArduinoJson takes malloc()'s null and reports "NoMemory", a
// text that isMemoryError() knows (so the select answers 503 and the list marks the theme unchecked); a failed
// operator new aborts and the device restarts (the ESP8266 core, and every board with -fno-exceptions). A test
// build makes the same split: a failed operator new ends the child with code 77.
//
// What a failure point is: a malloc, or a realloc that needs a bigger block. A realloc to a size that fits the old block
// (a shrink) never fails here: it goes to the real realloc, which does it in place. That is what a real allocator does
// (it practically never fails a shrink), and ArduinoJson 7.4.3 relies on it: StringBuilder::save() asserts "realloc to
// smaller can't fail" and, with asserts off, writes through the null pointer a failed shrink gives it (StringPool::add()).
// An earlier version of this test failed every call, shrinks too, and 976 of its 2,805 failure points ended in that
// crash; its comment blamed the failed allocation of a string. The measurement (cloud-results/ajson-shrink) is: a failed
// string allocation (malloc or growing realloc) answers NoMemory, only a failed shrink crashes, and with no shrink
// failing no child dies by a signal. Reported to ArduinoJson as issue #2236. So for every failure point k:
//   - the child must not die any other way (no signal, no other exit code), for validate() and for load() alike;
//   - if it gets an answer, the answer is the right one (Ok), or a memory error: never "invalid package", never
//     "ID does not match", for a package that is valid;
//   - the hosts the package sends the device location to (ThemeSummary::hosts, the string validate() builds last, with
//     locationHosts(); the list shows them and the grant compares them) are the hosts of a load's theme whenever the
//     check says the package is fine: a theme with hosts is never reported as a theme without (the outcome WrongHosts
//     is a failure), for validate() itself and for the list's check. The string is made with operator new, so a failed
//     allocation of it is an abort like those of the other strings of the summary, never a short answer;
//   - and the number of allocations that end in an abort is counted for validate() and for load(), over the same
//     package, so that the check is not a worse place to run out of memory than the load it stands for. The one thing
//     validate() does that load() does not is the string of the hosts: its allocations are counted on their own
//     (locationHosts() of the package, and the list's copy of it) and allowed for, no more.
//
// Built like test_load_oom.cpp (-m32, float JSON, malloc wrapped). Usage: test_validate_oom <package>... where each
// package is a file; ID of the made-up and generated ones is read from the package itself.
#include "ThemeCatalog.h"
#include "ThemePackage.h"
#include "package_cases.h"
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <execinfo.h>
#include <fstream>
#include <iterator>
#include <malloc.h>
#include <new>
#include <sys/wait.h>
#include <unistd.h>
using namespace smalltv;

static size_t allocations = 0, failAt = 0;   // failure points counted since `counting`; the one that fails
static bool counting = false;
extern "C" {
void* __real_malloc(size_t);
void __real_free(void*);
void* __real_realloc(void*, size_t);
void* __wrap_malloc(size_t n) {
  if (counting && ++allocations == failAt) return nullptr;
  return __real_malloc(n);
}
void __wrap_free(void* p) { __real_free(p); }
// A realloc to a size that fits the old block (a shrink, or no change) is not a failure point: it is passed on to the real
// realloc, which does it in place and cannot fail it. A realloc that grows the block can fail, and when it does the old
// block stays valid, as with a real realloc. Why shrinks are left out: see the header.
void* __wrap_realloc(void* p, size_t n) {
  const bool shrink = p && n <= malloc_usable_size(p);
  if (counting && !shrink && ++allocations == failAt) return nullptr;
  return __real_realloc(p, n);
}
}
// The ESP8266 core: a failed new aborts. Exit code 77 tells the parent.
void* operator new(size_t n) {
  void* p = malloc(n);
  if (!p) _exit(77);
  return p;
}
void operator delete(void* p) noexcept { free(p); }
void operator delete(void* p, size_t) noexcept { free(p); }
// The core's nothrow forms: null when malloc says no, no abort (the summary of the list's check, as the grant's, is taken with them).
void* operator new(size_t n, const std::nothrow_t&) noexcept { return malloc(n); }
void operator delete(void* p, const std::nothrow_t&) noexcept { free(p); }

// What a child reports, as its exit code.
// WrongHosts: the check said the package is fine but kept other hosts than its location sources give, "" for a package that has
// some above all (a theme with hosts reported as a theme without: the switch for the location would not be offered).
enum Outcome { Accepted = 10, MemoryRefusal = 11, OtherRefusal = 12, WrongId = 13, WrongHosts = 14, Aborted = 77 };
// Select and Inspect are two catalog functions (Inspect is inspectInstalledTheme(), the one the delete uses); Listed is
// inspectListed(), the one the list uses (the row it fills is the list's row); Check is Package::validate() itself, whose
// summary also holds the hosts; Load is the comparison.
enum Which { Select, Inspect, Load, Check, Listed };
static const int Kinds = 5;
static const char* nameOf(Which which) {
  return which == Select ? "select" : which == Inspect ? "delete" : which == Check ? "validate" : which == Listed ? "list" : "load";
}
// The hosts of the package under test as its load gives them (locationHosts() of the theme), set before a call.
static std::string expectedHosts;
static size_t hostsAllocations = 0;   // the failure points of one locationHosts() call for it (see main())
static size_t rowAllocations = 0;     // the failure points of filling the list's row (set(), setHosts()) for it (see main())

static int answer(Which which, cases::MemSource& source, const std::string& id) {
  std::string error;
  if (which == Select) {
    switch (selectVerdict(source, id.c_str(), error)) {
      case SelectVerdict::Ok: return Accepted;
      case SelectVerdict::MemoryError: return isMemoryError(error) ? MemoryRefusal : OtherRefusal;
      case SelectVerdict::LoadError: return OtherRefusal;
      case SelectVerdict::IdMismatch: return WrongId;
    }
    return OtherRefusal;
  }
  if (which == Inspect) {
    InstalledTheme entry = inspectInstalledTheme(source, id);
    if (entry.valid) return entry.hosts == expectedHosts ? Accepted : WrongHosts;
    return entry.unchecked && isMemoryError(entry.error) ? MemoryRefusal : OtherRefusal;
  }
  if (which == Listed) {
    // The row as the list makes it from the directory (not a failure point: it is there before the check), and the check.
    ListedTheme row;
    const bool was = counting;
    counting = false;
    row.set(id.c_str(), id.c_str(), "", "", "");
    counting = was;
    if (inspectListed(source, row)) return row.valid && std::string(row.id()) == id && std::string(row.hosts()) == expectedHosts ? Accepted : WrongHosts;
    return !row.valid && isMemoryError(row.error()) ? MemoryRefusal : OtherRefusal;
  }
  if (which == Check) {
    Package package(source);
    ThemeSummary summary;
    if (package.validate(summary, error)) return summary.id != id ? WrongId : summary.hosts == expectedHosts ? Accepted : WrongHosts;
    return isMemoryError(error) ? MemoryRefusal : OtherRefusal;
  }
  Package package(source);
  Theme theme;
  if (package.load(theme, error)) return theme.id == id ? Accepted : WrongId;
  return isMemoryError(error) ? MemoryRefusal : OtherRefusal;
}

// With TRACE set, a child that dies of a signal prints where (names need -rdynamic).
static void onSignal(int sig) {
  void* frames[40];
  const int n = backtrace(frames, 40);
  backtrace_symbols_fd(frames, n, 2);
  _exit(128 + sig);
}

// The child of one case: the allocation `at` of the call fails.
static int runOne(Which which, cases::MemSource& source, const std::string& id, size_t at) {
  fflush(stdout);
  pid_t pid = fork();
  if (pid == 0) {
    if (getenv("TRACE")) {
      signal(SIGSEGV, onSignal);
      signal(SIGABRT, onSignal);
    }
    allocations = 0;
    failAt = at;
    counting = true;
    const int code = answer(which, source, id);
    counting = false;
    _exit(code);
  }
  int status = 0;
  waitpid(pid, &status, 0);
  return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

static int failures = 0;
#define CHECK(cond, ...) do { if (!(cond)) { ++failures; if (failures <= 40) { printf("FAIL %s:%d: %s -- ", __FILE__, __LINE__, #cond); printf(__VA_ARGS__); printf("\n"); } } } while (0)

int main(int argc, char** argv) {
  size_t packages = 0;
  for (int i = 1; i < argc; ++i) {
    cases::MemSource source;
    if (!strncmp(argv[i], "case:", 5)) {   // a made-up package of package_cases.h, by name
      for (const cases::Case& c : cases::madeUp())
        if (c.name == argv[i] + 5) source.bytes = c.bytes;
    } else {
      std::ifstream in(argv[i], std::ios::binary);
      source.bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    CHECK(!source.bytes.empty(), "cannot read %s", argv[i]);
    // Its ID, as the loader reads it (the packages here are valid).
    std::string id;
    {
      Package package(source);
      Theme theme;
      std::string error;
      CHECK(package.load(theme, error), "%s does not load: %s", argv[i], error.c_str());
      id = theme.id;
      expectedHosts = locationHosts(theme);
      // How many allocations the string of the hosts takes on its own (what validate() has that load() has not).
      allocations = 0;
      failAt = 0;
      counting = true;
      { const std::string hosts = locationHosts(theme); }
      counting = false;
      hostsAllocations = allocations;
      // How many allocations filling the list's row takes on its own (the other thing the list's check has that validate() has not:
      // set() and setHosts() put the text of the row together in a new string each).
      ListedTheme row;
      row.set(id.c_str(), id.c_str(), "", "", "");
      allocations = 0;
      failAt = 0;
      counting = true;
      row.set(id.c_str(), "name", "author", "version", "");
      row.setHosts(expectedHosts.c_str());
      counting = false;
      rowAllocations = allocations;
    }
    ++packages;
    size_t calls[Kinds] = {0, 0, 0, 0, 0}, aborted[Kinds] = {0, 0, 0, 0, 0}, memory[Kinds] = {0, 0, 0, 0, 0}, accepted[Kinds] = {0, 0, 0, 0, 0}, died[Kinds] = {0, 0, 0, 0, 0};
    for (Which which : {Select, Inspect, Load, Check, Listed}) {
      // The number of allocations of one call with all the memory there is, and its answer.
      allocations = 0;
      failAt = 0;
      counting = true;
      const int whole = answer(which, source, id);
      counting = false;
      calls[which] = allocations;
      CHECK(whole == Accepted, "%s: answer %d with no failure", argv[i], whole);
      for (size_t at = 1; at <= allocations; ++at) {
        const int code = runOne(which, source, id, at);
        if (code == Aborted) ++aborted[which];
        else if (code == MemoryRefusal) ++memory[which];
        else if (code == Accepted) ++accepted[which];
        else if (code > 128) {   // killed by a signal
          ++died[which];
          if (getenv("TRACE")) printf("  %s, allocation %zu of %zu: killed by signal %d\n", nameOf(which), at, allocations, code - 128);
        } else CHECK(false, "%s, %s, allocation %zu of %zu failing: outcome %d (%s)", argv[i], nameOf(which), at, allocations, code,
                     code == OtherRefusal ? "the package is called invalid" : code == WrongId ? "wrong ID"
                     : code == WrongHosts ? "accepted, with other hosts than its location sources give" : "?");
      }
    }
    printf("%-34s select: %4zu allocations, %4zu memory error, %4zu abort, %3zu accepted, %3zu killed | delete: %4zu, %4zu, %4zu, %3zu, %3zu | load (for comparison): %4zu, %4zu, %4zu, %3zu, %3zu\n",
           strrchr(argv[i], '/') ? strrchr(argv[i], '/') + 1 : argv[i], calls[Select], memory[Select], aborted[Select], accepted[Select], died[Select], calls[Inspect],
           memory[Inspect], aborted[Inspect], accepted[Inspect], died[Inspect], calls[Load], memory[Load], aborted[Load], accepted[Load], died[Load]);
    printf("%-34s list: %4zu allocations, %4zu memory error, %4zu abort, %3zu accepted, %3zu killed\n", "", calls[Listed], memory[Listed], aborted[Listed], accepted[Listed], died[Listed]);
    // validate() with its summary (hosts '%s'): what a failing allocation of the hosts string does. A failed operator new is a
    // restart, as everywhere else in the check; what the check must never do is answer with other hosts (WrongHosts, above).
    printf("%-34s validate with its hosts ('%s'): %4zu allocations, %4zu memory error, %4zu abort, %3zu accepted, %3zu killed\n", "", expectedHosts.c_str(), calls[Check],
           memory[Check], aborted[Check], accepted[Check], died[Check]);
    // The outcomes are all there is: nothing was called invalid, no wrong ID, no other hosts (checked above, as they happen).
    for (Which which : {Select, Inspect, Load, Check, Listed})
      CHECK(memory[which] + aborted[which] + accepted[which] + died[which] == calls[which], "%s: the outcomes do not add up", argv[i]);
    // The check is no worse a place to run out of memory than the load it stands for: it makes no more allocations,
    // and not more of them end in a restart (an operator new that fails). No allocation ends in a signal, for any of
    // the three (checked below; run with TRACE=1 to see where a child dies, if one ever does).
    // One thing a load does not do: the string of the hosts (ThemeSummary::hosts, made with locationHosts()), and the list's
    // check copies it once more into its entry. Those allocations are a restart when they fail, like the rest, and they are
    // the only ones validate() may have more than load(): `extra` is how many locationHosts() makes for this package (0 for
    // a package with no location source, which is the old bound exactly), and the list's copy is one allocation more.
    const size_t extra = hostsAllocations, listExtra = extra + (expectedHosts.empty() ? 0 : 1);
    CHECK(calls[Select] <= calls[Load] + extra, "%s: validate makes %zu allocations, load %zu (and %zu for the hosts)", argv[i], calls[Select], calls[Load], extra);
    CHECK(aborted[Select] <= aborted[Load] + extra, "%s: %zu allocations of validate abort when they fail, %zu of load (and %zu for the hosts)", argv[i],
          aborted[Select], aborted[Load], extra);
    CHECK(died[Select] <= died[Load], "%s: %zu allocations of validate end in a crash when they fail, %zu of load", argv[i], died[Select], died[Load]);
    CHECK(died[Inspect] <= died[Load] && aborted[Inspect] <= aborted[Load] + listExtra, "%s: the delete's check is worse than load (%zu aborts, load %zu, and %zu for the hosts)",
          argv[i], aborted[Inspect], aborted[Load], listExtra);
    // The list's check has what validate() has, and the filling of the row (rowAllocations: a restart when one fails, like
    // the strings of the entry that inspectInstalledTheme() builds). Its summary is the one allocation that is not a restart: the
    // nothrow new answers null, and the row then says the package could not be checked (a memory error, counted in memory[]).
    CHECK(died[Listed] <= died[Load] && aborted[Listed] <= aborted[Load] + extra + rowAllocations,
          "%s: the list's check is worse than load (%zu aborts, load %zu, and %zu for the hosts, %zu for the row)", argv[i], aborted[Listed], aborted[Load], extra, rowAllocations);
    CHECK(calls[Listed] <= calls[Load] + extra + rowAllocations + 1, "%s: the list's check makes %zu allocations, load %zu (and %zu for the hosts, %zu for the row, 1 for the summary)",
          argv[i], calls[Listed], calls[Load], extra, rowAllocations);
    printf("%-34s the hosts cost validate %zu allocations (delete %zu, list %zu, the row %zu), of which every one that fails is a restart: validate %+d, delete %+d, list %+d aborts against load\n", "",
           extra, listExtra, extra + rowAllocations, rowAllocations, int(aborted[Select]) - int(aborted[Load]), int(aborted[Inspect]) - int(aborted[Load]),
           int(aborted[Listed]) - int(aborted[Load]));
    // No failure point of any of them ends in a signal (a real bug if one does: stop and trace it).
    for (Which which : {Select, Inspect, Load, Check, Listed})
      CHECK(died[which] == 0, "%s, %s: %zu of %zu failing allocations end in a signal", argv[i], nameOf(which), died[which], calls[which]);
    // And every other failed allocation of the check is a memory error that isMemoryError() knows (select answers 503,
    // the list marks the theme unchecked), or leaves the answer right: memory[] counts exactly those.
    CHECK(memory[Select] > 0 && memory[Inspect] > 0 && memory[Listed] > 0, "%s: no allocation gave a memory error", argv[i]);
    // The one failed allocation of the list's own that is no restart (the summary): exactly one point gives the memory error of
    // the row, of the ones that are not the parser's: the row says it could not be checked, and is never invalid.
    CHECK(memory[Listed] >= memory[Select], "%s: the list's check gives fewer memory errors (%zu) than the select (%zu)", argv[i], memory[Listed], memory[Select]);
  }
  CHECK(packages > 0, "no package given");
  printf("validate out of memory: %zu packages, %d failures\n", packages, failures);
  if (failures) return 1;
  puts("validate out of memory tests passed");
  return 0;
}
