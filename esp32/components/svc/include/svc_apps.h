#pragma once
#include "svc_transfer.h"
#include "esp_err.h"
#include "sdkconfig.h"
#include "tinyrt_runtime.h"
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
void svc_apps_brightness_poll(void);
bool svc_apps_screen_idle_allowed(int battery_pct,bool powered);
typedef enum {SVC_APPS_DISABLED=0,SVC_APPS_READY,SVC_APPS_STARTING,SVC_APPS_RUNNING,SVC_APPS_INSTALLING,SVC_APPS_FAILED} svc_apps_state_t;
/* UI 只解释稳定的通知类型，内部错误文本不直接显示给用户。 */
typedef enum {SVC_APPS_NOTICE_NONE=0,SVC_APPS_NOTICE_RECOVERED,SVC_APPS_NOTICE_QUARANTINED} svc_apps_notice_t;
typedef struct {
    bool ready;
    svc_apps_state_t state;
    uint32_t session,count;
    tinyrt_status_t error;
    tinyrt_package_fallback_t fallback_reason;
    svc_apps_notice_t notice;
    char error_text[128];
    tinyrt_package_metadata_t apps[TINYRT_STORE_MAX_APPS];
} svc_apps_snapshot_t;
/* Frequent UI/lifecycle polling must not copy the entire installed catalog. */
typedef struct {
    bool ready;
    svc_apps_state_t state;
    uint32_t session;
    tinyrt_status_t error;
    tinyrt_package_fallback_t fallback_reason;
    svc_apps_notice_t notice;
    uint32_t exited_session; /* Guest requested normal exit and its stop succeeded. */
} svc_apps_status_t;
/* Init from serial startup; logical viewport dimensions supplied by host. */
esp_err_t svc_apps_init(int32_t width,int32_t height);
/* UI-safe: bounded memory snapshot only, no Flash or guest execution. */
esp_err_t svc_apps_snapshot_get(svc_apps_snapshot_t *);
/* Large catalog buffers belong in external RAM, not native stacks or SRAM BSS.
 * Callers own the returned buffer and release it with snapshot_free. */
svc_apps_snapshot_t *svc_apps_snapshot_alloc(void);
void svc_apps_snapshot_free(svc_apps_snapshot_t *);
esp_err_t svc_apps_status_get(svc_apps_status_t *);
typedef struct {
    uint32_t request_id;
    bool pending;
    tinyrt_status_t result;
} svc_apps_uninstall_status_t;
/* Local UI queues an exact-identity removal; status is matched by request_id.
 * Completion may outlive the page. A second pending request is rejected. */
esp_err_t svc_apps_uninstall(const tinyrt_package_id_t *, uint32_t *request_id);
esp_err_t svc_apps_uninstall_status_get(svc_apps_uninstall_status_t *);
esp_err_t svc_apps_launch(const tinyrt_package_id_t *,uint32_t *session);
/* Nonblocking stop. A stale nonzero session cannot stop a newer app. 0=all. */
void svc_apps_stop(uint32_t session);
esp_err_t svc_apps_touch(uint32_t session,int32_t x,int32_t y);
/* Optional pointer stream: PRESS=3/MOVE=4/RELEASE=1/CANCEL=5. No allocation;
 * motion coalesces and overflow cancels the gesture. Legacy apps see release. */
esp_err_t svc_apps_input(uint32_t session,int32_t kind,int32_t x,int32_t y);
/* KEY1 独立接管；订阅 POWER 不改变返回大厅的按键。 */
bool svc_apps_user_key_owned(void);
/* 按键任务送入 POWER 消抖边沿，只有已订阅的前台会话接收完成的单击、双击。 */
void svc_apps_power_key(bool pressed);
/* Edge delivery is session-scoped and requires a working physical escape key. */
bool svc_apps_edge_owned(uint32_t session);
/* Accessory gamepad full state, Guest kind 8. sticks=LX|LY<<8|RX<<16|RY<<24 (int8 each),
 * triggers_flags=LT|RT<<8|flags<<16, flags bit0 CONNECTED; HOME/reserved bits must be clear.
 * Queued only while the running app subscribed 0x100; the latest state is replayed
 * when a later app subscribes. Buttons held across an app switch stay masked until released. */
esp_err_t svc_apps_gamepad(uint32_t buttons,int32_t sticks,int32_t triggers_flags);
/* Queue-to-Guest delivery latency since boot, for bench diagnostics. */
#if CONFIG_MAGIE_EEDB
/* Development firmware only: replace IMU samples sent to MOTION subscribers (mg, +/-16000). */
esp_err_t svc_apps_motion_override(bool enabled,int32_t x,int32_t y,int32_t z);
#endif
esp_err_t svc_apps_frame_get(uint32_t session,uint32_t after_sequence,tinyrt_frame_t *,uint32_t *sequence);
/* 帧和可选包内字体在归还前有效，包括应用被停止或替换之后。
 * 一次只允许借用一帧；绘制结束后原样传给 release。 */
