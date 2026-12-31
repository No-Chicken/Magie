#include "svc_apps_state.h"
#include "bsp_button.h"
#include "svc_apps_install.h"
#include "svc_apps_input_queue.h"
#include "svc_apps_gamepad_queue.h"
#include "svc_accessory.h"
#include "svc_accessory_text.h"
#include "svc_apps_text.h"
#include "svc_link.h"
#include "svc_usb_input.h"
#include "svc_apps_device.h"
#include "svc_apps_mic_internal.h"
#include "app_frame.h"
#include "app_perf.h"
#include "app_bridge.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "svc_apps_recovery.h"
#include "psa/crypto.h"
#include "svc_power.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "svc_apps";

svc_apps_snapshot_t *svc_apps_live_snapshot;
static uint32_t svc_apps_desired_session, svc_apps_session_counter;
static svc_apps_worker_session_t running;
static svc_apps_input_queue_t svc_apps_input_queue;
static svc_apps_pad_queue_t svc_apps_pad_queue;
static atomic_bool svc_apps_pad_subscribed_flag, svc_apps_key_owned_flag;
/* 按键任务记录消抖边沿，worker 取走已完成的手势。显示阻塞时仍按实际按键时间分类。 */
typedef struct {
    uint32_t session;
    bool down;
    int64_t pressed_us, deadline_us;
    uint8_t ready[4], count;
} power_key_t;
static power_key_t power_key;
/* Only the worker calls into Guest. Complete an exit after its callback unwinds. */
static bool guest_exit_requested;
static uint32_t exited_session; /* Protected by svc_apps_lock. */
static atomic_uint edge_owner_session;
/* Worker-owned; the catalog, pages and guest session have independent lifetimes. */
static app_font_t *cached_font;
static tinyrt_package_id_t cached_font_id;

const svc_apps_worker_session_t *svc_apps_worker_session(void) { return &running; }

/* 只有 worker 改订阅。换应用、取消订阅时一并丢弃按住状态和排队中的手势。 */
static void power_key_subscribe(uint32_t session) {
    if (power_key.session == session) return;
    xSemaphoreTake(svc_apps_lock, portMAX_DELAY);
    power_key = (power_key_t){.session=session};
    xSemaphoreGive(svc_apps_lock);
}

/* init 和 event 都可以重配输入，切换 POWER 与 KEY1 时同步系统返回键归属。 */
static void sync_key_subscriptions(uint32_t session) {
    uint32_t inputs = tinyrt_manager_input_events(svc_apps_manager);
    atomic_store(&svc_apps_key_owned_flag, (inputs & 64u) != 0);
    power_key_subscribe((inputs & TINYRT_INPUT_POWER_KEY_MASK) ? session : 0);
    atomic_store(&edge_owner_session, tinyrt_manager_edge_owned(svc_apps_manager) ? session : 0);
}

static void power_key_record(uint8_t clicks) {
    if (power_key.count < sizeof(power_key.ready))
        power_key.ready[power_key.count++] = clicks;
    power_key.deadline_us = 0;
}

void svc_apps_power_key(bool pressed) {
    if (!svc_apps_lock) return;
    int64_t now = esp_timer_get_time();
    xSemaphoreTake(svc_apps_lock, portMAX_DELAY);
    if (power_key.session && power_key.session == svc_apps_desired_session && pressed != power_key.down) {
        power_key.down = pressed;
        if (pressed) {
            if (power_key.deadline_us && now >= power_key.deadline_us)
                power_key_record(TINYRT_POWER_CLICK);
            power_key.pressed_us = now;
        } else if (now - power_key.pressed_us < APP_BUTTON_LONG_PRESS_MS * 1000) {
            /* 等第二次松开才能排除长按，避免开关机手势变成双击。 */
            if (power_key.deadline_us) power_key_record(TINYRT_POWER_DOUBLE_CLICK);
            else power_key.deadline_us = now + APP_BUTTON_DOUBLE_CLICK_MS * 1000;
        }
    }
    xSemaphoreGive(svc_apps_lock);
}

static void deliver_power_key(void) {
    if (!power_key.session) return;
    uint8_t clicks = 0;
    xSemaphoreTake(svc_apps_lock, portMAX_DELAY);
    if (!power_key.down && power_key.deadline_us && esp_timer_get_time() >= power_key.deadline_us)
        power_key_record(TINYRT_POWER_CLICK);
    if (power_key.count) {
        clicks = power_key.ready[0];
        memmove(power_key.ready, power_key.ready + 1, --power_key.count);
    }
    xSemaphoreGive(svc_apps_lock);
    if (clicks) svc_apps_event_owner(TINYRT_POWER_KEY_EVENT, 2, clicks, 0);
}

