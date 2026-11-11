#include "svc_apps_mic_internal.h"
#include "svc_apps_state.h"
#include "svc_apps_device.h"
#include "app_frame.h"
#include "app_perf.h"
#include "app_bridge.h"
#include "bsp_button.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/task.h"
#include "svc_apps_clock.h"
#include "svc_apps_install_header.h"
#include "svc_apps_imu.h"
#include "svc_accessory.h"
#define IMU_EVENTS ((1u << 7) | (1u << 10) | (1u << 11))
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* worker 独占所有 Flash、KV 和 guest 调用；UI 只投递工作和读取快照。 */

void *svc_apps_worker(void *unused) {
    (void)unused;
    if (!svc_apps_worker_bootstrap()) return NULL;
    tinyrt_status_t e;
    uint32_t epoch = atomic_load(&svc_apps_disconnect_epoch);
    int64_t tick_deadline = 0;
    svc_apps_install_header_t install_header = {0};
    uint32_t clock_session = 0;
    uint32_t key_session = 0;
    uint32_t pad_session = 0;
    uint32_t motion_session = 0, motion_sample = 0;
    int64_t motion_deadline = 0;
    bool motion_seen = false;
    int64_t legacy_motion_deadline = 0, sensor_deadline = 0;
    uint32_t legacy_sample = 0;
    bool legacy_seen = false;
    uint32_t pending_imu_events = 0;
    int32_t pending_sample[7], pending_gesture = 0;
    bool key_previous = false, key_armed = false;
#if CONFIG_TINYRT_PERFORMANCE
    tinyrt_manager_perf_t perf_previous={0};
    uint32_t perf_session=0;
    int64_t perf_previous_us=0;
#endif
    for (;;) {
        svc_apps_sync_epoch(&epoch);
        if(svc_apps_remote_grant && (!svc_apps_owns_ble() || (int32_t)((uint32_t)(esp_timer_get_time()/1000)-svc_apps_remote_deadline)>=0)) {
            svc_apps_remote_grant=false;svc_apps_have_prepared=false;(void)svc_apps_receive_close();
        }
        xSemaphoreTake(svc_apps_lock,portMAX_DELAY);
        svc_apps_mobile_expire(&svc_apps_mobile_policy,epoch,(uint32_t)(esp_timer_get_time()/1000));
        xSemaphoreGive(svc_apps_lock);
        if (svc_apps_running_session && svc_apps_running_session != svc_apps_desired()) {
            e = svc_apps_stop_owner();
            svc_apps_state(e == TINYRT_OK ? SVC_APPS_READY : SVC_APPS_FAILED, e);
        }
        /* Preserve queued legacy taps as well as pointer edges while a
         * dependent frame awaits its predecessor. Session changes above
         * still stop immediately and release the blocked frame. */
        if (svc_apps_publish_pending && svc_apps_running_session) {
            (void)svc_apps_publish_current(svc_apps_running_session, &svc_apps_work_frame);
            if (svc_apps_publish_pending) {
                vTaskDelay(pdMS_TO_TICKS(2));
                continue;
            }
        }
        svc_apps_request_t *r = NULL;
        uint32_t wait_ms=svc_apps_running_session ? svc_apps_clock_wait(esp_timer_get_time(),tick_deadline) : 20;
        if (svc_apps_running_session && (tinyrt_manager_input_events(svc_apps_manager)&IMU_EVENTS)) {
            uint32_t motion_wait=svc_apps_clock_wait(esp_timer_get_time(),motion_deadline);
            if (motion_wait<wait_ms) wait_ms=motion_wait;
        }
        xSemaphoreTake(svc_apps_lock, portMAX_DELAY);
        if (svc_apps_input_queue.count || svc_apps_pad_queue.count) wait_ms=0;
        xSemaphoreGive(svc_apps_lock);
        /* A NULL queue item is an allocation-free pointer-input wakeup. */
        if (xQueueReceive(svc_apps_queue, &r, pdMS_TO_TICKS(wait_ms)) == pdTRUE && r) {
            /* Disconnect may arrive while blocked in receive. Refresh before comparing
             * request epochs so new connections are accepted and old work is rejected. */
            e = TINYRT_OK;
            if (r->kind!=CMD_COVER_LOAD && !svc_apps_request_current(r, &epoch))
                e = TINYRT_BUSY;
            else
                switch (r->kind) {
                case CMD_MGMT:
                    e = svc_apps_management_owner(r);
                    break;
                case CMD_BEGIN:
                    if (svc_apps_installing)
                        e = TINYRT_BUSY;
                    else if (r->length != 4 || !svc_apps_have_prepared || svc_apps_get32(r->data) != svc_apps_prepared.package_size)
                        e = TINYRT_INVALID_ARGUMENT;
                    else {
                        svc_apps_invalidate_session();
                        e = svc_apps_stop_owner();
                        svc_apps_have_prepared = false;
                        svc_apps_remote_grant = false;
                        install_header = (svc_apps_install_header_t){
                            .expected=svc_apps_prepared_permissions,.declared=svc_apps_prepared_permissions_known};
                        svc_apps_receive_begin(&svc_apps_prepared.id, svc_apps_prepared.package_size);
                        if (install_header.declared) svc_apps_receive_permissions(install_header.expected);
                        if (e == TINYRT_OK)
                            e = tinyrt_manager_begin(svc_apps_manager, &svc_apps_prepared);
                        svc_apps_installing = e == TINYRT_OK;
                        svc_apps_state(svc_apps_installing ? SVC_APPS_INSTALLING : SVC_APPS_FAILED, e);
                        if (e != TINYRT_OK) svc_apps_receive_result(e);
                    }
                    break;
                case CMD_WRITE:
                    if (!svc_apps_installing) e = TINYRT_INVALID_ARGUMENT;
                    else if (!svc_apps_install_header_feed(&install_header, r->data, r->length)) {
                        tinyrt_manager_abort(svc_apps_manager);
                        svc_apps_installing = false;
                        e = TINYRT_VERIFY_FAILED;
                        svc_apps_state(SVC_APPS_FAILED,e);
                    } else {
                        if (install_header.position == 44 && !install_header.declared) {
                            svc_apps_receive_permissions(install_header.permissions);
                            install_header.expected = install_header.permissions;
                            install_header.declared = true;
                        }
                        e = tinyrt_manager_write(svc_apps_manager,r->data,r->length);
                    }
                    if (e == TINYRT_OK) svc_apps_receive_written(r->length);
                    else svc_apps_receive_result(e);
                    break;
                case CMD_FINISH:
                    e = svc_apps_finish_owner();
                    break;
                case CMD_ABORT:
                    tinyrt_manager_abort(svc_apps_manager);
                    svc_apps_receive_interrupted();
                    svc_apps_installing = false;
                    svc_apps_have_prepared = false;
                    svc_apps_state(SVC_APPS_READY, TINYRT_OK);
                    break;
                case CMD_LAUNCH:
                    if (r->length == sizeof(tinyrt_package_id_t))
                        e = svc_apps_launch_current((const tinyrt_package_id_t *)r->data, r->session);
                    else
                        e = TINYRT_INVALID_ARGUMENT;
                    break;
                case CMD_TOUCH:
                    if (r->session == svc_apps_running_session)
                        svc_apps_event_owner(1, r->x, r->y, 0);
                    break;
#if CONFIG_EEBADGE_EEDB
                case CMD_MOTION_OVERRIDE:
                    svc_apps_motion_override_enabled = r->length == sizeof(svc_apps_motion_override_mg);
                    if (svc_apps_motion_override_enabled) memcpy(svc_apps_motion_override_mg, r->data, sizeof(svc_apps_motion_override_mg));
                    break;
#endif
                case CMD_UNINSTALL:
                    e = svc_apps_uninstall_request_owner(r);
                    break;
                case CMD_COVER_LOAD:
                    svc_apps_cover_load_owner(r->cover);break;
                case CMD_MOBILE_RESPONSE:
                    e=svc_apps_mobile_respond_owner(r);break;
                default:
                    e = TINYRT_INVALID_ARGUMENT;
                    break;
                }
            r->result = e;
            if(r->kind==CMD_COVER_LOAD){
                if(!atomic_load(&r->cover->ready)){r->cover->result=e;atomic_store_explicit(&r->cover->ready,true,memory_order_release);}
                svc_apps_cover_release(r->cover);
            }
            if (r->done)
                xSemaphoreGive(r->done);
            svc_apps_release(r);
        }
        if (svc_apps_publish_pending && svc_apps_running_session) {
            (void)svc_apps_publish_current(svc_apps_running_session, &svc_apps_work_frame);
            if (svc_apps_publish_pending) {
                vTaskDelay(pdMS_TO_TICKS(2));
                continue;
            }
        }
        /* Short queue lock only; Guest execution remains on this owner thread.
         * Bound each batch so pointer traffic cannot starve clock events. */
        for(unsigned i=0;i<2;i++) {
            svc_apps_input_t input;
            xSemaphoreTake(svc_apps_lock,portMAX_DELAY);
            bool available=svc_apps_input_pop(&svc_apps_input_queue,&input);
            xSemaphoreGive(svc_apps_lock);
            if(!available)break;
            if(input.session==svc_apps_running_session)svc_apps_event_owner(input.kind,input.x,input.y,0);
            if(svc_apps_publish_pending)break;
        }
        /* Keep remaining gesture and physical-key edges queued until the
         * dependent frame has reached the UI; do not advance key history. */
        if(svc_apps_publish_pending) {
            vTaskDelay(pdMS_TO_TICKS(2));
            continue;
        }
        /* 外设手柄：新会话先补发当前状态并屏蔽仍按住的键，再按序投递。 */
        if (pad_session != svc_apps_running_session) {
            pad_session = svc_apps_running_session;
            svc_apps_pad_t replay;
            bool subscribed=pad_session && atomic_load(&svc_apps_pad_subscribed_flag);
            xSemaphoreTake(svc_apps_lock,portMAX_DELAY);
            bool deliver=svc_apps_pad_begin(&svc_apps_pad_queue,subscribed,&replay);
            xSemaphoreGive(svc_apps_lock);
            if (deliver) svc_apps_event_owner(8,(int32_t)replay.buttons,replay.sticks,replay.arg);
        }
        for(unsigned i=0;i<2 && !svc_apps_publish_pending;i++) {
            svc_apps_pad_t pad;
            xSemaphoreTake(svc_apps_lock,portMAX_DELAY);
            bool available=svc_apps_pad_pop(&svc_apps_pad_queue,&pad);
            xSemaphoreGive(svc_apps_lock);
            if(!available)break;
            svc_apps_event_owner(8,(int32_t)pad.buttons,pad.sticks,pad.arg);
        }
        if(svc_apps_publish_pending) {
            vTaskDelay(pdMS_TO_TICKS(2));
            continue;
        }
        /* 使用 BSP 已消抖状态，绕过单击确认窗口。切应用时必须先松手，
         * 防止用于启动或退出的按压被新 Guest 当作游戏输入。 */
        if (atomic_load(&svc_apps_key_owned_flag)) {
            bool pressed = bsp_button_is_pressed(BSP_BUTTON_USER);
            if (key_session != svc_apps_running_session) {
                key_session = svc_apps_running_session; key_previous = pressed; key_armed = !pressed;
            }
            if (!pressed) key_armed = true;
            if (key_armed && pressed != key_previous) svc_apps_event_owner(6, 1, pressed ? 1 : 0, 0);
            key_previous = pressed;
        } else key_session = 0;
        if (svc_apps_publish_pending) continue;
        int64_t t = esp_timer_get_time();
        if (motion_session!=svc_apps_running_session) {
            motion_session=svc_apps_running_session; motion_seen=false; motion_deadline=t; legacy_motion_deadline=t; sensor_deadline=t; pending_imu_events=0; legacy_seen=false;
        }
        if (svc_apps_running_session && (tinyrt_manager_input_events(svc_apps_manager)&IMU_EVENTS) && !pending_imu_events && t>=motion_deadline) {
            uint32_t mask = tinyrt_manager_input_events(svc_apps_manager);
            uint32_t rate = svc_apps_imu_rate();
            uint32_t configured = svc_apps_imu_mask();
            bool legacy = (mask & (1u << 7)) && !(configured & 1u);
            bool legacy_due = legacy && t >= legacy_motion_deadline;
            bool sensor_due = configured && t >= sensor_deadline;
            if (legacy_due)
                legacy_motion_deadline += ((t - legacy_motion_deadline) / 34000 + 1) * 34000;
            if (sensor_due) {
                int64_t period = 1000000 / rate;
                sensor_deadline += ((t - sensor_deadline) / period + 1) * period;
            }
            motion_deadline = configured ? sensor_deadline : legacy_motion_deadline;
            if (legacy && legacy_motion_deadline < motion_deadline) motion_deadline = legacy_motion_deadline;
            int32_t sample[7];
            bool accel = legacy_due || (sensor_due && (configured & 1u));
            bool override = false;
#if CONFIG_EEBADGE_EEDB
            if (accel && svc_apps_motion_override_enabled) {
                override = true;
                svc_apps_event_owner(7,svc_apps_motion_override_mg[0],svc_apps_motion_override_mg[1],svc_apps_motion_override_mg[2]);
            }
#endif
            if (svc_apps_imu_read(sample) == 0) {
                uint32_t timestamp = (uint32_t)sample[6];
                sensor_due = sensor_due && (!motion_seen || motion_sample != timestamp);
                if (sensor_due) { motion_seen = true; motion_sample = timestamp; }
                accel = legacy ? legacy_due && (!legacy_seen || legacy_sample != timestamp)
                               : sensor_due && (configured & 1u);
                if (legacy && accel) { legacy_seen = true; legacy_sample = timestamp; }
                memcpy(pending_sample, sample, sizeof(sample));
                pending_imu_events = sensor_due ? mask & (1u << 10) : 0;
                if (accel && !override) pending_imu_events |= 1u << 7;
                if (sensor_due && (mask & (1u << 11))) {
                    pending_gesture = svc_apps_imu_gesture(sample);
                    if (pending_gesture) pending_imu_events |= 1u << 11;
                }
            }
        }
        /* A dependent render may need the UI to consume its predecessor.
           Resume the remaining events from this same sample after it clears. */
        for (int kind = 7; pending_imu_events && kind <= 11; ++kind) {
            if (svc_apps_publish_pending || motion_session != svc_apps_running_session) break;
            if (!(pending_imu_events & (1u << kind))) continue;
            pending_imu_events &= ~(1u << kind);
            if (kind == 11) svc_apps_event_owner(kind,pending_gesture,0,0);
            else {
                const int32_t *axes = pending_sample + (kind == 7 ? 0 : 3);
                svc_apps_event_owner(kind,axes[0],axes[1],axes[2]);
            }
        }
        if (svc_apps_publish_pending) continue;
        int32_t mic_level[3];
        if (svc_apps_running_session && (tinyrt_manager_input_events(svc_apps_manager) & (1u << 9)) &&
            svc_apps_mic_take_level(mic_level)) {
            svc_apps_event_owner(9, mic_level[0], mic_level[1], mic_level[2]);
            if (svc_apps_publish_pending) continue;
        }
        if(svc_apps_running_session && (tinyrt_manager_input_events(svc_apps_manager)&(1u<<12)) && svc_apps_minute_changed())
            svc_apps_event_owner(12,0,0,0);
        if(svc_apps_publish_pending) continue;
        if (svc_apps_running_session && (svc_apps_running_permissions & TINYRT_PERMISSION_ACCESSORY)) {
            int32_t type, length;
            if (svc_accessory_guest_next(&type,&length)) {
                svc_apps_event_owner(13,type,length,0);
                svc_accessory_guest_finish();
                if (svc_apps_publish_pending) continue;
            }
        }
        if (clock_session!=svc_apps_running_session) {
            clock_session=svc_apps_running_session;
            tick_deadline=svc_apps_clock_next(t,tinyrt_manager_clock_interval_ms(svc_apps_manager));
        }
        if (svc_apps_running_session && t >= tick_deadline) {
            svc_apps_event_owner(2, 0, 0, (int32_t)(t / 1000));
            tick_deadline=svc_apps_clock_advance(tick_deadline,esp_timer_get_time(),tinyrt_manager_clock_interval_ms(svc_apps_manager));
        }
#if CONFIG_TINYRT_PERFORMANCE
        if(perf_session!=svc_apps_running_session) {
            perf_session=svc_apps_running_session;perf_previous_us=t;
            tinyrt_manager_perf(svc_apps_manager,&perf_previous);
        }
        if(svc_apps_running_session&&t-perf_previous_us>=10000000) {
            tinyrt_manager_perf_t current;
            tinyrt_manager_perf(svc_apps_manager,&current);
            ESP_LOGI("APP_GUEST","window_us=%llu event_us=%llu render_us=%llu event_calls=%lu render_calls=%lu gfx_resource_bytes=%lu",
                (unsigned long long)(t-perf_previous_us),
                (unsigned long long)(current.event_us-perf_previous.event_us),
                (unsigned long long)(current.render_us-perf_previous.render_us),
                (unsigned long)(current.event_calls-perf_previous.event_calls),
                (unsigned long)(current.render_calls-perf_previous.render_calls),
                (unsigned long)tinyrt_gfx_memory_used());
            perf_previous=current;perf_previous_us=t;
        }
#endif
    }
    return NULL;
}

