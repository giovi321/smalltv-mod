// IramHeap.cpp — see IramHeap.h.
#include "IramHeap.h"
#if SMALLTV_IRAM_HEAP
#include <mmu_iram.h>

// The core's umm_init_iram() is weak (umm_malloc.cpp): user_init() calls it
// before setup() and it makes all the free instruction RAM a heap, which the
// BearSSL client then fills with its record buffers. This one makes none;
// iramHeapBegin() makes a smaller one when Home Assistant wants it.
extern "C" void umm_init_iram(void) {}

void iramHeapBegin() {
  // The space after the code, as the core's own start computes it. Smaller
  // only if the code ever grows into it: iramFirst() then falls back.
  size_t size = mmu_sec_heap_size() & ~(size_t)7;
  if (size > IRAM_HEAP_SIZE) size = IRAM_HEAP_SIZE;
  umm_init_iram_ex(mmu_sec_heap(), size, true);   // refuses a second call
}

void iramHeapClose() {
  HeapSelectIram iram;
  if (umm_get_current_heap_id() != UMM_HEAP_IRAM) return;   // no second heap
  // A few rounds: each takes the largest free run, and the second heap holds
  // two objects at most, so there are never more than three runs.
  for (int i = 0; i < 4; i++) {
    uint32_t block = ESP.getMaxFreeBlockSize();
    if (block < iramBlocks(IRAM_TLS_MIN_BUF) * 8) return;
    // The whole run (its first block keeps a 4-byte header), never freed.
    void* p = malloc(block - 4);
    if (!p) return;
  }
}
#endif