void svc_apps_publish_boot(bool ready, bool recovered) {
    xSemaphoreTake(svc_apps_lock,portMAX_DELAY);
    svc_apps_live_snapshot->ready = ready;
    svc_apps_live_snapshot->notice = recovered ? SVC_APPS_NOTICE_RECOVERED : SVC_APPS_NOTICE_NONE;
    xSemaphoreGive(svc_apps_lock);
}

bool svc_apps_ready(void) {
    if (!svc_apps_lock) return false;
    xSemaphoreTake(svc_apps_lock,portMAX_DELAY);
    bool ready = svc_apps_live_snapshot->ready;
    xSemaphoreGive(svc_apps_lock);
    return ready;
}

esp_err_t svc_apps_catalog_admit_locked(const tinyrt_package_id_t *id) {
    if (!svc_apps_live_snapshot->ready || svc_apps_live_snapshot->state == SVC_APPS_INSTALLING) return ESP_ERR_INVALID_STATE;
    for (uint32_t i = 0; i < svc_apps_live_snapshot->count; ++i)
        if (!memcmp(&svc_apps_live_snapshot->apps[i].app.id,id,sizeof(*id))) return ESP_OK;
    return ESP_ERR_NOT_FOUND;
}

uint32_t svc_apps_desired(void) {
    uint32_t n;
    xSemaphoreTake(svc_apps_lock, portMAX_DELAY);
    n = svc_apps_desired_session;
    xSemaphoreGive(svc_apps_lock);
    return n;
}

void svc_apps_text_activate(uint32_t session) {
    xSemaphoreTake(svc_apps_lock, portMAX_DELAY);
    if (session && svc_apps_desired_session == session)
        svc_apps_text_session(true);
    xSemaphoreGive(svc_apps_lock);
}

void svc_apps_state(svc_apps_state_t value, tinyrt_status_t error) {
    xSemaphoreTake(svc_apps_lock, portMAX_DELAY);
    bool changed = svc_apps_live_snapshot->state != value || svc_apps_live_snapshot->error != error;
    svc_apps_live_snapshot->state = value;
    svc_apps_live_snapshot->error = error;
    const char *msg =
        error == TINYRT_OK ? "" : (svc_apps_manager ? tinyrt_manager_error(svc_apps_manager) : "initialization failed");
    snprintf(svc_apps_live_snapshot->error_text, sizeof(svc_apps_live_snapshot->error_text), "%s",
             msg && *msg ? msg : (error == TINYRT_OK ? "" : "operation failed"));
    xSemaphoreGive(svc_apps_lock);
    if (changed) svc_power_wake();
}

tinyrt_status_t svc_apps_stop_owner(void) {
    power_key_subscribe(0);
    svc_apps_text_session(false);
    svc_link_end_session(0);
    svc_accessory_clear_prompts();
    /* 结束 Type-C 输入模式：松开按键并撤销字段，下一个应用从空白开始。 */
    svc_usb_input_session(false);
    svc_usb_input_clear_prompts();
    svc_apps_mic_guest_allowed(false);
    tinyrt_status_t result = svc_apps_manager ? tinyrt_manager_stop(svc_apps_manager) : TINYRT_OK;
    svc_apps_device_reset();
    tinyrt_status_t recovery_status = svc_apps_recovery_finish();
    if (result == TINYRT_OK) result = recovery_status;
    if (result != TINYRT_OK)
        ESP_LOGE(TAG, "stop checkpoint failed status=%d error=%s", result, tinyrt_manager_error(svc_apps_manager));
    svc_accessory_guest_session(false);
    running.session = 0;
    running.publish_pending = false;
    guest_exit_requested = false;
    atomic_store(&edge_owner_session, 0);
    atomic_store(&svc_apps_key_owned_flag, false);
    atomic_store(&svc_apps_pad_subscribed_flag, false);
    running.permissions = 0;
    running.fallback = TINYRT_PACKAGE_FALLBACK_NONE;
    app_frame_clear();
#if CONFIG_TINYRT_PERFORMANCE
    ESP_LOGI("APP_MEMORY","stop_status=%d used=%u peak=%u",result,
             (unsigned)tinyrt_manager_memory_used(svc_apps_manager),(unsigned)tinyrt_manager_memory_peak(svc_apps_manager));
#endif
    xSemaphoreTake(svc_apps_lock, portMAX_DELAY);
    svc_apps_live_snapshot->session = svc_apps_desired_session;
    svc_apps_live_snapshot->fallback_reason = TINYRT_PACKAGE_FALLBACK_NONE;
    xSemaphoreGive(svc_apps_lock);
    return result;
}

