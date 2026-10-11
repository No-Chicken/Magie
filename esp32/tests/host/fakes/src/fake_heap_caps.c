#include "esp_heap_caps.h"
void *heap_caps_malloc(size_t n,unsigned caps) {(void)caps;return malloc(n);}
void *heap_caps_calloc(size_t n,size_t size,unsigned caps) {(void)caps;return calloc(n,size);}
void heap_caps_free(void *p) {free(p);}
