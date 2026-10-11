#pragma once
typedef int pthread_once_t;
#define PTHREAD_ONCE_INIT 0
int pthread_once(pthread_once_t *once,void (*initialize)(void));
#include <stdint.h>
typedef uintptr_t pthread_t;
int pthread_create(pthread_t *,const void *,void *(*)(void *),void *);
int pthread_detach(pthread_t);