tinyrt_status_t svc_apps_refresh(void) {
    tinyrt_package_metadata_t apps[TINYRT_STORE_MAX_APPS];
    uint32_t count = 0;
    tinyrt_status_t e = tinyrt_manager_list(svc_apps_manager, apps, &count);
    app_font_release(cached_font);
    cached_font = NULL;
    xSemaphoreTake(svc_apps_lock, portMAX_DELAY);
    memset(svc_apps_live_snapshot->apps, 0, sizeof(svc_apps_live_snapshot->apps));
    svc_apps_live_snapshot->count = 0;
    if (e == TINYRT_OK) {
        memcpy(svc_apps_live_snapshot->apps, apps, count * sizeof(*apps));
        svc_apps_live_snapshot->count = count;
    }
    xSemaphoreGive(svc_apps_lock);
    if (e != TINYRT_OK)
        svc_apps_state(SVC_APPS_FAILED, e);
    else svc_power_wake();
    return e;
}

uint32_t svc_apps_next_session(void) {
    xSemaphoreTake(svc_apps_lock, portMAX_DELAY);
    svc_apps_mic_guest_allowed(false);
    if (++svc_apps_session_counter == 0)
        ++svc_apps_session_counter;
    svc_apps_desired_session = svc_apps_session_counter;
    svc_apps_live_snapshot->session = svc_apps_session_counter;
    uint32_t n = svc_apps_session_counter;
    exited_session = 0;
    xSemaphoreGive(svc_apps_lock);
    svc_power_wake();
    return n;
}

void svc_apps_invalidate_session(void) {
    xSemaphoreTake(svc_apps_lock, portMAX_DELAY);
    svc_apps_mic_guest_allowed(false);
    svc_apps_desired_session = 0;
    svc_apps_live_snapshot->session = 0;
    xSemaphoreGive(svc_apps_lock);
}

/* 会话变更与帧发布在同一短锁内线性化；持锁期间只操作内存。 */
bool svc_apps_session_state(uint32_t session, svc_apps_state_t value, tinyrt_status_t error) {
    xSemaphoreTake(svc_apps_lock, portMAX_DELAY);
    bool current = svc_apps_desired_session == session;
    bool changed = current && (svc_apps_live_snapshot->session != session ||
                               svc_apps_live_snapshot->state != value || svc_apps_live_snapshot->error != error);
    if (current) {
        svc_apps_live_snapshot->session = session;
        svc_apps_live_snapshot->state = value;
        svc_apps_live_snapshot->error = error;
        if (value == SVC_APPS_STARTING) {
            svc_apps_live_snapshot->notice = SVC_APPS_NOTICE_NONE;
            svc_apps_mic_guest_allowed(true);
        }
        const char *msg = error == TINYRT_OK ? "" : tinyrt_manager_error(svc_apps_manager);
        snprintf(svc_apps_live_snapshot->error_text, sizeof(svc_apps_live_snapshot->error_text), "%s",
                 msg && *msg ? msg : (error == TINYRT_OK ? "" : "application request failed"));
    }
    xSemaphoreGive(svc_apps_lock);
    if (changed) svc_power_wake();
    return current;
}

bool svc_apps_publish_current(uint32_t session, tinyrt_frame_t **frame) {
    xSemaphoreTake(svc_apps_lock, portMAX_DELAY);
    bool current = svc_apps_desired_session == session;
    bool changed = current && (svc_apps_live_snapshot->session != session ||
                               svc_apps_live_snapshot->state != SVC_APPS_RUNNING);
    bool frame_published = false;
    if (current) {
        if ((*frame)->count) {
            esp_err_t result = app_frame_publish_swap(session, frame);
            frame_published = result == ESP_OK;
            running.publish_pending = result == ESP_ERR_INVALID_STATE;
        }
        svc_apps_live_snapshot->session = session;
        svc_apps_live_snapshot->state = SVC_APPS_RUNNING;
        svc_apps_live_snapshot->fallback_reason = running.fallback;
        svc_apps_live_snapshot->error = TINYRT_OK;
        svc_apps_live_snapshot->error_text[0] = 0;
    }
    xSemaphoreGive(svc_apps_lock);
    /* UI takes service locks while holding LVGL. Never notify under our lock. */
    if (changed) svc_power_wake();
    if (frame_published && app_frame_notification_claim() &&
        app_event_post(APP_EVT_APP_FRAME_READY, NULL, 0) != ESP_OK)
        app_frame_notification_clear();
    return current;
}

