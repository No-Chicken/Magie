#include "svc_apps_state.h"

QueueHandle_t svc_apps_queue;
SemaphoreHandle_t svc_apps_lock, svc_apps_started;
atomic_uint svc_apps_disconnect_epoch;
int32_t svc_apps_viewport_w, svc_apps_viewport_h;
tinyrt_manager_t *svc_apps_manager;
tinyrt_frame_t *svc_apps_work_frame;
