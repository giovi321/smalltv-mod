// Package::validate() when one allocation fails: every allocation of a check, in turn, is made to fail, and the
// answer of the check is read (selectVerdict(), the one that POST /api/themes/select uses, and
// inspectInstalledTheme(), the one the theme list and delete use).
//
// What the firmware does with a failed allocation: ArduinoJson takes malloc()'s null and reports "NoMemory", a
// text that isMemoryError() knows (so the select answers 503 and the list marks the theme unchecked); a failed
// operator new aborts and the device restarts (the ESP8266 core, and every board with -fno-exceptions). A test
// build makes the same split: a failed operator new ends the child with code 77. So for every allocation k:
//   - the child must not die any other way (no signal, no other exit code);
//   - if it gets an answer, the answer is the right one (Ok), or a memory error: never "invalid package", never
//     "ID does not match", for a package that is valid;
//   - and the number of allocations that end in an abort is counted for validate() and for load(), over the same
//     package, so that the check is not a worse place to run out of memory than the load it stands for.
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

static size_t allocations = 0, failAt = 0;   // calls of malloc/realloc counted since `counting`; the one that fails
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
void* __wrap_realloc(void* p, size_t n) {
  if (counting && ++allocations == failAt) return nullptr;   // the old block stays valid, as with a real realloc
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

// What a child reports, as its exit code.
enum Outcome { Accepted = 10, MemoryRefusal = 11, OtherRefusal = 12, WrongId = 13, Aborted = 77 };
enum Which { Select, Inspect, Load };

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
    if (entry.valid) return Accepted;
    return entry.unchecked && isMemoryError(entry.error) ? MemoryRefusal : OtherRefusal;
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
    }
    ++packages;
    size_t calls[3] = {0, 0, 0}, aborted[3] = {0, 0, 0}, memory[3] = {0, 0, 0}, accepted[3] = {0, 0, 0}, died[3] = {0, 0, 0};
    for (Which which : {Select, Inspect, Load}) {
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
          if (getenv("TRACE")) printf("  %s, allocation %zu of %zu: killed by signal %d\n", which == Select ? "select" : which == Inspect ? "list" : "load", at, allocations, code - 128);
        } else CHECK(false, "%s, %s, allocation %zu of %zu failing: outcome %d (%s)", argv[i], which == Select ? "select" : which == Inspect ? "list" : "load", at,
                     allocations, code, code == OtherRefusal ? "the package is called invalid" : code == WrongId ? "wrong ID" : "?");
      }
    }
    printf("%-34s select: %4zu allocations, %4zu memory error, %4zu abort, %3zu accepted, %3zu killed | list: %4zu, %4zu, %4zu, %3zu, %3zu | load (for comparison): %4zu, %4zu, %4zu, %3zu, %3zu\n",
           strrchr(argv[i], '/') ? strrchr(argv[i], '/') + 1 : argv[i], calls[Select], memory[Select], aborted[Select], accepted[Select], died[Select], calls[Inspect],
           memory[Inspect], aborted[Inspect], accepted[Inspect], died[Inspect], calls[Load], memory[Load], aborted[Load], accepted[Load], died[Load]);
    // The outcomes are all there is: nothing was called invalid, no wrong ID (checked above, as they happen).
    for (Which which : {Select, Inspect, Load})
      CHECK(memory[which] + aborted[which] + accepted[which] + died[which] == calls[which], "%s: the outcomes do not add up", argv[i]);
    // A failed allocation that ends the process is not new: ArduinoJson 7.4.3 dereferences a null node in
    // StringPool::add() when the allocation of a string fails, in the first pass over the manifest, which load()
    // and validate() share (run with TRACE=1 to see where each one dies). The check keeps to what it can promise:
    // it is no worse a place to run out of memory than the load it stands for. It makes no more allocations, and
    // not more of them end in a restart (an operator new that fails) or in that crash.
    CHECK(calls[Select] <= calls[Load], "%s: validate makes %zu allocations, load %zu", argv[i], calls[Select], calls[Load]);
    CHECK(aborted[Select] <= aborted[Load], "%s: %zu allocations of validate abort when they fail, %zu of load", argv[i], aborted[Select], aborted[Load]);
    CHECK(died[Select] <= died[Load], "%s: %zu allocations of validate end in a crash when they fail, %zu of load", argv[i], died[Select], died[Load]);
    CHECK(died[Inspect] <= died[Load] && aborted[Inspect] <= aborted[Load], "%s: the list check is worse than load", argv[i]);
    // And every other failed allocation of the check is a memory error that isMemoryError() knows (select answers 503,
    // the list marks the theme unchecked), or leaves the answer right: memory[] counts exactly those.
    CHECK(memory[Select] > 0 && memory[Inspect] > 0, "%s: no allocation gave a memory error", argv[i]);
  }
  CHECK(packages > 0, "no package given");
  printf("validate out of memory: %zu packages, %d failures\n", packages, failures);
  if (failures) return 1;
  puts("validate out of memory tests passed");
  return 0;
}
