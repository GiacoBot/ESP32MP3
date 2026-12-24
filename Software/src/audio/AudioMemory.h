#ifndef AUDIO_MEMORY_H
#define AUDIO_MEMORY_H

#include <stddef.h>

// Memory touched for every sample: internal RAM only. Returns nullptr when
// there is not enough, callers must handle it.
void* audioMallocFast(size_t size);

// Large buffers read sequentially: PSRAM, or internal RAM on boards without.
void* audioMallocLarge(size_t size);

void audioFree(void* ptr);

#endif  // AUDIO_MEMORY_H
