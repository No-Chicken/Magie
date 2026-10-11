#pragma once
#include "svc_apps_internal.h"

#include "svc_apps.h"
#include "sdkconfig.h"
#include "tinyrt_manager.h"
#include "tinyrt_esp_execution_guard.h"
#include "svc_apps_mobile_policy.h"
#include "svc_apps_input_queue.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include <stdatomic.h>

/* queue/started 仅由初始化线程建立和回收；manager 与安装状态由 worker 独占。
 * snapshot、会话意图、input_queue、mobile_policy 通过 lock 保护；
 * disconnect_epoch、user_key_owned 和封面引用计数使用原子操作。
 * lock 只保护内存，不可在持锁时调用 guest、Flash 或 UI 事件。 */
enum { CMD_MGMT = 1, CMD_BEGIN, CMD_WRITE, CMD_FINISH, CMD_ABORT, CMD_LAUNCH, CMD_TOUCH, CMD_UNINSTALL, CMD_COVER_LOAD, CMD_MOBILE_RESPONSE, CMD_TEST_MOTION };
struct svc_apps_cover {
    atomic_uint refs;atomic_bool ready;
    tinyrt_package_id_t app;
    uint16_t edge;tinyrt_status_t result;
    uint32_t bytes;uint8_t *pixels;
};
typedef struct request {
    atomic_uint refs;
    SemaphoreHandle_t done;
    uint32_t kind, epoch, session, length;
    int32_t x, y;
    uint8_t opcode;
    svc_apps_cover_t *cover;
    tinyrt_status_t result;
    uint16_t reply_length;
    uint8_t reply[254];
    uint8_t data[];
} svc_apps_request_t;
extern QueueHandle_t svc_apps_queue;
extern SemaphoreHandle_t svc_apps_lock, svc_apps_started;
extern atomic_uint svc_apps_disconnect_epoch;
extern svc_apps_snapshot_t svc_apps_snapshot;
extern uint32_t svc_apps_desired_session, svc_apps_session_counter;
extern uint32_t svc_apps_uninstall_counter;
extern svc_apps_uninstall_status_t svc_apps_uninstall_status;
extern svc_apps_mobile_policy_t svc_apps_mobile_policy;
extern int32_t svc_apps_viewport_w, svc_apps_viewport_h;
extern tinyrt_manager_t *svc_apps_manager;
extern tinyrt_esp_execution_guard_t *svc_apps_execution_guard;
extern tinyrt_runtime_aot_config_t svc_apps_aot_runtime_config;
extern tinyrt_frame_t *svc_apps_work_frame;
extern tinyrt_app_info_t svc_apps_prepared;
extern bool svc_apps_have_prepared, svc_apps_installing;
extern bool svc_apps_remote_grant;
extern tinyrt_app_info_t svc_apps_remote_prepared;
extern uint32_t svc_apps_remote_deadline;
extern uint32_t svc_apps_running_session, svc_apps_running_permissions;
extern bool svc_apps_publish_pending;
#if CONFIG_TINYRT_TEST_CONSOLE
extern bool svc_apps_test_motion_enabled;
extern int32_t svc_apps_test_motion_mg[3];
#endif
extern atomic_bool svc_apps_key_owned_flag;
extern tinyrt_package_fallback_t svc_apps_running_fallback_reason;
extern svc_apps_input_queue_t svc_apps_input_queue;

uint32_t svc_apps_desired(void);

void svc_apps_state(svc_apps_state_t value, tinyrt_status_t error);

tinyrt_status_t svc_apps_stop_owner(void);

tinyrt_status_t svc_apps_refresh(void);

tinyrt_status_t svc_apps_finish_owner(void);

uint32_t svc_apps_next_session(void);

void svc_apps_invalidate_session(void);

bool svc_apps_session_state(uint32_t session, svc_apps_state_t value, tinyrt_status_t error);

bool svc_apps_publish_current(uint32_t session, tinyrt_frame_t **frame);

tinyrt_status_t svc_apps_start_owner(const tinyrt_package_id_t *id, uint32_t session);

tinyrt_status_t svc_apps_launch_current(const tinyrt_package_id_t *id, uint32_t session);

void svc_apps_event_owner(int32_t kind, int32_t x, int32_t y, int32_t arg);

void svc_apps_sync_epoch(uint32_t *epoch);

bool svc_apps_request_current(const svc_apps_request_t *request, uint32_t *epoch);

esp_err_t svc_apps_status_get(svc_apps_status_t *out);

esp_err_t svc_apps_launch(const tinyrt_package_id_t *id, uint32_t *session);

void svc_apps_stop(uint32_t session);

esp_err_t svc_apps_touch(uint32_t session, int32_t x, int32_t y);