tinyrt_status_t svc_apps_font_read_owner(const tinyrt_package_id_t *id, app_font_t **out)
{
    *out = NULL;
    tinyrt_package_font_t metadata;
    tinyrt_status_t result = tinyrt_manager_font_query(svc_apps_manager, id, &metadata);
    if (result == TINYRT_NOT_FOUND) return TINYRT_OK;
    if (result != TINYRT_OK) return result;
    if (cached_font && !memcmp(id, &cached_font_id, sizeof(*id))) {
        app_font_retain(cached_font);
        *out = cached_font;
        return TINYRT_OK;
    }
    uint8_t *bytes;
    app_font_t *font = app_font_alloc(metadata.size, &bytes);
    if (!font) return TINYRT_NO_MEMORY;
    for (uint32_t offset = 0; result == TINYRT_OK && offset < metadata.size;) {
        uint32_t count = metadata.size - offset;
        if (count > 4096u) count = 4096u;
        result = tinyrt_manager_font_read(svc_apps_manager, id, offset, bytes + offset, count);
        offset += count;
    }
    if (result == TINYRT_OK) {
        uint8_t digest[32];
        size_t length = 0;
        if (psa_hash_compute(PSA_ALG_SHA_256, bytes, metadata.size, digest,
                sizeof(digest), &length) != PSA_SUCCESS || length != sizeof(digest))
            result = TINYRT_IO_ERROR;
        else if (memcmp(digest, metadata.sha256, sizeof(digest)) != 0)
            result = TINYRT_VERIFY_FAILED;
    }
    if (result != TINYRT_OK) {
        app_font_release(font);
        return result;
    }
    /* Keep at most one 128 KiB PSRAM allocation after the last reader leaves.
     * Larger valid fonts work for the lifetime of their requesting page/session. */
    if (metadata.size <= 128u * 1024u) {
        app_font_release(cached_font);
        cached_font = font;
        cached_font_id = *id;
        app_font_retain(font);
    }
    *out = font;
    return TINYRT_OK;
}

/* Must finish before guest init() can call text_measure. */
static tinyrt_status_t load_session_font(const tinyrt_package_id_t *id)
{
    app_font_t *font;
    tinyrt_status_t result = svc_apps_font_read_owner(id, &font);
    if (result == TINYRT_OK && font) {
        app_frame_set_font(font);
        svc_apps_device_set_font(font);
    }
    app_font_release(font);
    return result;
}

