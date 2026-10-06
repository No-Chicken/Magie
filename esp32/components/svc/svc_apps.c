#include "svc_apps.h"
#include "sdkconfig.h"
#if CONFIG_TINYRT_TEST_CONSOLE
void svc_apps_test_start(void);
#endif
#include "app_frame.h"
#include "app_perf.h"
#include "app_bridge.h"
#include "bsp_app_storage.h"
#include "bsp_button.h"
#include "bsp_gfx.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_pthread.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "svc_apps_internal.h"
#include "svc_apps_clock.h"
#include "svc_apps_audio.h"
#include "svc_apps_input_queue.h"
#include "svc_apps_wire.h"
#include "svc_apps_mobile_policy.h"
#include "svc_apps_recovery.h"
#include "svc_ota.h"
#include "svc_device_info.h"
#include "tinyrt_manager.h"
#include <math.h>
#include "tinyrt_port.h"
#include "tinyrt_trust.h"
#include "tinyrt_aot_profile.h"
#include "tinyrt_esp_execution_guard.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* One pthread owns all Flash, KV and WAMR calls. BLE waits on bounded RPCs;
 * UI only posts work and copies bounded snapshots. Timed-out RPCs retain
 * worker ownership until completion, never a pointer into a caller stack. */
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
} request_t;
static QueueHandle_t queue;
static SemaphoreHandle_t lock, started;
static atomic_uint disconnect_epoch;
static svc_apps_snapshot_t snapshot;
static uint32_t desired_session, session_counter;
static uint32_t uninstall_counter;
static svc_apps_uninstall_status_t uninstall_status;
static svc_apps_mobile_policy_t mobile_policy;
static int32_t viewport_w, viewport_h;
static tinyrt_manager_t *manager;
static tinyrt_esp_execution_guard_t *execution_guard;
static tinyrt_runtime_aot_config_t aot_runtime_config;
static tinyrt_frame_t *work_frame;
static tinyrt_app_info_t prepared;
static bool have_prepared, installing;
static bool remote_grant;
static tinyrt_app_info_t remote_prepared;
static uint32_t remote_deadline;
static uint32_t running_session, running_permissions;
static bool publish_pending;
#if CONFIG_TINYRT_TEST_CONSOLE
static bool test_motion_enabled;
static int32_t test_motion_mg[3];
#endif
static atomic_bool user_key_owned;
static tinyrt_package_fallback_t running_fallback_reason;
static svc_apps_input_queue_t input_queue;
static const char *TAG = "svc_apps";

/* COVER_CACHE_BEGIN */
/* Entries own one reference; UI and queued workers own independent references.
 * Oldest first. The service lock protects only metadata, never Flash or frees. */
enum { COVER_CACHE_LIMIT = 6, COVER_CACHE_MAX_BYTES = 400 * 1024 };
static svc_apps_cover_t *cover_cache[COVER_CACHE_LIMIT];
static unsigned cover_cache_count;
static uint32_t cover_cache_bytes;

static bool cover_identity_equal(const tinyrt_package_id_t *a, const tinyrt_package_id_t *b) {
    return a->version == b->version &&
           strncmp(a->app_id, b->app_id, sizeof(a->app_id)) == 0 &&
           memcmp(a->sha256, b->sha256, sizeof(a->sha256)) == 0;
}
static svc_apps_cover_t *cover_cache_remove_locked(unsigned index) {
    svc_apps_cover_t *c = cover_cache[index];
    cover_cache_bytes -= c->bytes;
    --cover_cache_count;
    memmove(&cover_cache[index], &cover_cache[index + 1],
            (cover_cache_count - index) * sizeof(cover_cache[0]));
    return c;
}
static svc_apps_cover_t *cover_cache_get(const tinyrt_package_id_t *id, uint16_t edge) {
    svc_apps_cover_t *found = NULL;
    xSemaphoreTake(lock, portMAX_DELAY);
    for (unsigned i = 0; i < cover_cache_count; ++i) {
        svc_apps_cover_t *c = cover_cache[i];
        if (c->edge != edge || !cover_identity_equal(&c->app, id)) continue;
        found = cover_cache_remove_locked(i);
        cover_cache[cover_cache_count++] = found;
        cover_cache_bytes += found->bytes;
        atomic_fetch_add(&found->refs, 1);
        break;
    }
    xSemaphoreGive(lock);
    return found;
}
static void cover_cache_store(svc_apps_cover_t *c) {
    if (c->result != TINYRT_OK || c->bytes > COVER_CACHE_MAX_BYTES) return;
    svc_apps_cover_t *removed[COVER_CACHE_LIMIT];
    unsigned count = 0;
    xSemaphoreTake(lock, portMAX_DELAY);
    /* Concurrent cold requests may finish independently; keep only one copy. */
    for (unsigned i = 0; i < cover_cache_count; ++i) {
        if (cover_cache[i]->edge == c->edge && cover_identity_equal(&cover_cache[i]->app, &c->app)) {
            xSemaphoreGive(lock);
            return;
        }
    }
    while (cover_cache_count && (cover_cache_count == COVER_CACHE_LIMIT ||
            cover_cache_bytes + c->bytes > COVER_CACHE_MAX_BYTES))
        removed[count++] = cover_cache_remove_locked(0);
    atomic_fetch_add(&c->refs, 1);
    cover_cache[cover_cache_count++] = c;
    cover_cache_bytes += c->bytes;
    xSemaphoreGive(lock);
    for (unsigned i = 0; i < count; ++i) svc_apps_cover_release(removed[i]);
}
static void cover_cache_invalidate(const tinyrt_package_id_t *id) {
    svc_apps_cover_t *removed[COVER_CACHE_LIMIT];
    unsigned count = 0;
    xSemaphoreTake(lock, portMAX_DELAY);
    for (unsigned i = 0; i < cover_cache_count;) {
        if (cover_identity_equal(&cover_cache[i]->app, id))
            removed[count++] = cover_cache_remove_locked(i);
        else ++i;
    }
    xSemaphoreGive(lock);
    for (unsigned i = 0; i < count; ++i) svc_apps_cover_release(removed[i]);
}
/* COVER_CACHE_END */

static void release(request_t *r) {
    if (r && atomic_fetch_sub(&r->refs, 1) == 1) {
        if (r->done)
            vSemaphoreDelete(r->done);
        free(r);
    }
}
static request_t *request_new(uint32_t kind, const void *data, uint32_t length, bool wait) {
    if (length > BLE_OTA_CHUNK_SIZE || (length && !data))
        return NULL;
    request_t *r = calloc(1, sizeof(*r) + length);
    if (!r)
        return NULL;
    atomic_init(&r->refs, 1);
    r->kind = kind;
    r->length = length;
    r->epoch = atomic_load(&disconnect_epoch);
    if (length)
        memcpy(r->data, data, length);
    if (wait) {
        r->done = xSemaphoreCreateBinary();
        if (!r->done) {
            free(r);
            return NULL;
        }
    }
    return r;
}
/* Caller retains its reference across this function and reads result only
 * after a successful semaphore wait; queue owns an independent reference. */
