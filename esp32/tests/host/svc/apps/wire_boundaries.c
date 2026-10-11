#include "svc_apps_state.h"
#include <stdlib.h>
svc_apps_request_t *svc_apps_request_new(uint32_t kind,const void *data,uint32_t size,bool wait){(void)kind;(void)data;(void)size;(void)wait;return NULL;}
void svc_apps_release(svc_apps_request_t *r){free(r);}
BaseType_t xQueueSend(QueueHandle_t q,const void *item,TickType_t wait){(void)q;(void)item;(void)wait;return pdFALSE;}

tinyrt_status_t svc_apps_refresh(void){return TINYRT_OK;}