static tinyrt_status_t svc_apps_start_owner(const tinyrt_package_id_t *id, uint32_t session) {
    if (svc_apps_install_phase() == SVC_APPS_INSTALL_RECEIVING)
        return TINYRT_BUSY;
    tinyrt_app_info_t checked;
    tinyrt_status_t valid = tinyrt_manager_query(svc_apps_manager, id, &checked);
    if (valid != TINYRT_OK)
        return valid;
#if CONFIG_TINYRT_REQUIRE_AOT
    tinyrt_package_metadata_t *native_apps=calloc(TINYRT_STORE_MAX_APPS,sizeof(*native_apps));
    if(!native_apps)return TINYRT_NO_MEMORY;
    uint32_t native_count=0;
    valid=tinyrt_manager_list(svc_apps_manager,native_apps,&native_count);
    if(valid==TINYRT_OK) {
        valid=TINYRT_NOT_FOUND;
        for(uint32_t i=0;i<native_count;i++)
            if(!memcmp(&native_apps[i].app.id,id,sizeof(*id))) {
                valid=native_apps[i].execution_kind==TINYRT_PACKAGE_EXEC_AOT
                    ? TINYRT_OK : TINYRT_VERIFY_FAILED;
                break;
            }
    }
    free(native_apps);
    if(valid!=TINYRT_OK) {
        ESP_LOGW(TAG,"compatible AOT required for app=%s status=%d",id->app_id,valid);
        return valid;
    }
#endif
    if (svc_apps_desired() != session)
        return TINYRT_BUSY;
    tinyrt_status_t stop_status = svc_apps_stop_owner();
    if (stop_status != TINYRT_OK)
        return stop_status;
    if (!svc_apps_session_state(session, SVC_APPS_STARTING, TINYRT_OK))
        return TINYRT_BUSY;
    tinyrt_status_t e = load_session_font(id);
    if (e != TINYRT_OK) return e;
    svc_apps_device_set_app(id);
    /* Guest 的 init 可以发布提示或开启输入，需要先准备所属会话。 */
    bool remote_input = false;
    xSemaphoreTake(svc_apps_lock, portMAX_DELAY);
    for (uint32_t i = 0; i < svc_apps_live_snapshot->count; ++i) {
        const tinyrt_package_metadata_t *m = &svc_apps_live_snapshot->apps[i];
        if (!memcmp(&m->app.id, id, sizeof(*id))) {
            remote_input = (m->policy.permissions & TINYRT_PERMISSION_REMOTE_INPUT) != 0;
            break;
        }
    }
    xSemaphoreGive(svc_apps_lock);
    if (remote_input) {
        svc_accessory_begin_text_session(session);
        svc_link_set_session(session);
        if (svc_apps_desired() != session) {
            svc_apps_stop_owner();
            return TINYRT_BUSY;
        }
    }
    svc_accessory_guest_session(true);
    e = svc_apps_recovery_begin(id);
    if (e == TINYRT_OK)
        e = tinyrt_manager_start(svc_apps_manager, id, svc_apps_viewport_w, svc_apps_viewport_h, svc_apps_work_frame);
    if (e != TINYRT_OK) {
        ESP_LOGE(TAG, "start failed status=%d error=%s", e, tinyrt_manager_error(svc_apps_manager));
        svc_apps_stop_owner();
    }
    /* Starting may quarantine this package or a damaged sibling. Publish the
     * verified catalog even on failure, without replacing the launch error or
     * the state of a newer session. Keep the last catalog if lookup fails. */
    tinyrt_package_metadata_t apps[TINYRT_STORE_MAX_APPS];
    uint32_t count = 0;
    tinyrt_status_t catalog_status = tinyrt_manager_list(svc_apps_manager, apps, &count);
    if (catalog_status == TINYRT_OK) {
        xSemaphoreTake(svc_apps_lock, portMAX_DELAY);
        memset(svc_apps_live_snapshot->apps, 0, sizeof(svc_apps_live_snapshot->apps));
        memcpy(svc_apps_live_snapshot->apps, apps, count * sizeof(*apps));
        svc_apps_live_snapshot->count = count;
        xSemaphoreGive(svc_apps_lock);
    }
    if (e != TINYRT_OK)
        return e;
    if (svc_apps_desired() != session) {
        svc_apps_stop_owner();
        return TINYRT_BUSY;
    }
    e = catalog_status;
    bool found = false;
    if (e == TINYRT_OK)
        for (uint32_t i = 0; i < count; i++)
            if (!memcmp(&apps[i].app.id, id, sizeof(*id))) {
                running.permissions = apps[i].policy.permissions;
                running.fallback = apps[i].fallback_reason;
                found = true;
                break;
            }
    if (!found) {
        e = e == TINYRT_OK ? TINYRT_NOT_FOUND : e;
        ESP_LOGE(TAG, "start metadata failed status=%d error=%s", e, tinyrt_manager_error(svc_apps_manager));
        svc_apps_stop_owner();
        return e;
    }
    if (!(running.permissions & TINYRT_PERMISSION_ACCESSORY)) svc_accessory_guest_session(false);
    running.session = session;
    /* 应用 init 发布的字段已保存；此后 Type-C 主机才能握手并投递输入。 */
    svc_usb_input_session(true);
    sync_key_subscriptions(session);
    atomic_store(&svc_apps_pad_subscribed_flag, (tinyrt_manager_input_events(svc_apps_manager) & 256u) != 0);
    if (!svc_apps_publish_current(session, &svc_apps_work_frame)) {
        svc_apps_stop_owner();
        return TINYRT_BUSY;
    }
    ESP_LOGI(TAG, "running session=%lu app=%s version=%lu", (unsigned long)session, id->app_id,
             (unsigned long)id->version);
    return TINYRT_OK;
}

tinyrt_status_t svc_apps_launch_current(const tinyrt_package_id_t *id, uint32_t session) {
    tinyrt_status_t e = svc_apps_start_owner(id, session);
    if (e != TINYRT_OK)
        svc_apps_session_state(session, svc_apps_install_phase() == SVC_APPS_INSTALL_RECEIVING ? SVC_APPS_INSTALLING : SVC_APPS_FAILED, e);
    if (e == TINYRT_VERIFY_FAILED && svc_apps_recovery_blocked(id)) {
        xSemaphoreTake(svc_apps_lock, portMAX_DELAY);
        if (svc_apps_desired_session == session) {
            svc_apps_live_snapshot->notice = SVC_APPS_NOTICE_QUARANTINED;
            snprintf(svc_apps_live_snapshot->error_text, sizeof(svc_apps_live_snapshot->error_text),
                     "This version was disabled after an execution fault. Install an updated version.");
        }
        xSemaphoreGive(svc_apps_lock);
    }
    return e;
}

