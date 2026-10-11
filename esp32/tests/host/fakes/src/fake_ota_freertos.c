#include "fake_ota.h"
#include "freertos/semphr.h"
_Thread_local unsigned snapshot_depth;
SemaphoreHandle_t snapshot_lock;
SemaphoreHandle_t xSemaphoreCreateMutex(void) {mtx_t *m=malloc(sizeof(*m)); CHECK(m && mtx_init(m,mtx_plain)==thrd_success);if(!snapshot_lock)snapshot_lock=m;return m;}
int xSemaphoreTake(SemaphoreHandle_t m,unsigned ticks) {(void)ticks; mtx_lock(m);if(m==snapshot_lock)snapshot_depth++;return 1;}
BaseType_t xSemaphoreGive(SemaphoreHandle_t m) {if(m==snapshot_lock)snapshot_depth--;mtx_unlock(m);return pdTRUE;}
