// IramHeap.h — the ESP8266's second heap, in instruction RAM.
//
// The ESP8266 has 80 KB of data RAM for statics and the heap, and next to it
// 32 KB of instruction RAM plus 32 KB of flash cache. The standard image's
// own instruction RAM code is about 28.7 KB. With the build option
// PIO_FRAMEWORK_ARDUINO_MMU_CACHE16_IRAM48_SECHEAP_SHARED (platformio.ini) the
// core halves the flash cache to 16 KB and makes the freed 16 KB, plus what
// the code leaves of the 32 KB, a second heap of about 20 KB.
//
// malloc and new still take from data RAM. Only an allocation made inside an
// iramFirst() call below goes to the second heap, and falls back to data RAM
// when the second heap has no room. free and delete find the right heap from
// the address.
//
// What may live there: blocks that are read and written rarely and by the
// loop only. The CPU reads instruction RAM in 32-bit words only; a byte or
// 16-bit access traps into the core's handler (about 230 CPU cycles instead of
// 9, core_esp8266_non32xfer.cpp), so the block works but is about 25 times
// slower for such accesses. Never a stack (the BearSSL stack stays in data
// RAM, StackThunk.cpp), nothing an interrupt handler touches, nothing handed
// to the Wi-Fi SDK, and no per-pixel or per-frame data.
//
// Without the build option (ESP32 images, host tests, the loader) iramFirst()
// is a plain call and the readings are 0.
#pragma once
#include <stdint.h>
#include <stddef.h>

#if defined(MMU_IRAM_HEAP) && !defined(SMALLTV_NO_IRAM_HEAP)
#include <Arduino.h>
#include <umm_malloc/umm_malloc.h>
#include <umm_malloc/umm_heap_select.h>
#define SMALLTV_IRAM_HEAP 1

// Free bytes and largest free block of the second heap.
inline uint32_t iramFreeHeap() {
  HeapSelectIram iram;
  return ESP.getFreeHeap();
}
inline uint32_t iramMaxFreeBlock() {
  HeapSelectIram iram;
  return ESP.getMaxFreeBlockSize();
}
#else
#define SMALLTV_IRAM_HEAP 0
inline uint32_t iramFreeHeap() { return 0; }
inline uint32_t iramMaxFreeBlock() { return 0; }
#endif

// Runs `make` (a callable that allocates with the nothrow forms and returns a
// pointer, null for "no room") with the second heap selected when it has a
// free block of `bytes` plus the allocator's headers, and in data RAM
// otherwise or when that returned null. `bytes` is the sum of everything
// `make` allocates: a library that does not report a failed allocation
// (PubSubClient's buffer) must not be run against a heap that is too small.
template <class Make>
auto iramFirst(size_t bytes, Make make) -> decltype(make()) {
#if SMALLTV_IRAM_HEAP
  if (iramMaxFreeBlock() >= bytes + 64) {
    HeapSelectIram iram;
    if (auto p = make()) return p;
  }
#else
  (void)bytes;
#endif
  return make();
}
