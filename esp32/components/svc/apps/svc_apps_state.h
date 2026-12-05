#pragma once
#include "svc_apps_internal.h"

#include "svc_apps.h"
#include "sdkconfig.h"
#include "tinyrt_manager.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include <stdatomic.h>

/* 初始化线程建立命令队列、启动信号和锁；worker 独占 manager 和绘制缓冲。
 * session 保存快照、会话意图和输入队列，mgmt 保存确认和卸载状态，二者共用短锁。
 * install 的授权和包写入只在 worker 串行执行；断连从传输线程以原子 epoch 通知。
 * 持锁期间不访问 Flash、不执行 guest、不投递 UI 事件。 */
enum { CMD_MGMT = 1, CMD_BEGIN, CMD_WRITE, CMD_FINISH, CMD_ABORT, CMD_LAUNCH, CMD_TOUCH, CMD_UNINSTALL, CMD_COVER_LOAD, CMD_MOBILE_RESPONSE, CMD_MOTION_OVERRIDE, CMD_TITLE_FONT_LOAD };
struct svc_apps_cover {
    atomic_uint refs;atomic_bool ready;
    tinyrt_package_id_t app;
    uint16_t edge;tinyrt_status_t result;
    uint32_t bytes;uint8_t *pixels;
};
typedef struct request {
    atomic_uint refs;
    atomic_bool management_taken;
    SemaphoreHandle_t done;
    uint32_t kind, epoch, session, length;
    int32_t x, y;
    uint8_t opcode;
    union {
        svc_apps_cover_t *cover;
        svc_apps_title_font_t *title_font;
    };
    tinyrt_status_t result;
    uint16_t reply_length;
    uint8_t reply[254];
    uint8_t data[];
} svc_apps_request_t;
extern QueueHandle_t svc_apps_queue;
extern SemaphoreHandle_t svc_apps_lock, svc_apps_started;
extern atomic_uint svc_apps_disconnect_epoch;
bool svc_apps_mobile_poll(uint32_t epoch, uint32_t now_ms);
extern int32_t svc_apps_viewport_w, svc_apps_viewport_h;
extern tinyrt_manager_t *svc_apps_manager;
extern tinyrt_frame_t *svc_apps_work_frame;
extern svc_apps_snapshot_t *svc_apps_live_snapshot;
/* Worker 内部实时视图。仅 session 模块写，热循环可缓存此指针。 */
typedef struct {
    uint32_t session, permissions;
    tinyrt_package_fallback_t fallback;
    bool publish_pending;
} svc_apps_worker_session_t;
const svc_apps_worker_session_t *svc_apps_worker_session(void);
bool svc_apps_ready(void);
/* Worker callback; defers normal stop until the Guest returns. */
int32_t svc_apps_guest_exit(void);
void svc_apps_publish_boot(bool ready, bool recovered);
/* 在调用方已持有 svc_apps_lock 时检查目录和安装状态。 */
esp_err_t svc_apps_catalog_admit_locked(const tinyrt_package_id_t *id);
bool svc_apps_inputs_pending(void);
void svc_apps_deliver_inputs(uint32_t *pad_session);

uint32_t svc_apps_desired(void);

void svc_apps_state(svc_apps_state_t value, tinyrt_status_t error);

tinyrt_status_t svc_apps_stop_owner(void);

tinyrt_status_t svc_apps_refresh(void);

uint32_t svc_apps_next_session(void);

void svc_apps_invalidate_session(void);

bool svc_apps_session_state(uint32_t session, svc_apps_state_t value, tinyrt_status_t error);

bool svc_apps_publish_current(uint32_t session, tinyrt_frame_t **frame);

tinyrt_status_t svc_apps_launch_current(const tinyrt_package_id_t *id, uint32_t session);

void svc_apps_event_owner(int32_t kind, int32_t x, int32_t y, int32_t arg);

void svc_apps_sync_epoch(uint32_t *epoch);

bool svc_apps_request_current(const svc_apps_request_t *request, uint32_t *epoch);

tinyrt_status_t svc_apps_uninstall_request_owner(svc_apps_request_t *r);

tinyrt_status_t svc_apps_mobile_respond_owner(svc_apps_request_t *r);

tinyrt_status_t svc_apps_management_owner(svc_apps_request_t *r);

void svc_apps_cover_cache_invalidate(const tinyrt_package_id_t *id);

void svc_apps_cover_load_owner(svc_apps_cover_t *c);

tinyrt_status_t svc_apps_font_read_owner(const tinyrt_package_id_t *id,struct app_font **out);
void svc_apps_title_font_load_owner(svc_apps_title_font_t *request);

void svc_apps_release(svc_apps_request_t *r);

svc_apps_request_t *svc_apps_request_new(uint32_t kind, const void *data, uint32_t length, bool wait);

esp_err_t svc_apps_rpc(svc_apps_request_t *r);
bool svc_apps_management_claim(svc_apps_request_t *r);

int32_t svc_apps_haptic_pattern(const uint16_t *steps,uint32_t n);
bool svc_apps_worker_bootstrap(void);

void *svc_apps_worker(void *unused);