void svc_apps_event_owner(int32_t kind, int32_t x, int32_t y, int32_t arg) {
    if (!running.session || running.session != svc_apps_desired())
        return;
    if (running.publish_pending) {
        (void)svc_apps_publish_current(running.session, &svc_apps_work_frame);
        if (running.publish_pending) return;
    }
    uint32_t permission;
    switch (kind) {
        case 1: case 3: case 4: case 5: case 6: case 8: case TINYRT_POWER_KEY_EVENT:
            permission = TINYRT_PERMISSION_INPUT; break;
        case 2: case 12:
            permission = TINYRT_PERMISSION_CLOCK; break;
        case 7:
            permission = TINYRT_PERMISSION_INPUT | TINYRT_PERMISSION_SENSOR; break;
        case 13: permission = TINYRT_PERMISSION_ACCESSORY; break;
        case 14: case 15: case 16: permission = TINYRT_PERMISSION_REMOTE_INPUT; break;
        case 9: permission = TINYRT_PERMISSION_MIC; break;
        case 10: case 11:
            permission = TINYRT_PERMISSION_SENSOR; break;
        default: return;
    }
    if (!(running.permissions & permission)) return;
    if (((kind >= 3 && kind < 13) || kind == TINYRT_POWER_KEY_EVENT) &&
        !(tinyrt_manager_input_events(svc_apps_manager) & (1u << kind))) return;
    uint32_t session = running.session;
    int64_t callback_started = app_perf_now();
    tinyrt_status_t e = tinyrt_manager_event(svc_apps_manager, kind, x, y, arg, svc_apps_work_frame);
    app_perf_sample(APP_PERF_CALLBACK,callback_started,0);
    if (e != TINYRT_OK) {
        ESP_LOGE(TAG, "event failed status=%d error=%s", e, tinyrt_manager_error(svc_apps_manager));
        svc_apps_stop_owner();
        svc_apps_session_state(session, SVC_APPS_FAILED, e);
        return;
    }
    if (guest_exit_requested) {
        e = svc_apps_stop_owner();
        if (e != TINYRT_OK) {
            svc_apps_session_state(session, SVC_APPS_FAILED, e);
            return;
        }
        xSemaphoreTake(svc_apps_lock, portMAX_DELAY);
        if (svc_apps_desired_session == session) {
            svc_apps_desired_session = 0;
            svc_apps_live_snapshot->session = 0;
            svc_apps_live_snapshot->state = SVC_APPS_READY;
            exited_session = session;
        }
        xSemaphoreGive(svc_apps_lock);
        svc_power_wake();
        return;
    }
    sync_key_subscriptions(session);
    if (svc_apps_work_frame->count) (void)svc_apps_publish_current(session, &svc_apps_work_frame);
}

int32_t svc_apps_guest_exit(void) {
    if (!running.session || running.session != svc_apps_desired()) return -1;
    guest_exit_requested = true;
    return 0;
}

bool svc_apps_edge_owned(uint32_t session) {
    return session && atomic_load(&edge_owner_session) == session && bsp_button_user_available();
}

esp_err_t svc_apps_snapshot_get(svc_apps_snapshot_t *out) {
    if (!out)
        return ESP_ERR_INVALID_ARG;
    if (!svc_apps_lock) {
        memset(out, 0, sizeof(*out));
        return ESP_OK;
    }
    xSemaphoreTake(svc_apps_lock, portMAX_DELAY);
    *out = *svc_apps_live_snapshot;
    xSemaphoreGive(svc_apps_lock);
    return ESP_OK;
}

bool svc_apps_inputs_pending(void) {
    xSemaphoreTake(svc_apps_lock,portMAX_DELAY);
    bool pending = svc_apps_input_queue.count || svc_apps_pad_queue.count || power_key.count;
    xSemaphoreGive(svc_apps_lock);
    return pending;
}