static bool rpc(request_t *r) {
    if (!queue || !r)
        return false;
    atomic_fetch_add(&r->refs, 1);
    if (xQueueSend(queue, &r, 0) != pdTRUE) {
        release(r);
        r->result = TINYRT_BUSY;
        return false;
    }
    if (xSemaphoreTake(r->done, pdMS_TO_TICKS(30000)) != pdTRUE)
        return false;
    return true;
}
static uint32_t desired(void) {
    uint32_t n;
    xSemaphoreTake(lock, portMAX_DELAY);
    n = desired_session;
    xSemaphoreGive(lock);
    return n;
}
static void state(svc_apps_state_t value, tinyrt_status_t error) {
    xSemaphoreTake(lock, portMAX_DELAY);
    snapshot.state = value;
    snapshot.error = error;
    const char *msg =
        error == TINYRT_OK ? "" : (manager ? tinyrt_manager_error(manager) : "initialization failed");
    snprintf(snapshot.error_text, sizeof(snapshot.error_text), "%s",
             msg && *msg ? msg : (error == TINYRT_OK ? "" : "operation failed"));
    xSemaphoreGive(lock);
}
static tinyrt_status_t stop_owner(void) {
    tinyrt_status_t result = manager ? tinyrt_manager_stop(manager) : TINYRT_OK;
    tinyrt_status_t recovery_status = svc_apps_recovery_finish();
    if (result == TINYRT_OK) result = recovery_status;
    if (result != TINYRT_OK)
        ESP_LOGE(TAG, "stop checkpoint failed status=%d error=%s", result, tinyrt_manager_error(manager));
    running_session = 0;
    publish_pending = false;
    atomic_store(&user_key_owned, false);
    running_permissions = 0;
    running_fallback_reason = TINYRT_PACKAGE_FALLBACK_NONE;
    app_frame_clear();
#if CONFIG_TINYRT_PERFORMANCE
    ESP_LOGI("APP_MEMORY","stop_status=%d used=%u peak=%u",result,
             (unsigned)tinyrt_manager_memory_used(manager),(unsigned)tinyrt_manager_memory_peak(manager));
#endif
    xSemaphoreTake(lock, portMAX_DELAY);
    snapshot.session = desired_session;
    snapshot.fallback_reason = TINYRT_PACKAGE_FALLBACK_NONE;
    xSemaphoreGive(lock);
    return result;
}
static tinyrt_status_t refresh(void) {
    tinyrt_package_metadata_t apps[TINYRT_STORE_MAX_APPS];
    uint32_t count = 0;
    tinyrt_status_t e = tinyrt_manager_list(manager, apps, &count);
    xSemaphoreTake(lock, portMAX_DELAY);
    memset(snapshot.apps, 0, sizeof(snapshot.apps));
    snapshot.count = 0;
    if (e == TINYRT_OK) {
        memcpy(snapshot.apps, apps, count * sizeof(*apps));
        snapshot.count = count;
    }
    xSemaphoreGive(lock);
    if (e != TINYRT_OK)
        state(SVC_APPS_FAILED, e);
    return e;
}
static tinyrt_status_t finish_owner(void) {
    svc_apps_receive_verifying();
    tinyrt_status_t e = installing ? tinyrt_manager_finish(manager) : TINYRT_INVALID_ARGUMENT;
    installing = false;
    have_prepared = false;
    tinyrt_status_t catalog = refresh();
    if (e == TINYRT_OK)
        e = catalog;
    state(e == TINYRT_OK ? SVC_APPS_READY : SVC_APPS_FAILED, e);
    svc_apps_receive_result(e);
    return e;
}
static uint32_t next_session(void) {
    xSemaphoreTake(lock, portMAX_DELAY);
    if (++session_counter == 0)
        ++session_counter;
    desired_session = session_counter;
    snapshot.session = session_counter;
    uint32_t n = session_counter;
    xSemaphoreGive(lock);
    return n;
}
static void invalidate_session(void) {
    xSemaphoreTake(lock, portMAX_DELAY);
    desired_session = 0;
    snapshot.session = 0;
    xSemaphoreGive(lock);
}
/* Session changes and frame publication linearize under the same short
 * memory-only lock. No guest execution or Flash access occurs while held. */
