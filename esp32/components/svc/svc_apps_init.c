#include "svc_apps_state.h"
#include "svc_apps_device.h"
#include "app_frame.h"
#include "app_perf.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_pthread.h"
#include "esp_timer.h"
#include "svc_apps_audio.h"
#include "bsp_haptic.h"
#include "svc_apps_recovery.h"
#include "tinyrt_port.h"
#include "tinyrt_aot_profile.h"
#include <pthread.h>


static const char *TAG = "svc_apps";

static tinyrt_status_t load(void *c, const char *id, uint32_t *m, int32_t *v) {
    (void)c;
    return tinyrt_port_kv_load_extended(id, m, v);
}
static tinyrt_status_t save(void *c, const char *id, uint32_t m, const int32_t *v) {
    (void)c;
    return tinyrt_port_kv_save_extended(id, m, v);
}
static tinyrt_status_t clear(void *c, const char *id) {
    (void)c;
    return tinyrt_port_kv_clear(id);
}
#if CONFIG_TINYRT_PERFORMANCE
static uint64_t perf_clock(void *ctx) { (void)ctx;return (uint64_t)esp_timer_get_time(); }
#endif
static void app_debug_log(void *ctx,const char *id,const char *text,uint32_t length) {
    (void)ctx;
    /* 控制字符换成 '?'，应用不能伪造日志行或 EEDB 帧。core 已限制 ≤128 字节。 */
    char line[129];
    uint32_t n = length < sizeof(line) - 1 ? length : sizeof(line) - 1;
    for (uint32_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)text[i];
        line[i] = (c < 0x20 || c == 0x7f) ? '?' : (char)c;
    }
    line[n] = '\0';
    ESP_LOGI("app","%s: %s",id,line);
}
static uint32_t app_random(void *ctx) {
    (void)ctx;
    return esp_random();
}
static uint32_t now(void *c) {
    (void)c;
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static tinyrt_status_t haptic_result(esp_err_t err) {
    return err==ESP_OK ? TINYRT_OK : err==ESP_ERR_NOT_SUPPORTED ? TINYRT_BUSY : TINYRT_IO_ERROR;
}
static tinyrt_status_t haptic_pulse(void *ctx,uint32_t strength,uint32_t duration_ms) {
    (void)ctx;
    return haptic_result(bsp_haptic_pulse((uint8_t)strength,duration_ms));
}
int32_t svc_apps_haptic_pattern(const uint16_t *steps,uint32_t n) {
    return bsp_haptic_pattern(steps,n)==ESP_OK ? 0 : -2;
}
static tinyrt_status_t haptic_stop(void *ctx) {
    (void)ctx;
    return haptic_result(bsp_haptic_stop());
}

bool svc_apps_worker_bootstrap(void) {
    tinyrt_store_io_t io;
    tinyrt_status_t e = tinyrt_port_init(&io);
    if (e == TINYRT_OK)
        e = svc_apps_recovery_init();
    if (e == TINYRT_OK)
        e = tinyrt_runtime_system_init();
    if (e == TINYRT_OK)
        e = tinyrt_esp_execution_guard_create(3000, &svc_apps_execution_guard);
    if (e == TINYRT_OK)
        e = tinyrt_esp_execution_guard_set_recovery(svc_apps_execution_guard, svc_apps_recovery_restart, NULL, 1000);
    if (e == TINYRT_OK)
        e = svc_apps_runtime_profile_configure(&tinyrt_aot_profile_candidate,
                                               tinyrt_runtime_aot_supported(), svc_apps_execution_guard != NULL);
    svc_apps_aot_runtime_config = (tinyrt_runtime_aot_config_t){
        &svc_apps_runtime_profile_get()->package, tinyrt_esp_execution_guard_config(svc_apps_execution_guard)};
    tinyrt_package_verifier_t verifier = {.validate_wasm = tinyrt_runtime_validate_wasm,
                                          .aot_profile = svc_apps_aot_runtime_config.profile,
                                          .validate_aot = tinyrt_runtime_validate_aot,
#if CONFIG_TINYRT_REQUIRE_AOT
                                          .require_aot_on_install = true,
#endif
                                          .aot_ctx = &svc_apps_aot_runtime_config};
    tinyrt_manager_storage_t storage = {.load = load, .save = save, .kv_keys = TINYRT_KV_KEYS_MAX, .clear = clear, .now_ms = now,.debug_log=app_debug_log,.random_u32=app_random,.device=&svc_apps_device_api,
        .blob_read=tinyrt_port_blob_read,.save_state=tinyrt_port_save_state};
    if (e == TINYRT_OK)
        e = tinyrt_manager_open(&io, &verifier, &storage, &svc_apps_manager);
#if CONFIG_TINYRT_PERFORMANCE
    if (e == TINYRT_OK) e = tinyrt_manager_set_perf_clock(svc_apps_manager,NULL,perf_clock);
#endif
    if (e == TINYRT_OK)
        e = tinyrt_manager_set_execution_guard(svc_apps_manager, tinyrt_esp_execution_guard_config(svc_apps_execution_guard));
    if (e == TINYRT_OK) {
        tinyrt_manager_audio_t audio={0};
        if(svc_apps_audio_init(&audio)==TINYRT_OK)
            e=tinyrt_manager_set_audio(svc_apps_manager,&audio);
        else ESP_LOGW(TAG,"audio unavailable; application sound will be skipped");
    }
    if (e == TINYRT_OK) {
        esp_err_t err=bsp_haptic_init();
        if (err==ESP_OK) {
            tinyrt_manager_haptic_t haptic={NULL,haptic_pulse,haptic_stop};
            e=tinyrt_manager_set_haptic(svc_apps_manager,&haptic);
        } else if (err!=ESP_ERR_NOT_SUPPORTED)
            ESP_LOGW(TAG,"haptic unavailable: %s",esp_err_to_name(err));
    }
    xSemaphoreTake(svc_apps_lock, portMAX_DELAY);
    svc_apps_snapshot.ready = e == TINYRT_OK;
    svc_apps_snapshot.notice = e == TINYRT_OK && svc_apps_recovery_recovered()
                          ? SVC_APPS_NOTICE_RECOVERED : SVC_APPS_NOTICE_NONE;
    xSemaphoreGive(svc_apps_lock);
    if (e == TINYRT_OK) {
        if (svc_apps_refresh() == TINYRT_OK)
            svc_apps_state(SVC_APPS_READY, TINYRT_OK);
    } else
        svc_apps_state(SVC_APPS_DISABLED, e);
    if (e != TINYRT_OK) {
        ESP_LOGE(TAG, "init failed status=%d", e);
        tinyrt_manager_close(svc_apps_manager);
        svc_apps_manager = NULL;
        tinyrt_esp_execution_guard_destroy(svc_apps_execution_guard);
        svc_apps_execution_guard = NULL;
        tinyrt_runtime_system_shutdown();
        /* This is the final access to shared startup resources on failure.
         * The caller may reclaim them only after receiving this signal. */
        xSemaphoreGive(svc_apps_started);
        return false;
    }
    xSemaphoreGive(svc_apps_started);
    return true;
}

esp_err_t svc_apps_init(int32_t width, int32_t height) {
    if (svc_apps_queue)
        return ESP_ERR_INVALID_STATE;
    if (width < 1 || height < 1 || width > 1024 || height > 1024)
        return ESP_ERR_INVALID_ARG;
    svc_apps_viewport_w = width;
    svc_apps_viewport_h = height;
    esp_err_t err = ESP_ERR_NO_MEM;
    svc_apps_lock = xSemaphoreCreateMutex();
    svc_apps_started = xSemaphoreCreateBinary();
    svc_apps_queue = xQueueCreate(8, sizeof(svc_apps_request_t *));
    if (!svc_apps_lock || !svc_apps_started || !svc_apps_queue)
        goto fail_resources;
    err = app_frame_init();
    if (err != ESP_OK)
        goto fail_resources;
    svc_apps_work_frame = app_frame_back();
    app_perf_init();
    esp_pthread_cfg_t cfg = esp_pthread_get_default_config();
    cfg.stack_size = 24576;
    cfg.thread_name = "tinyrt";
    cfg.prio = 4;
#if CONFIG_FREERTOS_NUMBER_OF_CORES > 1
    /* Guest 仿真与 UI 栅格化固定在不同核，避免重负载相互抢占。 */
    cfg.pin_to_core = 1;
#endif
    err = esp_pthread_set_cfg(&cfg);
    if (err != ESP_OK)
        goto fail_resources;
    pthread_t thread;
    if (pthread_create(&thread, NULL, svc_apps_worker, NULL) != 0) {
        err = ESP_ERR_NO_MEM;
        goto fail_resources;
    }
    pthread_detach(thread);
    if (xSemaphoreTake(svc_apps_started, pdMS_TO_TICKS(30000)) != pdTRUE)
        return ESP_ERR_TIMEOUT;
    if (!svc_apps_snapshot.ready) {
        err = ESP_FAIL;
        goto fail_resources;
    }
    err = svc_apps_management_configure();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "BLE init failed: %s", esp_err_to_name(err));
    }
    return err;

fail_resources:
    /* Either no worker started, or its failure signal completed owner cleanup.
     * A startup timeout returns above and leaves these resources with worker. */
    (void)app_frame_deinit();
    svc_apps_work_frame = NULL;
    if (svc_apps_queue)
        vQueueDelete(svc_apps_queue);
    svc_apps_queue = NULL;
    if (svc_apps_started)
        vSemaphoreDelete(svc_apps_started);
    svc_apps_started = NULL;
    if (svc_apps_lock)
        vSemaphoreDelete(svc_apps_lock);
    svc_apps_lock = NULL;
    return err;
}