void svc_apps_deliver_inputs(uint32_t *pad_session) {
    /* Short queue lock only; Guest execution remains on this owner thread.
     * Bound each batch so pointer traffic cannot starve clock events. */
    for(unsigned i=0;i<2;i++) {
        svc_apps_input_t input;
        xSemaphoreTake(svc_apps_lock,portMAX_DELAY);
        bool available=svc_apps_input_pop(&svc_apps_input_queue,&input);
        xSemaphoreGive(svc_apps_lock);
        if(!available)break;
        if(input.session==running.session)svc_apps_event_owner(input.kind,input.x,input.y,0);
        if(running.publish_pending)break;
    }
    /* Keep remaining gesture and physical-key edges queued until the
     * dependent frame has reached the UI; do not advance key history. */
    if(running.publish_pending) return;
    deliver_power_key();
    if(running.publish_pending) return;
    /* 外设手柄：新会话先补发当前状态并屏蔽仍按住的键，再按序投递。 */
    if (*pad_session != running.session) {
        *pad_session = running.session;
        svc_apps_pad_t replay;
        bool subscribed=*pad_session && atomic_load(&svc_apps_pad_subscribed_flag);
        xSemaphoreTake(svc_apps_lock,portMAX_DELAY);
        bool deliver=svc_apps_pad_begin(&svc_apps_pad_queue,subscribed,&replay);
        xSemaphoreGive(svc_apps_lock);
        if (deliver) svc_apps_event_owner(8,(int32_t)replay.buttons,replay.sticks,replay.arg);
    }
    for(unsigned i=0;i<2 && !running.publish_pending;i++) {
        svc_apps_pad_t pad;
        xSemaphoreTake(svc_apps_lock,portMAX_DELAY);
        bool available=svc_apps_pad_pop(&svc_apps_pad_queue,&pad);
        xSemaphoreGive(svc_apps_lock);
        if(!available)break;
        svc_apps_event_owner(8,(int32_t)pad.buttons,pad.sticks,pad.arg);
    }
}

esp_err_t svc_apps_status_get(svc_apps_status_t *out) {
    if (!out) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));
    if (!svc_apps_lock) return ESP_OK;
    xSemaphoreTake(svc_apps_lock, portMAX_DELAY);
    out->ready = svc_apps_live_snapshot->ready;
    out->state = svc_apps_live_snapshot->state;
    out->session = svc_apps_live_snapshot->session;
    out->error = svc_apps_live_snapshot->error;
    out->fallback_reason = svc_apps_live_snapshot->fallback_reason;
    out->notice = svc_apps_live_snapshot->notice;
    out->exited_session = exited_session;
    xSemaphoreGive(svc_apps_lock);
    return ESP_OK;
}

esp_err_t svc_apps_launch(const tinyrt_package_id_t *id, uint32_t *session) {
    if (!id || !session || !svc_apps_queue || !svc_apps_ready())
        return ESP_ERR_INVALID_ARG;
    svc_apps_request_t *r = svc_apps_request_new(CMD_LAUNCH, id, sizeof(*id), false);
    if (!r)
        return ESP_ERR_NO_MEM;
    xSemaphoreTake(svc_apps_lock, portMAX_DELAY);
    esp_err_t admissible = svc_apps_catalog_admit_locked(id);
    if (admissible != ESP_OK) {
        xSemaphoreGive(svc_apps_lock);
        svc_apps_release(r);
        return admissible;
    }
    uint32_t old = svc_apps_desired_session;
    if (++svc_apps_session_counter == 0)
        ++svc_apps_session_counter;
    r->session = svc_apps_session_counter;
    svc_apps_desired_session = r->session;
    svc_apps_live_snapshot->session = r->session;
    uint32_t token = r->session;
    if (xQueueSend(svc_apps_queue, &r, 0) != pdTRUE) {
        svc_apps_desired_session = old;
        svc_apps_live_snapshot->session = old;
        xSemaphoreGive(svc_apps_lock);
        svc_apps_release(r);
        return ESP_ERR_TIMEOUT;
    }
    *session = token;
    exited_session = 0;
    if (old) {
        svc_apps_mic_guest_allowed(false);
        svc_apps_text_session(false);
    }
    xSemaphoreGive(svc_apps_lock);
    if (old) svc_link_end_session(old);
    return ESP_OK;
}

void svc_apps_stop(uint32_t session) {
    if (!svc_apps_lock)
        return;
    xSemaphoreTake(svc_apps_lock, portMAX_DELAY);
    ESP_LOGI(TAG, "stop requested=%lu desired=%lu", (unsigned long)session, (unsigned long)svc_apps_desired_session);
    uint32_t closing = 0;
    if (!session || svc_apps_desired_session == session) {
        closing = svc_apps_desired_session;
        svc_apps_text_session(false);
        svc_apps_mic_guest_allowed(false);
        svc_apps_desired_session = 0;
        svc_apps_live_snapshot->session = 0;
    }
    xSemaphoreGive(svc_apps_lock);
    /* 页面释放后可立即进入 OTA；旧页面只能关闭自己的输入链路。 */
    if (closing) svc_link_end_session(closing);
}