static bool session_state(uint32_t session, svc_apps_state_t value, tinyrt_status_t error) {
    xSemaphoreTake(lock, portMAX_DELAY);
    bool current = desired_session == session;
    if (current) {
        snapshot.session = session;
        snapshot.state = value;
        snapshot.error = error;
        if (value == SVC_APPS_STARTING) snapshot.notice = SVC_APPS_NOTICE_NONE;
        const char *msg = error == TINYRT_OK ? "" : tinyrt_manager_error(manager);
        snprintf(snapshot.error_text, sizeof(snapshot.error_text), "%s",
                 msg && *msg ? msg : (error == TINYRT_OK ? "" : "application request failed"));
    }
    xSemaphoreGive(lock);
    return current;
}
static bool publish_current(uint32_t session, tinyrt_frame_t **frame) {
    xSemaphoreTake(lock, portMAX_DELAY);
    bool current = desired_session == session;
    bool frame_published = false;
    if (current) {
        if ((*frame)->count) {
            esp_err_t result = app_frame_publish_swap(session, frame);
            frame_published = result == ESP_OK;
            publish_pending = result == ESP_ERR_INVALID_STATE;
        }
        snapshot.session = session;
        snapshot.state = SVC_APPS_RUNNING;
        snapshot.fallback_reason = running_fallback_reason;
        snapshot.error = TINYRT_OK;
        snapshot.error_text[0] = 0;
    }
    xSemaphoreGive(lock);
    /* UI takes service locks while holding LVGL. Never notify under our lock. */
    if (frame_published && app_frame_notification_claim() &&
        app_event_post(APP_EVT_APP_FRAME_READY, NULL, 0) != ESP_OK)
        app_frame_notification_clear();
    return current;
}
static tinyrt_status_t start_owner(const tinyrt_package_id_t *id, uint32_t session) {
    if (installing)
        return TINYRT_BUSY;
    tinyrt_app_info_t checked;
    tinyrt_status_t valid = tinyrt_manager_query(manager, id, &checked);
    if (valid != TINYRT_OK)
        return valid;
#if CONFIG_TINYRT_REQUIRE_AOT
    tinyrt_package_metadata_t *native_apps=calloc(TINYRT_STORE_MAX_APPS,sizeof(*native_apps));
    if(!native_apps)return TINYRT_NO_MEMORY;
    uint32_t native_count=0;
    valid=tinyrt_manager_list(manager,native_apps,&native_count);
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
    if (desired() != session)
        return TINYRT_BUSY;
    tinyrt_status_t stop_status = stop_owner();
    if (stop_status != TINYRT_OK)
        return stop_status;
    if (!session_state(session, SVC_APPS_STARTING, TINYRT_OK))
        return TINYRT_BUSY;
    tinyrt_status_t e = svc_apps_recovery_begin(id);
    if (e == TINYRT_OK)
        e = tinyrt_manager_start(manager, id, viewport_w, viewport_h, work_frame);
    if (e != TINYRT_OK) {
        ESP_LOGE(TAG, "start failed status=%d error=%s", e, tinyrt_manager_error(manager));
        stop_owner();
    }
    /* Starting may quarantine this package or a damaged sibling. Publish the
     * verified catalog even on failure, without replacing the launch error or
     * the state of a newer session. Keep the last catalog if lookup fails. */
    tinyrt_package_metadata_t apps[TINYRT_STORE_MAX_APPS];
    uint32_t count = 0;
    tinyrt_status_t catalog_status = tinyrt_manager_list(manager, apps, &count);
    if (catalog_status == TINYRT_OK) {
        xSemaphoreTake(lock, portMAX_DELAY);
        memset(snapshot.apps, 0, sizeof(snapshot.apps));
        memcpy(snapshot.apps, apps, count * sizeof(*apps));
        snapshot.count = count;
        xSemaphoreGive(lock);
    }
    if (e != TINYRT_OK)
        return e;
    if (desired() != session) {
        stop_owner();
        return TINYRT_BUSY;
    }
    e = catalog_status;
    bool found = false;
    if (e == TINYRT_OK)
        for (uint32_t i = 0; i < count; i++)
            if (!memcmp(&apps[i].app.id, id, sizeof(*id))) {
                running_permissions = apps[i].policy.permissions;
                running_fallback_reason = apps[i].fallback_reason;
                found = true;
                break;
            }
    if (!found) {
        e = e == TINYRT_OK ? TINYRT_NOT_FOUND : e;
        ESP_LOGE(TAG, "start metadata failed status=%d error=%s", e, tinyrt_manager_error(manager));
        stop_owner();
        return e;
    }
    running_session = session;
    atomic_store(&user_key_owned, (tinyrt_manager_input_events(manager) & 64u) != 0);
    if (!publish_current(session, &work_frame)) {
        stop_owner();
        return TINYRT_BUSY;
    }
    ESP_LOGI(TAG, "running session=%lu app=%s version=%lu", (unsigned long)session, id->app_id,
             (unsigned long)id->version);
    return TINYRT_OK;
}
static tinyrt_status_t launch_current(const tinyrt_package_id_t *id, uint32_t session) {
    tinyrt_status_t e = start_owner(id, session);
    if (e != TINYRT_OK)
        session_state(session, installing ? SVC_APPS_INSTALLING : SVC_APPS_FAILED, e);
    if (e == TINYRT_VERIFY_FAILED && svc_apps_recovery_blocked(id)) {
        xSemaphoreTake(lock, portMAX_DELAY);
        if (desired_session == session) {
            snapshot.notice = SVC_APPS_NOTICE_QUARANTINED;
            snprintf(snapshot.error_text, sizeof(snapshot.error_text),
                     "This version was disabled after an execution fault. Install an updated version.");
        }
        xSemaphoreGive(lock);
    }
    return e;
}
static void event_owner(int32_t kind, int32_t x, int32_t y, int32_t arg) {
    if (!running_session || running_session != desired())
        return;
    if (publish_pending) {
        (void)publish_current(running_session, &work_frame);
        if (publish_pending) return;
    }
    if (((kind == 1 || kind >= 3) && !(running_permissions & TINYRT_PERMISSION_INPUT)) ||
        (kind == 2 && !(running_permissions & TINYRT_PERMISSION_CLOCK)))
        return;
    if (kind>=3 && !(tinyrt_manager_input_events(manager)&(1u<<kind)))return;
#if CONFIG_TINYRT_TEST_CONSOLE
    if (kind != 2 && kind != 7)
        ESP_LOGI("APP_INPUT", "deliver session=%lu kind=%ld x=%ld y=%ld",
                 (unsigned long)running_session, (long)kind, (long)x, (long)y);
#endif
    uint32_t session = running_session;
    int64_t callback_started = app_perf_now();
    tinyrt_status_t e = tinyrt_manager_event(manager, kind, x, y, arg, work_frame);
    app_perf_sample(APP_PERF_CALLBACK,callback_started,0);
    if (e != TINYRT_OK) {
        ESP_LOGE(TAG, "event failed status=%d error=%s", e, tinyrt_manager_error(manager));
        stop_owner();
        session_state(session, SVC_APPS_FAILED, e);
        return;
    }
    if (work_frame->count) (void)publish_current(session, &work_frame);
}
static uint16_t get16(const uint8_t *p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }
static uint32_t get32(const uint8_t *p) {
    return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static void put32(uint8_t *p, uint32_t v) {
    for (unsigned n = 0; n < 4; n++)
        p[n] = (uint8_t)(v >> (n * 8));
}
static uint64_t get64(const uint8_t *p) {
    return get32(p) | ((uint64_t)get32(p + 4) << 32);
}
static void put64(uint8_t *p, uint64_t v) {
    put32(p, (uint32_t)v);
    put32(p + 4, (uint32_t)(v >> 32));
}
static void put16(uint8_t *p, uint16_t v) { p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); }
static bool decode_id(const uint8_t *p, uint32_t len, tinyrt_package_id_t *id) {
    if (len < 68)
        return false;
    memcpy(id->app_id, p, 32);
    id->version = get32(p + 32);
    memcpy(id->sha256, p + 36, 32);
    bool ended = false;
    unsigned chars = 0;
    for (unsigned n = 0; n < 32; n++) {
        unsigned char c = id->app_id[n];
        if (!c) {
            ended = true;
            continue;
        }
        if (ended || !((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-'))
            return false;
        chars++;
    }
    return ended && chars && id->version;
}
static void encode_info(uint8_t *p, const tinyrt_app_info_t *a) {
    memcpy(p, a->id.app_id, 32);
    put32(p + 32, a->id.version);
    memcpy(p + 36, a->id.sha256, 32);
    put32(p + 68, a->package_size);
}
static tinyrt_status_t uninstall_owner(const tinyrt_package_id_t *id) {
    if (installing) return TINYRT_BUSY;
    tinyrt_app_info_t app;
    tinyrt_status_t check = tinyrt_manager_query(manager, id, &app);
    if (check != TINYRT_OK && check != TINYRT_VERIFY_FAILED) return check;
    invalidate_session();
    tinyrt_status_t result = stop_owner();
    if (result == TINYRT_OK) result = tinyrt_manager_uninstall(manager, id);
    if (result == TINYRT_OK) cover_cache_invalidate(id);
    if (result == TINYRT_OK) result = svc_apps_recovery_forget(id);
    tinyrt_status_t catalog = refresh();
    if (result == TINYRT_OK) result = catalog;
    state(result == TINYRT_OK ? SVC_APPS_READY : SVC_APPS_FAILED, result);
    return result;
}
static tinyrt_status_t uninstall_request_owner(request_t *r) {
    tinyrt_status_t result = r->length == sizeof(tinyrt_package_id_t)
        ? uninstall_owner((const tinyrt_package_id_t *)r->data) : TINYRT_INVALID_ARGUMENT;
    xSemaphoreTake(lock, portMAX_DELAY);
    if (uninstall_status.request_id == r->session) {
        uninstall_status.pending = false;
        uninstall_status.result = result;
    }
    xSemaphoreGive(lock);
    return result;
}
static tinyrt_status_t list_owner(request_t *r, bool paged, bool quarantined) {
    if (r->length != (paged ? 10u : 0u) || (paged && r->data[0] > 1))
        return TINYRT_INVALID_ARGUMENT;
    if (paged) quarantined = r->data[0] != 0;
    tinyrt_app_info_t apps[TINYRT_STORE_MAX_APPS];
    uint32_t count = 0;
    tinyrt_status_t result;
    if (quarantined) {
        result = tinyrt_manager_list_quarantined(manager, apps, &count);
    } else {
        /* Metadata is larger than the wire inventory; keep this temporary
         * catalog off the worker stack while the verifier is running. */
        tinyrt_package_metadata_t *metadata = calloc(TINYRT_STORE_MAX_APPS, sizeof(*metadata));
        if (!metadata) return TINYRT_NO_MEMORY;
        result = tinyrt_manager_list(manager, metadata, &count);
        if (result == TINYRT_OK && count <= TINYRT_STORE_MAX_APPS)
            for (uint32_t n = 0; n < count; ++n) apps[n] = metadata[n].app;
        free(metadata);
    }
    if (result != TINYRT_OK) return result;
    if (count > TINYRT_STORE_MAX_APPS) return TINYRT_CORRUPT;
    if (!paged) {
        /* Preserve the old response contract; never silently truncate. */
        if (count > 2) return TINYRT_NO_SPACE;
        r->reply[0] = (uint8_t)count;
        for (uint32_t n = 0; n < count; ++n) encode_info(r->reply + 1 + 72 * n, &apps[n]);
        r->reply_length = (uint16_t)(1 + 72 * count);
        return TINYRT_OK;
    }
    uint64_t generation;
    result = tinyrt_manager_generation(manager, &generation);
    if (result != TINYRT_OK) return result;
    uint32_t offset = r->data[1];
    uint64_t expected = get64(r->data + 2);
    if ((offset || expected) && expected != generation) return TINYRT_CONFLICT;
    if (offset > count) return TINYRT_INVALID_ARGUMENT;
    uint32_t n = count - offset;
    if (n > 3) n = 3;
    put64(r->reply, generation);
    r->reply[8] = (uint8_t)count;
    r->reply[9] = (uint8_t)offset;
    r->reply[10] = (uint8_t)n;
    for (uint32_t i = 0; i < n; ++i) encode_info(r->reply + 11 + 72 * i, &apps[offset + i]);
    r->reply_length = (uint16_t)(11 + 72 * n);
    return TINYRT_OK;
}
static tinyrt_status_t storage_owner(request_t *r) {
    if (r->length) return TINYRT_INVALID_ARGUMENT;
    if (installing) return TINYRT_BUSY;
    tinyrt_store_stats_t s;
    tinyrt_status_t e = tinyrt_manager_stats(manager,&s);
    if (e != TINYRT_OK) return e;
    memset(r->reply,0,92);
    put16(r->reply,1);
    put64(r->reply+4,s.generation);
    put32(r->reply+12,s.total_bytes); put32(r->reply+16,s.data_bytes);
    put32(r->reply+20,s.package_bytes); put32(r->reply+24,s.allocated_bytes);
    put32(r->reply+28,s.free_bytes); put32(r->reply+32,s.largest_free_bytes);
    put32(r->reply+36,s.max_package_size);
    put16(r->reply+40,(uint16_t)s.max_apps); put16(r->reply+42,(uint16_t)s.installed_count);
    put16(r->reply+44,(uint16_t)s.quarantined_count);
    put32(r->reply+48,0x10000); /* Explicit app_data partition capacity, not free bytes. */
    bsp_app_memory_stats_t ram;
    if (bsp_app_memory_stats(&ram)==ESP_OK) {
        put16(r->reply+2,1);
        put32(r->reply+52,ram.internal_total); put32(r->reply+56,ram.internal_free); put32(r->reply+60,ram.internal_largest);
        put32(r->reply+64,ram.external_total); put32(r->reply+68,ram.external_free); put32(r->reply+72,ram.external_largest);
    }
    put32(r->reply+76,TINYRT_RUNTIME_HEAP_LIMIT);
    put32(r->reply+80,(uint32_t)tinyrt_manager_memory_used(manager));
    put32(r->reply+84,(uint32_t)tinyrt_manager_memory_peak(manager));
    put32(r->reply+88,0x500000);
    r->reply_length=92;
    return TINYRT_OK;
}
static tinyrt_status_t metadata_owner(request_t *r) {
    tinyrt_package_id_t id;
    if (r->length!=70 || r->data[0]!=1 || r->data[1] ||
        !decode_id(r->data+2,68,&id)) return TINYRT_INVALID_ARGUMENT;
    if (installing) return TINYRT_BUSY;
    tinyrt_app_info_t info;
    tinyrt_status_t e=tinyrt_manager_query(manager,&id,&info);
    if (e!=TINYRT_OK) return e;
    tinyrt_package_metadata_t *items=calloc(TINYRT_STORE_MAX_APPS,sizeof(*items));
    if (!items) return TINYRT_NO_MEMORY;
    uint32_t count=0;
    e=tinyrt_manager_list(manager,items,&count);
    if (e==TINYRT_OK) {
        e=TINYRT_NOT_FOUND;
        for (uint32_t i=0;i<count;i++) {
            const tinyrt_package_metadata_t *m=&items[i];
            if (memcmp(&m->app.id,&id,sizeof(id))) continue;
            e=svc_apps_wire_app_info(m,r->reply,sizeof(r->reply),&r->reply_length);break;
        }
    }
    free(items);return e;
}
static tinyrt_status_t runtime_owner(request_t *r) {
    if (r->length) return TINYRT_INVALID_ARGUMENT;
    return svc_apps_wire_runtime_info(r->reply,sizeof(r->reply),&r->reply_length);
}
static tinyrt_status_t cover_owner(request_t *r) {
    tinyrt_package_id_t id;
    if(r->length!=74||!decode_id(r->data,68,&id))return TINYRT_INVALID_ARGUMENT;
    uint32_t offset=get32(r->data+68);uint16_t count=get16(r->data+72);
    if(!count||count>206)return TINYRT_INVALID_ARGUMENT;
    tinyrt_package_cover_t c;tinyrt_status_t e=tinyrt_manager_cover_query(manager,&id,&c);
    if(e!=TINYRT_OK)return e;
    if(offset>=c.size)return TINYRT_INVALID_ARGUMENT;
    if(count>c.size-offset)count=(uint16_t)(c.size-offset);
    e=tinyrt_manager_cover_read(manager,&id,offset,r->reply+48,count);
    if(e!=TINYRT_OK)return e;
    put16(r->reply,1);put16(r->reply+2,(uint16_t)c.codec);put32(r->reply+4,c.size);
    put32(r->reply+8,offset);put16(r->reply+12,count);put16(r->reply+14,0);
    memcpy(r->reply+16,c.sha256,32);r->reply_length=(uint16_t)(48+count);return TINYRT_OK;
}
static tinyrt_status_t mobile_begin_owner(request_t *r,svc_apps_mobile_kind_t kind,
    const tinyrt_package_id_t *id,uint32_t bytes) {
    ble_ota_security_status_t sec;ble_ota_security_status_get(&sec);
    if(!sec.connected||!sec.authenticated||!sec.bonded||installing)return TINYRT_BUSY;
    if(kind==SVC_APPS_MOBILE_INSTALL&&!svc_apps_management_owns_ble()&&!svc_apps_receive_remote_only())return TINYRT_BUSY;
    if(kind==SVC_APPS_MOBILE_DELETE&&!svc_apps_management_owns_ble()&&!svc_apps_owns_ble())return TINYRT_BUSY;
    char title[64];snprintf(title,sizeof(title),"%s",id->app_id);
    if(kind==SVC_APPS_MOBILE_DELETE) {
        tinyrt_app_info_t app;tinyrt_status_t e=tinyrt_manager_query(manager,id,&app);if(e!=TINYRT_OK)return e;
        tinyrt_package_metadata_t *items=calloc(TINYRT_STORE_MAX_APPS,sizeof(*items));if(!items)return TINYRT_NO_MEMORY;
        uint32_t count=0;e=tinyrt_manager_list(manager,items,&count);
        if(e==TINYRT_OK)for(uint32_t i=0;i<count;i++)if(!memcmp(&items[i].app.id,id,sizeof(*id))){snprintf(title,sizeof(title),"%s",items[i].title);break;}
        free(items);if(e!=TINYRT_OK)return e;
    }
    xSemaphoreTake(lock,portMAX_DELAY);
    tinyrt_status_t e=r->epoch!=atomic_load(&disconnect_epoch)?TINYRT_BUSY:
        svc_apps_mobile_begin(&mobile_policy,kind,id,bytes,title,r->epoch,(uint32_t)(esp_timer_get_time()/1000));
    if(e==TINYRT_OK){put16(r->reply,1);r->reply[2]=(uint8_t)kind;r->reply[3]=0;put32(r->reply+4,mobile_policy.request.token);r->reply_length=8;}
    xSemaphoreGive(lock);return e;
}
static tinyrt_status_t mobile_status_owner(request_t *r) {
    if(r->length!=4||!get32(r->data))return TINYRT_INVALID_ARGUMENT;
    xSemaphoreTake(lock,portMAX_DELAY);
    svc_apps_mobile_expire(&mobile_policy,atomic_load(&disconnect_epoch),(uint32_t)(esp_timer_get_time()/1000));
    svc_apps_mobile_request_t m=mobile_policy.request;
    bool valid=m.token==get32(r->data)&&mobile_policy.epoch==atomic_load(&disconnect_epoch);
    xSemaphoreGive(lock);if(!valid)return TINYRT_NOT_FOUND;
    put16(r->reply,1);r->reply[2]=(uint8_t)m.kind;r->reply[3]=(uint8_t)m.state;
    put32(r->reply+4,m.token);put16(r->reply+8,(uint16_t)m.result);put16(r->reply+10,0);r->reply_length=12;return TINYRT_OK;
}
static tinyrt_status_t mobile_respond_owner(request_t *r) {
    xSemaphoreTake(lock,portMAX_DELAY);
    tinyrt_status_t e=svc_apps_mobile_decide(&mobile_policy,r->session,r->x!=0,atomic_load(&disconnect_epoch),(uint32_t)(esp_timer_get_time()/1000));
    svc_apps_mobile_request_t m=mobile_policy.request;xSemaphoreGive(lock);
    if(e!=TINYRT_OK||!r->x)return e;
    if(m.kind==SVC_APPS_MOBILE_DELETE)e=uninstall_owner(&m.app);
    else if(svc_apps_receive_grant_remote()!=ESP_OK)e=TINYRT_BUSY;
    else {prepared.id=m.app;prepared.package_size=m.package_size;remote_prepared=prepared;remote_grant=true;remote_deadline=(uint32_t)(esp_timer_get_time()/1000)+15000u;have_prepared=true;e=TINYRT_OK;}
    xSemaphoreTake(lock,portMAX_DELAY);
    if(mobile_policy.request.token==m.token){mobile_policy.request.state=SVC_APPS_MOBILE_DONE;mobile_policy.request.result=e;}
    xSemaphoreGive(lock);return e;
}
static void cover_load_owner(svc_apps_cover_t *c) {
#if CONFIG_TINYRT_PERFORMANCE
    int64_t started=esp_timer_get_time();
#endif
    tinyrt_package_cover_t meta;c->result=tinyrt_manager_cover_query(manager,&c->app,&meta);
    c->bytes=(uint32_t)c->edge*c->edge*2u;
    if(c->result==TINYRT_OK&&meta.codec!=TINYRT_COVER_CODEC_RGB565LE_TWO_SIZES)c->result=TINYRT_CORRUPT;
    if(c->result==TINYRT_OK){c->pixels=heap_caps_malloc(c->bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);if(!c->pixels)c->result=TINYRT_NO_MEMORY;}
    uint32_t source=c->edge==210?32u:88232u;
    for(uint32_t offset=0;c->result==TINYRT_OK&&offset<c->bytes;) {
        uint32_t count=c->bytes-offset;if(count>4096)count=4096;
        c->result=tinyrt_manager_cover_read(manager,&c->app,source+offset,c->pixels+offset,count);offset+=count;
    }
    atomic_store_explicit(&c->ready,true,memory_order_release);
    cover_cache_store(c);
#if CONFIG_TINYRT_PERFORMANCE
    ESP_LOGI(TAG,"COVER_PERF edge=%u bytes=%lu load_us=%lld status=%d",
             (unsigned)c->edge,(unsigned long)c->bytes,
             (long long)(esp_timer_get_time()-started),(int)c->result);
#endif
}
static tinyrt_status_t management_owner(request_t *r) {
    tinyrt_package_id_t id;
    tinyrt_app_info_t app;
    r->reply_length = 0;
    switch (r->opcode) {
    case 0x10: {
        if (r->length)
            return TINYRT_INVALID_ARGUMENT;
        r->reply[0] = 1;
        r->reply[1] = 0;
        put32(r->reply + 2, TINYRT_STORE_MAX_PACKAGE_SIZE);
        r->reply[6] = TINYRT_STORE_MAX_APPS;
        ble_ota_security_status_t sec;
        ble_ota_security_status_get(&sec);
        r->reply[7] = 3 | 8 | 16 | 32 | 64 | 128 | (sec.bonded ? 4 : 0);
        r->reply_length = 8;
        return TINYRT_OK;
    }
    case 0x11:
        return list_owner(r, false, false);
    case 0x12: {
        if (r->length != 68 || !decode_id(r->data, r->length, &id))
            return TINYRT_INVALID_ARGUMENT;
        tinyrt_status_t e = tinyrt_manager_query(manager, &id, &app);
        if (e == TINYRT_OK) {
            encode_info(r->reply, &app);
            r->reply_length = 72;
            svc_apps_receive_queried(&app.id);
        }
        return e;
    }
    case 0x13: {
        if (installing) return TINYRT_BUSY;
        tinyrt_app_info_t candidate={0};
        if (r->length != 72 || !decode_id(r->data, r->length, &candidate.id)) return TINYRT_INVALID_ARGUMENT;
        candidate.package_size=get32(r->data+68);
        if(candidate.package_size<256 || candidate.package_size>TINYRT_STORE_MAX_PACKAGE_SIZE) return TINYRT_INVALID_ARGUMENT;
        if(remote_grant) {
            if(memcmp(&candidate.id,&remote_prepared.id,sizeof(candidate.id)) || candidate.package_size!=remote_prepared.package_size)
                return TINYRT_CONFLICT;
            prepared=remote_prepared;have_prepared=true;return TINYRT_OK;
        }
        if(!svc_apps_owns_ble()||svc_apps_receive_remote_only())return mobile_begin_owner(r,SVC_APPS_MOBILE_INSTALL,&candidate.id,candidate.package_size);
        prepared=candidate;have_prepared=true;return TINYRT_OK;
    }
    case 0x14: {
        if (r->length != 68 || !decode_id(r->data, r->length, &id))
            return TINYRT_INVALID_ARGUMENT;
        if(!svc_apps_owns_ble()||svc_apps_receive_remote_only())return mobile_begin_owner(r,SVC_APPS_MOBILE_DELETE,&id,0);
        return uninstall_owner(&id);
    }
    case 0x15:
        if (r->length != 68 || !decode_id(r->data, r->length, &id))
            return TINYRT_INVALID_ARGUMENT;
        if (installing)
            return TINYRT_BUSY;
        {
            tinyrt_status_t check = tinyrt_manager_query(manager, &id, &app);
            if (check != TINYRT_OK)
                return check;
        }
        return launch_current(&id, next_session());
    case 0x16: {
        if (r->length)
            return TINYRT_INVALID_ARGUMENT;
        invalidate_session();
        tinyrt_status_t e = stop_owner();
        state(e != TINYRT_OK ? SVC_APPS_FAILED : installing ? SVC_APPS_INSTALLING : SVC_APPS_READY, e);
        return e;
    }
    case 0x17:
        return list_owner(r, false, true);
    case 0x18:
        return list_owner(r, true, false);
    case 0x19:
        return storage_owner(r);
    case 0x1a:
        return metadata_owner(r);
    case 0x1b:
        return runtime_owner(r);
    case 0x1c:
        return cover_owner(r);
    case 0x1d:
        return mobile_status_owner(r);
    case 0x1e: {
        if (r->length) return TINYRT_INVALID_ARGUMENT;
        size_t length = svc_device_info_json((char *)r->reply, sizeof(r->reply));
        if (!length) return TINYRT_NO_MEMORY;
        r->reply_length = (uint16_t)length;
        return TINYRT_OK;
    }
    default:
        return TINYRT_INVALID_ARGUMENT;
    }
}
static tinyrt_status_t load(void *c, const char *id, uint32_t *m, int32_t *v) {
    (void)c;
    return tinyrt_port_kv_load(id, m, v);
}
static tinyrt_status_t save(void *c, const char *id, uint32_t m, const int32_t *v) {
    (void)c;
    return tinyrt_port_kv_save(id, m, v);
}
static tinyrt_status_t clear(void *c, const char *id) {
    (void)c;
    return tinyrt_port_kv_clear(id);
}
#if CONFIG_TINYRT_PERFORMANCE
static uint64_t perf_clock(void *ctx) { (void)ctx;return (uint64_t)esp_timer_get_time(); }
#endif
static uint32_t now(void *c) {
    (void)c;
    return (uint32_t)(esp_timer_get_time() / 1000);
}
static void sync_epoch(uint32_t *epoch) {
    uint32_t current = atomic_load(&disconnect_epoch);
    if (current == *epoch)
        return;
    tinyrt_manager_abort(manager);
    svc_apps_receive_interrupted();
    installing = false;
    have_prepared = false;
    remote_grant=false;
    *epoch = current;
    if (!running_session)
        state(SVC_APPS_READY, TINYRT_OK);
}
static bool request_current(const request_t *request, uint32_t *epoch) {
    sync_epoch(epoch);
    return request->kind > CMD_ABORT || request->epoch == *epoch;
}
static void *worker(void *unused) {
    (void)unused;
    tinyrt_store_io_t io;
    tinyrt_status_t e = tinyrt_port_init(&io);
    if (e == TINYRT_OK)
        e = svc_apps_recovery_init();
    if (e == TINYRT_OK)
        e = tinyrt_runtime_system_init();
    if (e == TINYRT_OK)
        e = tinyrt_esp_execution_guard_create(3000, &execution_guard);
    if (e == TINYRT_OK)
        e = tinyrt_esp_execution_guard_set_recovery(execution_guard, svc_apps_recovery_restart, NULL, 1000);
    if (e == TINYRT_OK)
        e = svc_apps_runtime_profile_configure(&tinyrt_aot_profile_candidate,
                                               tinyrt_runtime_aot_supported(), execution_guard != NULL);
    aot_runtime_config = (tinyrt_runtime_aot_config_t){
        &svc_apps_runtime_profile_get()->package, tinyrt_esp_execution_guard_config(execution_guard)};
    tinyrt_package_verifier_t verifier = {.trusted_keys = tinyrt_trusted_keys,
                                          .trusted_key_count = TINYRT_TRUSTED_KEY_COUNT,
                                          .validate_wasm = tinyrt_runtime_validate_wasm,
                                          .aot_profile = aot_runtime_config.profile,
                                          .validate_aot = tinyrt_runtime_validate_aot,
                                          .aot_ctx = &aot_runtime_config};
    tinyrt_manager_storage_t storage = {.load = load, .save = save, .clear = clear, .now_ms = now};
    if (e == TINYRT_OK)
        e = tinyrt_manager_open(&io, &verifier, &storage, &manager);
#if CONFIG_TINYRT_PERFORMANCE
    if (e == TINYRT_OK) e = tinyrt_manager_set_perf_clock(manager,NULL,perf_clock);
#endif
    if (e == TINYRT_OK)
        e = tinyrt_manager_set_execution_guard(manager, tinyrt_esp_execution_guard_config(execution_guard));
    if (e == TINYRT_OK) {
        tinyrt_manager_audio_t audio={0};
        if(svc_apps_audio_init(&audio)==TINYRT_OK)
            e=tinyrt_manager_set_audio(manager,&audio);
        else ESP_LOGW(TAG,"audio unavailable; application sound will be skipped");
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    snapshot.ready = e == TINYRT_OK;
    snapshot.notice = e == TINYRT_OK && svc_apps_recovery_recovered()
                          ? SVC_APPS_NOTICE_RECOVERED : SVC_APPS_NOTICE_NONE;
    xSemaphoreGive(lock);
    if (e == TINYRT_OK) {
        if (refresh() == TINYRT_OK)
            state(SVC_APPS_READY, TINYRT_OK);
    } else
        state(SVC_APPS_DISABLED, e);
    if (e != TINYRT_OK) {
        ESP_LOGE(TAG, "init failed status=%d", e);
        tinyrt_manager_close(manager);
        manager = NULL;
        tinyrt_esp_execution_guard_destroy(execution_guard);
        execution_guard = NULL;
        tinyrt_runtime_system_shutdown();
        /* This is the final access to shared startup resources on failure.
         * The caller may reclaim them only after receiving this signal. */
        xSemaphoreGive(started);
        return NULL;
    }
    xSemaphoreGive(started);
    uint32_t epoch = atomic_load(&disconnect_epoch);
    int64_t tick_deadline = 0;
    uint32_t clock_session = 0;
    uint32_t key_session = 0;
    uint32_t motion_session = 0, motion_sample = 0;
    int64_t motion_deadline = 0;
    bool motion_seen = false;
    bool key_previous = false, key_armed = false;
#if CONFIG_TINYRT_PERFORMANCE
    tinyrt_manager_perf_t perf_previous={0};
    uint32_t perf_session=0;
    int64_t perf_previous_us=0;
#endif
    for (;;) {
        sync_epoch(&epoch);
        if(remote_grant && (!svc_apps_owns_ble() || (int32_t)((uint32_t)(esp_timer_get_time()/1000)-remote_deadline)>=0)) {
            remote_grant=false;have_prepared=false;(void)svc_apps_receive_close();
        }
        xSemaphoreTake(lock,portMAX_DELAY);
        svc_apps_mobile_expire(&mobile_policy,epoch,(uint32_t)(esp_timer_get_time()/1000));
        xSemaphoreGive(lock);
        if (running_session && running_session != desired()) {
            e = stop_owner();
            state(e == TINYRT_OK ? SVC_APPS_READY : SVC_APPS_FAILED, e);
        }
        /* Preserve queued legacy taps as well as pointer edges while a
         * dependent frame awaits its predecessor. Session changes above
         * still stop immediately and release the blocked frame. */
        if (publish_pending && running_session) {
            (void)publish_current(running_session, &work_frame);
            if (publish_pending) {
                vTaskDelay(pdMS_TO_TICKS(2));
                continue;
            }
        }
        request_t *r = NULL;
        uint32_t wait_ms=running_session ? svc_apps_clock_wait(esp_timer_get_time(),tick_deadline) : 20;
        if (running_session && (tinyrt_manager_input_events(manager)&128u)) {
            uint32_t motion_wait=svc_apps_clock_wait(esp_timer_get_time(),motion_deadline);
            if (motion_wait<wait_ms) wait_ms=motion_wait;
        }
        xSemaphoreTake(lock, portMAX_DELAY);
        if (input_queue.count) wait_ms=0;
        xSemaphoreGive(lock);
        /* A NULL queue item is an allocation-free pointer-input wakeup. */
        if (xQueueReceive(queue, &r, pdMS_TO_TICKS(wait_ms)) == pdTRUE && r) {
            /* Disconnect may arrive while blocked in receive. Refresh before comparing
             * request epochs so new connections are accepted and old work is rejected. */
            e = TINYRT_OK;
            if (r->kind!=CMD_COVER_LOAD && !request_current(r, &epoch))
                e = TINYRT_BUSY;
            else
                switch (r->kind) {
                case CMD_MGMT:
                    e = management_owner(r);
                    break;
                case CMD_BEGIN:
                    if (installing)
                        e = TINYRT_BUSY;
                    else if (r->length != 4 || !have_prepared || get32(r->data) != prepared.package_size)
                        e = TINYRT_INVALID_ARGUMENT;
                    else {
                        invalidate_session();
                        e = stop_owner();
                        have_prepared = false;
                        remote_grant = false;
                        svc_apps_receive_begin(&prepared.id, prepared.package_size);
                        if (e == TINYRT_OK)
                            e = tinyrt_manager_begin(manager, &prepared);
                        installing = e == TINYRT_OK;
                        state(installing ? SVC_APPS_INSTALLING : SVC_APPS_FAILED, e);
                        if (e != TINYRT_OK) svc_apps_receive_result(e);
                    }
                    break;
                case CMD_WRITE:
                    e = installing ? tinyrt_manager_write(manager, r->data, r->length)
                                   : TINYRT_INVALID_ARGUMENT;
                    if (e == TINYRT_OK) svc_apps_receive_written(r->length);
                    else svc_apps_receive_result(e);
                    break;
                case CMD_FINISH:
                    e = finish_owner();
                    break;
                case CMD_ABORT:
                    tinyrt_manager_abort(manager);
                    svc_apps_receive_interrupted();
                    installing = false;
                    have_prepared = false;
                    state(SVC_APPS_READY, TINYRT_OK);
                    break;
                case CMD_LAUNCH:
                    if (r->length == sizeof(tinyrt_package_id_t))
                        e = launch_current((const tinyrt_package_id_t *)r->data, r->session);
                    else
                        e = TINYRT_INVALID_ARGUMENT;
                    break;
                case CMD_TOUCH:
                    if (r->session == running_session)
                        event_owner(1, r->x, r->y, 0);
                    break;
#if CONFIG_TINYRT_TEST_CONSOLE
                case CMD_TEST_MOTION:
                    test_motion_enabled = r->length == sizeof(test_motion_mg);
                    if (test_motion_enabled) memcpy(test_motion_mg, r->data, sizeof(test_motion_mg));
                    break;
#endif
                case CMD_UNINSTALL:
                    e = uninstall_request_owner(r);
                    break;
                case CMD_COVER_LOAD:
                    cover_load_owner(r->cover);break;
                case CMD_MOBILE_RESPONSE:
                    e=mobile_respond_owner(r);break;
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
            release(r);
        }
        if (publish_pending && running_session) {
            (void)publish_current(running_session, &work_frame);
            if (publish_pending) {
                vTaskDelay(pdMS_TO_TICKS(2));
                continue;
            }
        }
        /* Short queue lock only; Guest execution remains on this owner thread.
         * Bound each batch so pointer traffic cannot starve clock events. */
        for(unsigned i=0;i<2;i++) {
            svc_apps_input_t input;
            xSemaphoreTake(lock,portMAX_DELAY);
            bool available=svc_apps_input_pop(&input_queue,&input);
            xSemaphoreGive(lock);
            if(!available)break;
            if(input.session==running_session)event_owner(input.kind,input.x,input.y,0);
            if(publish_pending)break;
        }
        /* Keep remaining gesture and physical-key edges queued until the
         * dependent frame has reached the UI; do not advance key history. */
        if(publish_pending) {
            vTaskDelay(pdMS_TO_TICKS(2));
            continue;
        }
        /* 使用 BSP 已消抖状态，绕过单击确认窗口。切应用时必须先松手，
         * 防止用于启动或退出的按压被新 Guest 当作游戏输入。 */
        if (atomic_load(&user_key_owned)) {
            bool pressed = bsp_button_is_pressed(BSP_BUTTON_USER);
            if (key_session != running_session) {
                key_session = running_session; key_previous = pressed; key_armed = !pressed;
            }
            if (!pressed) key_armed = true;
            if (key_armed && pressed != key_previous) event_owner(6, 1, pressed ? 1 : 0, 0);
            key_previous = pressed;
        } else key_session = 0;
        if (publish_pending) continue;
        int64_t t = esp_timer_get_time();
        if (motion_session!=running_session) {
            motion_session=running_session; motion_seen=false; motion_deadline=t;
        }
        if (running_session && (tinyrt_manager_input_events(manager)&128u) && t>=motion_deadline) {
            motion_deadline=t+34000;
            app_motion_t sample;
#if CONFIG_TINYRT_TEST_CONSOLE
            if (test_motion_enabled) {
                event_owner(7,test_motion_mg[0],test_motion_mg[1],test_motion_mg[2]);
            } else
#endif
            if (app_snapshot_motion_get(&sample)==ESP_OK &&
                (!motion_seen || sample.timestamp_ms!=motion_sample) &&
                (uint32_t)((uint32_t)(t/1000)-sample.timestamp_ms)<=100u &&
                isfinite(sample.accel_x) && isfinite(sample.accel_y) && isfinite(sample.accel_z) &&
                fabsf(sample.accel_x)<=16.0f && fabsf(sample.accel_y)<=16.0f && fabsf(sample.accel_z)<=16.0f) {
                motion_sample=sample.timestamp_ms; motion_seen=true;
                event_owner(7,(int32_t)lroundf(sample.accel_x*1000.0f),
                    (int32_t)lroundf(sample.accel_y*1000.0f),(int32_t)lroundf(sample.accel_z*1000.0f));
            }
        }
        if (publish_pending) continue;
        if (clock_session!=running_session) {
            clock_session=running_session;
            tick_deadline=svc_apps_clock_next(t,tinyrt_manager_clock_interval_ms(manager));
        }
        if (running_session && t >= tick_deadline) {
            event_owner(2, 0, 0, (int32_t)(t / 1000));
            tick_deadline=svc_apps_clock_next(esp_timer_get_time(),tinyrt_manager_clock_interval_ms(manager));
        }
#if CONFIG_TINYRT_PERFORMANCE
        if(perf_session!=running_session) {
            perf_session=running_session;perf_previous_us=t;
            tinyrt_manager_perf(manager,&perf_previous);
        }
        if(running_session&&t-perf_previous_us>=10000000) {
            tinyrt_manager_perf_t current;
            tinyrt_manager_perf(manager,&current);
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
static esp_err_t as_esp(tinyrt_status_t e) {
    return e == TINYRT_OK ? ESP_OK : (esp_err_t)(0x7000u + (unsigned)e);
}
static esp_err_t sink_call(uint32_t kind, const void *p, uint32_t size) {
    request_t *r = request_new(kind, p, size, true);
    if (!r)
        return ESP_ERR_NO_MEM;
    bool completed = rpc(r);
    esp_err_t e = completed ? as_esp(r->result) : ESP_ERR_TIMEOUT;
    release(r);
    return e;
}
static esp_err_t sink_begin(void *c, uint32_t total) {
    (void)c;
    if (!svc_apps_owns_ble()) return ESP_ERR_INVALID_STATE;
    uint8_t b[4];
    put32(b, total);
    return sink_call(CMD_BEGIN, b, 4);
}
static esp_err_t sink_write(void *c, const void *p, size_t size) {
    (void)c;
    if (size > BLE_OTA_CHUNK_SIZE)
        return ESP_ERR_INVALID_SIZE;
    return sink_call(CMD_WRITE, p, (uint32_t)size);
}
static esp_err_t sink_finish(void *c) {
    (void)c;
    return sink_call(CMD_FINISH, NULL, 0);
}
static void sink_abort(void *c) {
    (void)c; /* Invalidate queued work as well as an in-progress prepare. */
    atomic_fetch_add(&disconnect_epoch, 1);
}
static const ble_ota_sink_t sink = {
    .begin = sink_begin, .write = sink_write, .finish = sink_finish, .abort = sink_abort};
const ble_ota_sink_t *svc_apps_sink(void) {
    return snapshot.ready ? &sink : NULL;
}
static uint16_t management(void *c, uint8_t op, const uint8_t *p, uint16_t size, uint8_t *out,
                           uint16_t *outsize) {
    (void)c;
    if (!outsize || !out)
        return TINYRT_INVALID_ARGUMENT;
    uint16_t cap = *outsize;
    *outsize = 0;
    /* OTA may expose the same GATT service, but cannot authorize app writes. */
    if (op >= 0x15 && op <= 0x16 && (!svc_apps_owns_ble() || svc_apps_receive_remote_only())) return TINYRT_BUSY;
    request_t *r = request_new(CMD_MGMT, p, size, true);
    if (!r)
        return TINYRT_NO_MEMORY;
    r->opcode = op;
    tinyrt_status_t e = TINYRT_IO_ERROR;
    if (rpc(r)) {
        e = r->result;
        if (r->reply_length <= cap) {
            memcpy(out, r->reply, r->reply_length);
            *outsize = r->reply_length;
        } else
            e = TINYRT_NO_SPACE;
    }
    release(r);
    return (uint16_t)e;
}
esp_err_t svc_apps_management_configure(void) {
    const ble_ota_management_t m = {.request = management, .disconnected = sink_abort};
    return ble_ota_management_configure(&m);
}
static bool gfx_fill(void *ctx,uint16_t *pixels,uint32_t stride,uint32_t rows,
                     uint32_t x,uint32_t y,uint32_t w,uint32_t h,uint16_t color) {
    (void)ctx;
    return bsp_gfx_fill_rgb565(pixels,stride,rows,x,y,w,h,color);
}
esp_err_t svc_apps_init(int32_t width, int32_t height) {
    if (queue)
        return ESP_ERR_INVALID_STATE;
    if (width < 1 || height < 1 || width > 1024 || height > 1024)
        return ESP_ERR_INVALID_ARG;
    if (bsp_gfx_init()==ESP_OK)
        tinyrt_gfx_set_fill_accelerator(gfx_fill,NULL);
    viewport_w = width;
    viewport_h = height;
    esp_err_t err = ESP_ERR_NO_MEM;
    lock = xSemaphoreCreateMutex();
    started = xSemaphoreCreateBinary();
    queue = xQueueCreate(8, sizeof(request_t *));
    if (!lock || !started || !queue)
        goto fail_resources;
    err = app_frame_init();
    if (err != ESP_OK)
        goto fail_resources;
    work_frame = app_frame_back();
    app_perf_init();
    esp_pthread_cfg_t cfg = esp_pthread_get_default_config();
    cfg.stack_size = 24576;
    cfg.thread_name = "tinyrt";
    cfg.prio = 4;
    err = esp_pthread_set_cfg(&cfg);
    if (err != ESP_OK)
        goto fail_resources;
    pthread_t thread;
    if (pthread_create(&thread, NULL, worker, NULL) != 0) {
        err = ESP_ERR_NO_MEM;
        goto fail_resources;
    }
    pthread_detach(thread);
    if (xSemaphoreTake(started, pdMS_TO_TICKS(30000)) != pdTRUE)
        return ESP_ERR_TIMEOUT;
    if (!snapshot.ready) {
        err = ESP_FAIL;
        goto fail_resources;
    }
    err = svc_apps_management_configure();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "BLE init failed: %s", esp_err_to_name(err));
    }
#if CONFIG_TINYRT_TEST_CONSOLE
    if (err == ESP_OK)
        svc_apps_test_start();
#endif
    return err;

fail_resources:
    /* Either no worker started, or its failure signal completed owner cleanup.
     * A startup timeout returns above and leaves these resources with worker. */
    (void)app_frame_deinit();
    work_frame = NULL;
    if (queue)
        vQueueDelete(queue);
    queue = NULL;
    if (started)
        vSemaphoreDelete(started);
    started = NULL;
    if (lock)
        vSemaphoreDelete(lock);
    lock = NULL;
    return err;
}
esp_err_t svc_apps_status_get(svc_apps_status_t *out) {
    if (!out) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));
    if (!lock) return ESP_OK;
    xSemaphoreTake(lock, portMAX_DELAY);
    out->ready = snapshot.ready;
    out->state = snapshot.state;
    out->session = snapshot.session;
    out->error = snapshot.error;
    out->fallback_reason = snapshot.fallback_reason;
    out->notice = snapshot.notice;
    xSemaphoreGive(lock);
    return ESP_OK;
}
esp_err_t svc_apps_uninstall_status_get(svc_apps_uninstall_status_t *out) {
    if (!out) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));
    if (!lock) return ESP_OK;
    xSemaphoreTake(lock, portMAX_DELAY);
    *out = uninstall_status;
    xSemaphoreGive(lock);
    return ESP_OK;
}
esp_err_t svc_apps_uninstall(const tinyrt_package_id_t *id, uint32_t *request_id) {
    if (!id || !request_id || !lock || !queue) return ESP_ERR_INVALID_ARG;
    request_t *r = request_new(CMD_UNINSTALL, id, sizeof(*id), false);
    if (!r) return ESP_ERR_NO_MEM;
    xSemaphoreTake(lock, portMAX_DELAY);
    if (!snapshot.ready || snapshot.state == SVC_APPS_INSTALLING || uninstall_status.pending) {
        xSemaphoreGive(lock);
        release(r);
        return ESP_ERR_INVALID_STATE;
    }
    bool listed = false;
    for (uint32_t i = 0; i < snapshot.count; ++i)
        if (!memcmp(&snapshot.apps[i].app.id, id, sizeof(*id))) { listed = true; break; }
    if (!listed) {
        xSemaphoreGive(lock);
        release(r);
        return ESP_ERR_NOT_FOUND;
    }
    if (++uninstall_counter == 0) ++uninstall_counter;
    uint32_t token = uninstall_counter;
    r->session = token;
    uninstall_status = (svc_apps_uninstall_status_t){.request_id=token,.pending=true,.result=TINYRT_BUSY};
    xSemaphoreGive(lock);
    if (xQueueSend(queue, &r, 0) != pdTRUE) {
        xSemaphoreTake(lock, portMAX_DELAY);
        uninstall_status.pending = false;
        uninstall_status.result = TINYRT_BUSY;
        xSemaphoreGive(lock);
        release(r);
        return ESP_ERR_TIMEOUT;
    }
    *request_id = token;
    return ESP_OK;
}
svc_apps_snapshot_t *svc_apps_snapshot_alloc(void) {
    return heap_caps_calloc(1, sizeof(svc_apps_snapshot_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}
void svc_apps_snapshot_free(svc_apps_snapshot_t *value) { free(value); }
esp_err_t svc_apps_snapshot_get(svc_apps_snapshot_t *out) {
    if (!out)
        return ESP_ERR_INVALID_ARG;
    if (!lock) {
        memset(out, 0, sizeof(*out));
        return ESP_OK;
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    *out = snapshot;
    xSemaphoreGive(lock);
    return ESP_OK;
}
esp_err_t svc_apps_launch(const tinyrt_package_id_t *id, uint32_t *session) {
    if (!id || !session || !queue || !snapshot.ready)
        return ESP_ERR_INVALID_ARG;
    request_t *r = request_new(CMD_LAUNCH, id, sizeof(*id), false);
    if (!r)
        return ESP_ERR_NO_MEM;
    xSemaphoreTake(lock, portMAX_DELAY);
    if (snapshot.state == SVC_APPS_INSTALLING) {
        xSemaphoreGive(lock);
        release(r);
        return ESP_ERR_INVALID_STATE;
    }
    bool listed = false;
    for (uint32_t i = 0; i < snapshot.count; i++)
        if (!memcmp(&snapshot.apps[i].app.id, id, sizeof(*id))) {
            listed = true;
            break;
        }
    if (!listed) {
        xSemaphoreGive(lock);
        release(r);
        return ESP_ERR_NOT_FOUND;
    }
    uint32_t old = desired_session;
    if (++session_counter == 0)
        ++session_counter;
    r->session = session_counter;
    desired_session = r->session;
    snapshot.session = r->session;
    uint32_t token = r->session;
    if (xQueueSend(queue, &r, 0) != pdTRUE) {
        desired_session = old;
        snapshot.session = old;
        xSemaphoreGive(lock);
        release(r);
        return ESP_ERR_TIMEOUT;
    }
    *session = token;
    xSemaphoreGive(lock);
    return ESP_OK;
}
void svc_apps_stop(uint32_t session) {
    if (!lock)
        return;
    xSemaphoreTake(lock, portMAX_DELAY);
    ESP_LOGI(TAG, "stop requested=%lu desired=%lu", (unsigned long)session, (unsigned long)desired_session);
    if (!session || desired_session == session) {
        desired_session = 0;
        snapshot.session = 0;
    }
    xSemaphoreGive(lock);
}
esp_err_t svc_apps_touch(uint32_t session, int32_t x, int32_t y) {
    if (!queue || !session || desired() != session)
        return ESP_ERR_INVALID_STATE;
    request_t *r = request_new(CMD_TOUCH, NULL, 0, false);
    if (!r)
        return ESP_ERR_NO_MEM;
    r->session = session;
    r->x = x;
    r->y = y;
    if (xQueueSend(queue, &r, 0) != pdTRUE) {
        release(r);
        return ESP_ERR_TIMEOUT;
    }
    return ESP_OK;
}
#if CONFIG_TINYRT_TEST_CONSOLE
esp_err_t svc_apps_test_motion(bool enabled,int32_t x,int32_t y,int32_t z) {
    if (!queue || x < -16000 || x > 16000 || y < -16000 || y > 16000 || z < -16000 || z > 16000)
        return ESP_ERR_INVALID_ARG;
    int32_t values[3] = {x,y,z};
    request_t *r = request_new(CMD_TEST_MOTION,values,enabled?sizeof(values):0,false);
    if (!r) return ESP_ERR_NO_MEM;
    if (xQueueSend(queue,&r,0)!=pdTRUE) { release(r);return ESP_ERR_TIMEOUT; }
    return ESP_OK;
}
#endif
esp_err_t svc_apps_input(uint32_t session,int32_t kind,int32_t x,int32_t y) {
    if(!lock||!session||(kind!=1&&kind!=3&&kind!=4&&kind!=5&&kind!=6))return ESP_ERR_INVALID_ARG;
    if(kind==6 && (x!=1||(y!=0&&y!=1)))return ESP_ERR_INVALID_ARG;
    if(kind!=5&&kind!=6&&(x<0||y<0||x>=viewport_w||y>=viewport_h))return ESP_ERR_INVALID_ARG;
    xSemaphoreTake(lock,portMAX_DELAY);
    esp_err_t result=ESP_ERR_INVALID_STATE;
    bool wake=false;
    bool empty=input_queue.count==0;
    if(desired_session==session)
        result=svc_apps_input_push(&input_queue,session,kind,x,y)?ESP_OK:ESP_ERR_TIMEOUT;
    wake=empty&&input_queue.count!=0;
    xSemaphoreGive(lock);
    if(wake){request_t *signal=NULL;(void)xQueueSend(queue,&signal,0);}
#if CONFIG_TINYRT_TEST_CONSOLE
    ESP_LOGI("APP_INPUT", "pointer session=%lu kind=%ld x=%ld y=%ld result=%d",
             (unsigned long)session, (long)kind, (long)x, (long)y, result);
#endif
    return result;
}
bool svc_apps_user_key_owned(void) { return atomic_load(&user_key_owned); }
esp_err_t svc_apps_frame_get(uint32_t session, uint32_t after, tinyrt_frame_t *out, uint32_t *seq) {
    if (!lock || desired() != session)
        return ESP_ERR_NOT_FOUND;
    return app_frame_get(session, after, out, seq);
}
esp_err_t svc_apps_frame_acquire(uint32_t session,uint32_t after,app_frame_lease_t *lease) {
    if (!lock) return ESP_ERR_NOT_FOUND;
    xSemaphoreTake(lock,portMAX_DELAY);
    esp_err_t result = desired_session == session ? app_frame_acquire(session,after,lease)
                                                 : ESP_ERR_NOT_FOUND;
    xSemaphoreGive(lock);
    return result;
}
esp_err_t svc_apps_pairing_open(void) {
    return svc_apps_receive_open();
}
esp_err_t svc_apps_connection_get(svc_apps_connection_t *out) {
    if (!out)
        return ESP_ERR_INVALID_ARG;
    ble_ota_security_status_t s;
    ble_ota_security_status_get(&s);
    *out = (svc_apps_connection_t){s.bonded,       s.connected,       s.authenticated,
                                   s.pairing_open, s.passkey_visible, s.passkey};
    return ESP_OK;
}

svc_apps_cover_t *svc_apps_cover_request(const tinyrt_package_id_t *id,uint16_t edge) {
    if(!id||!queue||!lock||(edge!=210&&edge!=150))return NULL;
    svc_apps_cover_t *c=cover_cache_get(id,edge);if(c)return c;
    c=calloc(1,sizeof(*c));if(!c)return NULL;
    atomic_init(&c->refs,2);atomic_init(&c->ready,false);c->app=*id;c->edge=edge;
    request_t *r=request_new(CMD_COVER_LOAD,NULL,0,false);
    if(r){r->cover=c;if(xQueueSend(queue,&r,0)==pdTRUE)return c;release(r);}
    svc_apps_cover_release(c);svc_apps_cover_release(c);return NULL;
}
esp_err_t svc_apps_cover_status_get(const svc_apps_cover_t *c,svc_apps_cover_status_t *out) {
    if(!c||!out)return ESP_ERR_INVALID_ARG;
    memset(out,0,sizeof(*out));out->pending=!atomic_load_explicit(&c->ready,memory_order_acquire);
    if(!out->pending){out->result=c->result;out->pixels=c->result==TINYRT_OK?c->pixels:NULL;out->bytes=c->bytes;out->width=out->height=c->edge;}
    return ESP_OK;
}
void svc_apps_cover_release(svc_apps_cover_t *c) {
    if(c&&atomic_fetch_sub(&c->refs,1)==1){if(c->pixels)heap_caps_free(c->pixels);free(c);}
}
esp_err_t svc_apps_mobile_request_get(svc_apps_mobile_request_t *out) {
    if(!out||!lock)return ESP_ERR_INVALID_ARG;
    xSemaphoreTake(lock,portMAX_DELAY);*out=mobile_policy.request;xSemaphoreGive(lock);return ESP_OK;
}
esp_err_t svc_apps_mobile_respond(uint32_t token,bool allow) {
    if(!token||!queue)return ESP_ERR_INVALID_ARG;
    request_t *r=request_new(CMD_MOBILE_RESPONSE,NULL,0,false);if(!r)return ESP_ERR_NO_MEM;
    r->session=token;r->x=allow?1:0;
    if(xQueueSend(queue,&r,0)!=pdTRUE){release(r);return ESP_ERR_INVALID_STATE;}return ESP_OK;
}
