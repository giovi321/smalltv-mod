// IramHeap.h — the ESP8266's second heap, in instruction RAM.
//
// The ESP8266 has 80 KB of data RAM for statics and the heap, and next to it
// 32 KB of instruction RAM plus 32 KB of flash cache. The standard image's
// own instruction RAM code is about 28.7 KB. With the build option
// PIO_FRAMEWORK_ARDUINO_MMU_CACHE16_IRAM48_SECHEAP_SHARED (platformio.ini) the
// core halves the flash cache to 16 KB, which frees 16 KB of instruction RAM:
// with what the code leaves of the first 32 KB, about 20 KB.
//
// The core would make all of it a second heap at start, and its BearSSL
// client puts every TLS record buffer there first (WiFiClientSecureCtx::
// _alloc_iobuf). With those buffers there, two boards leaked data RAM and
// ended with every cash.ch fetch failing (#280). So IramHeap.cpp replaces the
// core's start: there is no second heap until haBoot() asks for one with
// iramHeapBegin(), and then it is IRAM_HEAP_SIZE bytes, room for the Home
// Assistant store and the MQTT client and nothing else. What is left free
// after those two is too small for any record buffer, so BearSSL's attempt
// there fails and its buffers stay in data RAM, as on the lean image. The rest
// of the 20 KB stays unused; nothing else in the core asks for it.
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
// Without the build option (ESP32 images, host tests, the loader, lean)
// iramFirst() is a plain call, iramHeapBegin() and iramHeapClose() do nothing
// and the readings are 0. With it, the readings are 0 until iramHeapBegin().
#pragma once
#include <stdint.h>
#include <stddef.h>

// ---- the size of the second heap --------------------------------------------
// The allocator (umm_malloc) counts in 8-byte blocks; an allocation of `s`
// bytes takes the blocks below (4 bytes of its first block are the header).
// A heap of `n` blocks keeps 2 for its own bookkeeping.
constexpr size_t iramBlocks(size_t s) { return s <= 4 ? 1 : 2 + (s - 5) / 8; }

// What goes there, ESP8266 sizes. HaScreens.cpp and MqttClient.cpp check them
// against the real objects (static_assert), so a change there fails the build
// here instead of moving the block back to data RAM unnoticed.
constexpr size_t IRAM_HA_STORE_BYTES = 5792;   // sizeof(HaScreen) * HA_MAX_SCREENS
constexpr size_t IRAM_MQTT_BYTES     = 784;    // sizeof(MqttHeap)
constexpr size_t IRAM_MQTT_BUF_BYTES = 768;    // MQTT_MAX_PACKET_SIZE, PubSubClient's buffer

// iramFirst() wants a free block this much larger than what it allocates.
constexpr size_t IRAM_FIT_MARGIN = 64;
// Blocks left over once both are in: the margin above, plus 8 to spare.
constexpr size_t IRAM_SPARE_BLOCKS = IRAM_FIT_MARGIN / 8 + 8;
constexpr size_t IRAM_HEAP_BLOCKS = 2 + iramBlocks(IRAM_HA_STORE_BYTES) +
                                    iramBlocks(IRAM_MQTT_BYTES) +
                                    iramBlocks(IRAM_MQTT_BUF_BYTES) + IRAM_SPARE_BLOCKS;
constexpr size_t IRAM_HEAP_SIZE = IRAM_HEAP_BLOCKS * 8;   // 7,512 B

// The smallest record buffer BearSSL ever asks for: setBufferSizes() raises
// every size to at least 512 and adds 85 (send) or 325 (receive).
constexpr size_t IRAM_TLS_MIN_BUF = 512 + 85;

static_assert((IRAM_HEAP_BLOCKS - 2) * 8 >= IRAM_HA_STORE_BYTES + IRAM_FIT_MARGIN,
              "the second heap must take the Home Assistant store through iramFirst()");
static_assert((IRAM_HEAP_BLOCKS - 2 - iramBlocks(IRAM_HA_STORE_BYTES)) * 8 >=
                  IRAM_MQTT_BYTES + IRAM_MQTT_BUF_BYTES + IRAM_FIT_MARGIN,
              "after the store, the second heap must take the MQTT client through iramFirst()");
static_assert(IRAM_SPARE_BLOCKS < iramBlocks(IRAM_TLS_MIN_BUF),
              "what is left must be too small for a BearSSL record buffer");

#if defined(MMU_IRAM_HEAP) && !defined(SMALLTV_NO_IRAM_HEAP)
#include <Arduino.h>
#include <umm_malloc/umm_malloc.h>
#include <umm_malloc/umm_heap_select.h>
#define SMALLTV_IRAM_HEAP 1

// Free bytes and largest free block of the second heap; 0 without one
// (before iramHeapBegin(), selecting it leaves data RAM selected).
inline uint32_t iramFreeHeap() {
  HeapSelectIram iram;
  if (umm_get_current_heap_id() != UMM_HEAP_IRAM) return 0;
  return ESP.getFreeHeap();
}
inline uint32_t iramMaxFreeBlock() {
  HeapSelectIram iram;
  if (umm_get_current_heap_id() != UMM_HEAP_IRAM) return 0;
  return ESP.getMaxFreeBlockSize();
}

// Makes the second heap, IRAM_HEAP_SIZE bytes (IramHeap.cpp). Once per boot,
// before the first TLS connection; a second call does nothing.
void iramHeapBegin();
// Takes whatever is still free in the second heap and large enough for a
// BearSSL record buffer, for good: after a failed or partial allocation the
// space would otherwise go to TLS. Nothing is taken when both objects are in.
void iramHeapClose();
#else
#define SMALLTV_IRAM_HEAP 0
inline uint32_t iramFreeHeap() { return 0; }
inline uint32_t iramMaxFreeBlock() { return 0; }
inline void iramHeapBegin() {}
inline void iramHeapClose() {}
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
  if (iramMaxFreeBlock() >= bytes + IRAM_FIT_MARGIN) {
    HeapSelectIram iram;
    if (auto p = make()) return p;
  }
#else
  (void)bytes;
#endif
  return make();
}