svc_apps_snapshot_t *svc_apps_snapshot_alloc(void) {
    return heap_caps_calloc(1, sizeof(svc_apps_snapshot_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}
void svc_apps_snapshot_free(svc_apps_snapshot_t *value) { free(value); }
esp_err_t svc_apps_snapshot_get(svc_apps_snapshot_t *out) {
    if (!out)
        return ESP_ERR_INVALID_ARG;
    if (!svc_apps_lock) {
        memset(out, 0, sizeof(*out));
        return ESP_OK;
    }
    xSemaphoreTake(svc_apps_lock, portMAX_DELAY);
    *out = svc_apps_snapshot;
    xSemaphoreGive(svc_apps_lock);
    return ESP_OK;
}

#if CONFIG_EEBADGE_EEDB
esp_err_t svc_apps_motion_override(bool enabled,int32_t x,int32_t y,int32_t z) {
    if (!svc_apps_queue || x < -16000 || x > 16000 || y < -16000 || y > 16000 || z < -16000 || z > 16000)
        return ESP_ERR_INVALID_ARG;
    int32_t values[3] = {x,y,z};
    svc_apps_request_t *r = svc_apps_request_new(CMD_MOTION_OVERRIDE,values,enabled?sizeof(values):0,false);
    if (!r) return ESP_ERR_NO_MEM;
    if (xQueueSend(svc_apps_queue,&r,0)!=pdTRUE) { svc_apps_release(r);return ESP_ERR_TIMEOUT; }
    return ESP_OK;
}
#endif