esp_err_t svc_apps_touch(uint32_t session, int32_t x, int32_t y) {
    if (!svc_apps_queue || !session || svc_apps_desired() != session)
        return ESP_ERR_INVALID_STATE;
    svc_apps_request_t *r = svc_apps_request_new(CMD_TOUCH, NULL, 0, false);
    if (!r)
        return ESP_ERR_NO_MEM;
    r->session = session;
    r->x = x;
    r->y = y;
    if (xQueueSend(svc_apps_queue, &r, 0) != pdTRUE) {
        svc_apps_release(r);
        return ESP_ERR_TIMEOUT;
    }
    return ESP_OK;
}

esp_err_t svc_apps_input(uint32_t session,int32_t kind,int32_t x,int32_t y) {
    if(!svc_apps_lock||!session||(kind!=1&&kind!=3&&kind!=4&&kind!=5&&kind!=6))return ESP_ERR_INVALID_ARG;
    if(kind==6 && (x!=1||(y!=0&&y!=1)))return ESP_ERR_INVALID_ARG;
    if(kind!=5&&kind!=6&&(x<0||y<0||x>=svc_apps_viewport_w||y>=svc_apps_viewport_h))return ESP_ERR_INVALID_ARG;
    xSemaphoreTake(svc_apps_lock,portMAX_DELAY);
    esp_err_t result=ESP_ERR_INVALID_STATE;
    bool wake=false;
    bool empty=svc_apps_input_queue.count==0;
    if(svc_apps_desired_session==session)
        result=svc_apps_input_push(&svc_apps_input_queue,session,kind,x,y)?ESP_OK:ESP_ERR_TIMEOUT;
    wake=empty&&svc_apps_input_queue.count!=0;
    xSemaphoreGive(svc_apps_lock);
    if(wake){svc_apps_request_t *signal=NULL;(void)xQueueSend(svc_apps_queue,&signal,0);}
    return result;
}

bool svc_apps_user_key_owned(void) { return atomic_load(&svc_apps_key_owned_flag); }

esp_err_t svc_apps_gamepad(uint32_t buttons,int32_t sticks,int32_t triggers_flags) {
    if(!svc_apps_lock)return ESP_ERR_INVALID_STATE;
    /* HOME 与保留位由外设服务剥离；flags 目前只有 CONNECTED。 */
    if((buttons&0x00FF0000u)||((uint32_t)triggers_flags>>17))return ESP_ERR_INVALID_ARG;
    const svc_apps_pad_t e={buttons,sticks,triggers_flags};
    xSemaphoreTake(svc_apps_lock,portMAX_DELAY);
    bool empty=svc_apps_pad_queue.count==0;
    bool subscribed=atomic_load(&svc_apps_pad_subscribed_flag);
    svc_apps_pad_store(&svc_apps_pad_queue,&e,subscribed);
    bool wake=empty&&svc_apps_pad_queue.count!=0;
    xSemaphoreGive(svc_apps_lock);
    if(wake){svc_apps_request_t *signal=NULL;(void)xQueueSend(svc_apps_queue,&signal,0);}
    return ESP_OK;
}

esp_err_t svc_apps_frame_get(uint32_t session, uint32_t after, tinyrt_frame_t *out, uint32_t *seq) {
    if (!svc_apps_lock || svc_apps_desired() != session)
        return ESP_ERR_NOT_FOUND;
    return app_frame_get(session, after, out, seq);
}

esp_err_t svc_apps_frame_acquire(uint32_t session,uint32_t after,svc_apps_frame_lease_t *lease) {
    if (!svc_apps_lock) return ESP_ERR_NOT_FOUND;
    if (!lease) return ESP_ERR_INVALID_ARG;
    app_frame_lease_t borrowed = {0};
    xSemaphoreTake(svc_apps_lock,portMAX_DELAY);
    esp_err_t result = svc_apps_desired_session == session ? app_frame_acquire(session,after,&borrowed)
                                                          : ESP_ERR_NOT_FOUND;
    xSemaphoreGive(svc_apps_lock);
    if (result == ESP_OK) {
        *lease = (svc_apps_frame_lease_t){.frame=borrowed.frame, .font=borrowed.font,
            .session=borrowed.session, .sequence=borrowed.sequence, .token=borrowed.token};
    }
    return result;
}

esp_err_t svc_apps_frame_release(svc_apps_frame_lease_t *lease) {
    if (!lease) return ESP_ERR_INVALID_ARG;
    /* 由帧缓冲验证借用身份并释放其持有的字体；当前会话可能已经切换。 */
    app_frame_lease_t borrowed = {.frame=lease->frame, .session=lease->session,
                                  .sequence=lease->sequence, .token=lease->token};
    esp_err_t result = app_frame_release(&borrowed);
    if (result == ESP_OK) *lease = (svc_apps_frame_lease_t){0};
    return result;
}
