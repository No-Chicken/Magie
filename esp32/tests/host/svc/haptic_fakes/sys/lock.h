#pragma once
#include <assert.h>
typedef int _lock_t;
static inline void _lock_acquire(_lock_t *lock) { assert(!*lock); *lock=1; }
static inline void _lock_release(_lock_t *lock) { assert(*lock); *lock=0; }
