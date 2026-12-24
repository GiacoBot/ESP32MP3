#include "AudioMemory.h"

#include <stdlib.h>

#ifdef ESP_PLATFORM
#include <esp_heap_caps.h>

void* audioMallocFast(size_t size) {
    return heap_caps_malloc(size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

void* audioMallocLarge(size_t size) {
    void* ptr = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return ptr ? ptr : audioMallocFast(size);
}
#else
void* audioMallocFast(size_t size) { return malloc(size); }
void* audioMallocLarge(size_t size) { return malloc(size); }
#endif

void audioFree(void* ptr) { free(ptr); }

// Hooks used by libhelix for its decoder state. The library's own versions
// prefer the slower PSRAM and hang in an endless loop when memory runs out.
extern "C" void* helix_malloc(int size) { return audioMallocFast(size); }
extern "C" void helix_free(void* ptr) { audioFree(ptr); }
