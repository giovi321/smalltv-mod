// IramHeap.cpp — see IramHeap.h.
#include "IramHeap.h"
#if SMALLTV_IRAM_HEAP
#include <mmu_iram.h>

// The core's umm_init_iram() is weak (umm_malloc.cpp): user_init() calls it
// before setup() and it makes all the free instruction RAM a heap, which the
// BearSSL client then fills with its record buffers. This one makes none;
// iramHeapBegin() makes it when Home Assistant wants it.
extern "C" void umm_init_iram(void) {}

void iramHeapBegin() {
  // All the space after the code, as the core's own start would make it: the
  // store and the MQTT client first, and what they leave is BearSSL's.
  size_t size = mmu_sec_heap_size() & ~(size_t)7;
  umm_init_iram_ex(mmu_sec_heap(), size, true);   // refuses a second call
}
#endif