struct app_font;
typedef struct {
    const tinyrt_frame_t *frame;
    uint32_t session, sequence, token;
    const struct app_font *font;
} svc_apps_frame_lease_t;
esp_err_t svc_apps_frame_acquire(uint32_t session,uint32_t after_sequence,svc_apps_frame_lease_t *);
esp_err_t svc_apps_frame_release(svc_apps_frame_lease_t *);
/* Physical UI pairing action. The service owns BLE lifetime, not this page. */
esp_err_t svc_apps_pairing_open(void);
typedef struct {bool bonded,connected,authenticated,pairing_open,passkey_visible;uint32_t passkey;} svc_apps_connection_t;
esp_err_t svc_apps_connection_get(svc_apps_connection_t *);

typedef enum {
    SVC_APPS_RECEIVE_IDLE=0, SVC_APPS_RECEIVE_WAITING,
    SVC_APPS_RECEIVE_DATA, SVC_APPS_RECEIVE_VERIFYING,
    SVC_APPS_RECEIVE_SUCCESS, SVC_APPS_RECEIVE_FAILED,
    SVC_APPS_RECEIVE_INTERRUPTED
} svc_apps_receive_state_t;
typedef struct {
    bool listening;
    svc_transfer_channel_t transport;
    bool acknowledged; /* USB client received the exact committed identity. */
    bool queried; /* Client queried this exact committed result after FINISH. */
    svc_apps_receive_state_t state;
    uint32_t received, total;
    tinyrt_status_t error;
    tinyrt_package_id_t app;
} svc_apps_receive_status_t;
/* Local UI opens a package-only BLE/USB session. Close errors retain ownership so
 * the page can report failure and retry; neither call formats storage. */
esp_err_t svc_apps_receive_open(void);
esp_err_t svc_apps_receive_close(void);
esp_err_t svc_apps_receive_close_idle(void);
esp_err_t svc_apps_receive_status_get(svc_apps_receive_status_t *);

/* Hall read-only BLE mode: paired owners can inspect inventory or request an
 * operation; remote writes still require an exact on-device confirmation. */
esp_err_t svc_apps_management_open(void);
esp_err_t svc_apps_management_close(void);

typedef struct svc_apps_cover svc_apps_cover_t;
typedef struct {
    bool pending;
    tinyrt_status_t result;
    const uint8_t *pixels;
    uint32_t bytes;
    uint16_t width,height;
} svc_apps_cover_status_t;
/* Nonblocking request; a worker reference keeps storage alive if the page exits.
 * Keep the handle until LVGL images stop using the returned immutable pixels. */
svc_apps_cover_t *svc_apps_cover_request(const tinyrt_package_id_t *,uint16_t edge);
esp_err_t svc_apps_cover_status_get(const svc_apps_cover_t *,svc_apps_cover_status_t *);
void svc_apps_cover_release(svc_apps_cover_t *);

/* UI requests the installed identity's verified TRFNT001 on the app worker.
 * A completed request may have no font. The pointer is borrowed until release;
 * separate requests can outlive a page, an app session or a package update. */
typedef struct svc_apps_title_font svc_apps_title_font_t;
svc_apps_title_font_t *svc_apps_title_font_request(const tinyrt_package_id_t *);
esp_err_t svc_apps_title_font_status_get(const svc_apps_title_font_t *,bool *pending,const struct app_font **font);
void svc_apps_title_font_release(svc_apps_title_font_t *);

typedef enum {SVC_APPS_MOBILE_DELETE=1,SVC_APPS_MOBILE_INSTALL=2} svc_apps_mobile_kind_t;
typedef enum {
    SVC_APPS_MOBILE_NONE=0,SVC_APPS_MOBILE_WAITING=1,
    SVC_APPS_MOBILE_PROCESSING=2,SVC_APPS_MOBILE_DONE=3,
    SVC_APPS_MOBILE_CANCELLED=4,SVC_APPS_MOBILE_TIMED_OUT=5
} svc_apps_mobile_state_t;
typedef struct {
    bool permissions_known;
    uint32_t permissions;
    uint32_t token,expires_at_ms,package_size;
    svc_apps_mobile_kind_t kind;
    svc_apps_mobile_state_t state;
    tinyrt_status_t result;
    tinyrt_package_id_t app;
    char title[64];
    char localized_titles[3][64];
} svc_apps_mobile_request_t;
esp_err_t svc_apps_mobile_request_get(svc_apps_mobile_request_t *);
esp_err_t svc_apps_mobile_respond(uint32_t token,bool allow);

esp_err_t svc_apps_pairing_close(void);
esp_err_t svc_apps_pairing_begin(bool replace);
/* 本地确认后删除配对记录，结束时不打开配对窗口。传输中返回 ESP_ERR_INVALID_STATE。 */
esp_err_t svc_apps_pairing_forget(void);
#ifdef __cplusplus
}
#endif