esp_err_t svc_apps_input(uint32_t session,int32_t kind,int32_t x,int32_t y);

bool svc_apps_user_key_owned(void);

esp_err_t svc_apps_frame_get(uint32_t session, uint32_t after, tinyrt_frame_t *out, uint32_t *seq);

esp_err_t svc_apps_frame_acquire(uint32_t session,uint32_t after,app_frame_lease_t *lease);

uint16_t svc_apps_get16(const uint8_t *p);

uint32_t svc_apps_get32(const uint8_t *p);

void svc_apps_put32(uint8_t *p, uint32_t v);

uint64_t svc_apps_get64(const uint8_t *p);

void svc_apps_put64(uint8_t *p, uint64_t v);

void svc_apps_put16(uint8_t *p, uint16_t v);

bool svc_apps_decode_id(const uint8_t *p, uint32_t len, tinyrt_package_id_t *id);

void svc_apps_encode_info(uint8_t *p, const tinyrt_app_info_t *a);

tinyrt_status_t svc_apps_uninstall_owner(const tinyrt_package_id_t *id);

tinyrt_status_t svc_apps_uninstall_request_owner(svc_apps_request_t *r);

tinyrt_status_t svc_apps_list_owner(svc_apps_request_t *r, bool paged, bool quarantined);

tinyrt_status_t svc_apps_storage_owner(svc_apps_request_t *r);

tinyrt_status_t svc_apps_metadata_owner(svc_apps_request_t *r);

tinyrt_status_t svc_apps_runtime_owner(svc_apps_request_t *r);

tinyrt_status_t svc_apps_cover_owner(svc_apps_request_t *r);

tinyrt_status_t svc_apps_mobile_begin_owner(svc_apps_request_t *r,svc_apps_mobile_kind_t kind,
    const tinyrt_package_id_t *id,uint32_t bytes);

tinyrt_status_t svc_apps_mobile_status_owner(svc_apps_request_t *r);

tinyrt_status_t svc_apps_mobile_respond_owner(svc_apps_request_t *r);

tinyrt_status_t svc_apps_management_owner(svc_apps_request_t *r);

esp_err_t svc_apps_uninstall_status_get(svc_apps_uninstall_status_t *out);

esp_err_t svc_apps_uninstall(const tinyrt_package_id_t *id, uint32_t *request_id);

esp_err_t svc_apps_mobile_request_get(svc_apps_mobile_request_t *out);

esp_err_t svc_apps_mobile_respond(uint32_t token,bool allow);

bool svc_apps_cover_identity_equal(const tinyrt_package_id_t *a, const tinyrt_package_id_t *b);

svc_apps_cover_t *svc_apps_cover_cache_remove_locked(unsigned index);

svc_apps_cover_t *svc_apps_cover_cache_get(const tinyrt_package_id_t *id, uint16_t edge);

void svc_apps_cover_cache_store(svc_apps_cover_t *c);

void svc_apps_cover_cache_invalidate(const tinyrt_package_id_t *id);

void svc_apps_cover_load_owner(svc_apps_cover_t *c);

svc_apps_cover_t *svc_apps_cover_request(const tinyrt_package_id_t *id,uint16_t edge);

esp_err_t svc_apps_cover_status_get(const svc_apps_cover_t *c,svc_apps_cover_status_t *out);

void svc_apps_cover_release(svc_apps_cover_t *c);

void svc_apps_release(svc_apps_request_t *r);

svc_apps_request_t *svc_apps_request_new(uint32_t kind, const void *data, uint32_t length, bool wait);

bool svc_apps_rpc(svc_apps_request_t *r);

esp_err_t svc_apps_as_esp(tinyrt_status_t e);

esp_err_t svc_apps_sink_call(uint32_t kind, const void *p, uint32_t size);

esp_err_t svc_apps_sink_begin(void *c, uint32_t total);

esp_err_t svc_apps_sink_write(void *c, const void *p, size_t size);

esp_err_t svc_apps_sink_finish(void *c);

void svc_apps_sink_abort(void *c);

const ble_ota_sink_t *svc_apps_sink(void);

uint16_t svc_apps_management(void *c, uint8_t op, const uint8_t *p, uint16_t size, uint8_t *out,
                           uint16_t *outsize);

esp_err_t svc_apps_management_configure(void);

esp_err_t svc_apps_pairing_open(void);

esp_err_t svc_apps_connection_get(svc_apps_connection_t *out);

bool svc_apps_worker_bootstrap(void);

void *svc_apps_worker(void *unused);

extern svc_apps_cover_t *svc_apps_cover_cache[6];
extern unsigned svc_apps_cover_cache_count;
extern uint32_t svc_apps_cover_cache_bytes;
