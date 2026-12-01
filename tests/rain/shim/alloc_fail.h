// A heap that a test can run out of, for the map's builds (RainMap.cpp).
// Linked with -Wl,--wrap=malloc,--wrap=calloc (tests/rain/run.sh): every
// malloc and calloc of the program comes here first. Include it in one
// file of the test program only.
//
//   g_allocFailSize  an allocation of exactly this many bytes fails (0: none)
//   g_allocLog       when set, the sizes asked for are appended to it
#pragma once
#include <cstddef>
#include <vector>

extern "C" void* __real_malloc(size_t);
extern "C" void* __real_calloc(size_t, size_t);

static size_t g_allocFailSize = 0;
static std::vector<size_t>* g_allocLog = nullptr;

static bool allocRefused(size_t n) {
  if (g_allocLog) {
    std::vector<size_t>* log = g_allocLog;
    g_allocLog = nullptr;   // the push_back may allocate (through operator new)
    log->push_back(n);
    g_allocLog = log;
  }
  return g_allocFailSize && n == g_allocFailSize;
}

extern "C" void* __wrap_malloc(size_t n) { return allocRefused(n) ? nullptr : __real_malloc(n); }
extern "C" void* __wrap_calloc(size_t c, size_t n) { return allocRefused(c * n) ? nullptr : __real_calloc(c, n); }
