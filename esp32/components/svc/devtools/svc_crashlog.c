#include "svc_crashlog.h"

#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_rom_crc.h"
#include "esp_system.h"
#include "nvs.h"
#include "sdkconfig.h"

#if CONFIG_MAGIE_EEDB && CONFIG_LOG_VERSION_2
#define CRASHLOG_CAPTURE_EVENTS 1
#include <stdatomic.h>
#include "freertos/FreeRTOS.h"
#endif

static const char *TAG = "crashlog";

#define RTC_MAGIC    0x43525431u
#define RECORD_MAGIC 0x434c4731u
#define NVS_NS       "crashlog"
#define NVS_KEY      "record"
#define EVENT_COUNT  16u

typedef struct {
    char version[32];
    uint8_t build[8];
} image_t;

typedef struct {
    uint32_t magic;
    uint32_t image_crc;
    image_t image;
    uint32_t next_event;
    uint8_t events[EVENT_COUNT];
} run_t;

typedef struct {
    uint32_t magic;
    uint32_t count;
    uint32_t reason;
    uint32_t has_image;
    image_t image;
    uint8_t events[EVENT_COUNT];
} record_t;

static RTC_NOINIT_ATTR run_t s_run;
static record_t s_pending;

/* 持久化记录保存表项下标；编号保持稳定，新项追加到表尾。 */
static const struct {
    const char *text;
#if CRASHLOG_CAPTURE_EVENTS
    const char *format;
#define EVENT(fmt, description) {description, fmt}
#else
#define EVENT(fmt, description) {description}
#endif
} s_events[] = {
    EVENT(NULL, NULL),
    EVENT("reset reason: %d", "boot started"),
    EVENT("display init failed, skip", "display initialization failed"),
    EVENT("TinyRT unavailable: %s", "TinyRT initialization failed"),
    EVENT("running session=%lu app=%s version=%lu", "app running"),
    EVENT("start failed status=%d error=%s", "app start failed"),
    EVENT("start metadata failed status=%d error=%s", "app metadata failed"),
    EVENT("event failed status=%d error=%s", "app event failed"),
    EVENT("stop requested=%lu desired=%lu", "app stop requested"),
    EVENT("stop checkpoint failed status=%d error=%s", "app checkpoint failed"),
    EVENT("receiving %" PRIu32 " bytes -> +0x%06" PRIx32, "asset transfer started"),
    EVENT("write failed at 0x%06" PRIx32 ": %s", "asset write failed"),
    EVENT("OTA channel=%d open: %s", "OTA channel requested"),
    EVENT("image finish failed: %s", "OTA image verification failed"),
    EVENT("rebooting into new firmware", "OTA restart requested"),
};
#undef EVENT

#if CRASHLOG_CAPTURE_EVENTS
static portMUX_TYPE s_event_lock = portMUX_INITIALIZER_UNLOCKED;
static _Atomic(vprintf_like_t) s_previous_print = vprintf;
static _Thread_local bool s_printing;

static int capture_event(const char *format, va_list args)
{
    if (s_printing) {
        return 0;
    }
    s_printing = true;

    /* Log V2 分开传入前缀、正文和换行。仅匹配正文格式，避免保留应用名、
       设备地址、配对信息和作为参数传入的任意文本。 */
    for (size_t event = 1; event < sizeof(s_events) / sizeof(s_events[0]); event++) {
        if (strcmp(format, s_events[event].format) == 0) {
            portENTER_CRITICAL(&s_event_lock);
            uint32_t pos = s_run.next_event;
            s_run.events[pos] = (uint8_t)event;
            s_run.next_event = (pos + 1u) % EVENT_COUNT;
            portEXIT_CRITICAL(&s_event_lock);
            break;
        }
    }

    vprintf_like_t previous = atomic_load_explicit(&s_previous_print, memory_order_acquire);
    int written = previous(format, args);
    s_printing = false;
    return written;
}
#endif

static const char *reset_name(esp_reset_reason_t reason)
{
    switch (reason) {
    case ESP_RST_PANIC:      return "panic";
    case ESP_RST_INT_WDT:    return "int_wdt";
    case ESP_RST_TASK_WDT:   return "task_wdt";
    case ESP_RST_WDT:        return "wdt";
    case ESP_RST_BROWNOUT:   return "brownout";
    case ESP_RST_PWR_GLITCH: return "power_glitch";
    case ESP_RST_CPU_LOCKUP: return "cpu_lockup";
    default:                return NULL;
    }
}

static uint32_t image_crc(const image_t *image)
{
    return esp_rom_crc32_le(0, (const uint8_t *)image, sizeof(*image));
}

static bool version_valid(const char version[32])
{
    for (size_t i = 0; i < 32; i++) {
        char c = version[i];
        if (c == '\0') {
            return i != 0;
        }
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
              (c >= 'A' && c <= 'Z') || c == '.' || c == '-' || c == '_' || c == '+')) {
            return false;
        }
    }
    return false;
}

void svc_crashlog_begin(void)
{
#if CRASHLOG_CAPTURE_EVENTS
    portENTER_CRITICAL(&s_event_lock);
#endif
    memset(&s_pending, 0, sizeof(s_pending));
    esp_reset_reason_t reason = esp_reset_reason();
    if (reset_name(reason)) {
        s_pending.magic = RECORD_MAGIC;
        s_pending.reason = reason;

        /* 掉电或在初始化前再次异常时，RTC 现场可能不存在；仍保存复位原因。 */
        if (s_run.magic == RTC_MAGIC && s_run.image_crc == image_crc(&s_run.image) &&
            version_valid(s_run.image.version)) {
            s_pending.has_image = 1;
            s_pending.image = s_run.image;
            if (s_run.next_event < EVENT_COUNT) {
                for (size_t i = 0; i < EVENT_COUNT; i++) {
                    s_pending.events[i] = s_run.events[(s_run.next_event + i) % EVENT_COUNT];
                }
            }
        }
    }

    const esp_app_desc_t *app = esp_app_get_description();
    memset(&s_run, 0, sizeof(s_run));
    memcpy(s_run.image.version, app->version, sizeof(s_run.image.version) - 1);
    memcpy(s_run.image.build, app->app_elf_sha256, sizeof(s_run.image.build));
    s_run.image_crc = image_crc(&s_run.image);
    s_run.magic = RTC_MAGIC;
#if CRASHLOG_CAPTURE_EVENTS
    portEXIT_CRITICAL(&s_event_lock);
    /* esp_log_set_vprintf 发布钩子后，其他任务可能立即调用它。此时先转发给默认输出。 */
    vprintf_like_t previous = esp_log_set_vprintf(capture_event);
    if (previous && previous != capture_event) {
        atomic_store_explicit(&s_previous_print, previous, memory_order_release);
    }
#endif
}

static esp_err_t load_record(nvs_handle_t handle, record_t *record)
{
    size_t size = sizeof(*record);
    esp_err_t err = nvs_get_blob(handle, NVS_KEY, record, &size);
    switch (err) {
    case ESP_ERR_NVS_NOT_FOUND: return ESP_ERR_NOT_FOUND;
    case ESP_ERR_NVS_TYPE_MISMATCH:
    case ESP_ERR_NVS_INVALID_LENGTH: return ESP_ERR_INVALID_RESPONSE;
    case ESP_OK: break;
    default: return err;
    }

    if (size != sizeof(*record) || record->magic != RECORD_MAGIC || !record->count ||
        !reset_name(record->reason) || record->has_image > 1 ||
        (record->has_image && !version_valid(record->image.version))) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    return ESP_OK;
}

void svc_crashlog_save(void)
{
    if (!s_pending.magic) {
        return;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &handle);
    if (err == ESP_OK) {
        if (!s_pending.count) {
            record_t last;
            err = load_record(handle, &last);
            if (err == ESP_OK || err == ESP_ERR_NOT_FOUND || err == ESP_ERR_INVALID_RESPONSE) {
                uint32_t count = err == ESP_OK ? last.count : 0;
                s_pending.count = count == UINT32_MAX ? count : count + 1u;
            }
        }
        if (s_pending.count) {
            /* 计数和内容写入同一个键；即使部分写入已生效，重试也复用同一计数。 */
            err = nvs_set_blob(handle, NVS_KEY, &s_pending, sizeof(s_pending));
            if (err == ESP_OK) {
                err = nvs_commit(handle);
            }
        }
        nvs_close(handle);
    }

    if (err == ESP_OK) {
        s_pending.magic = 0;
    } else {
        ESP_LOGW(TAG, "could not save previous reset: %s", esp_err_to_name(err));
    }
}

esp_err_t svc_crashlog_read(char *out, size_t capacity, size_t *length)
{
    if (!out || !length) {
        return ESP_ERR_INVALID_ARG;
    }
    *length = 0;
    if (!capacity) {
        return ESP_ERR_INVALID_SIZE;
    }
    out[0] = '\0';

    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NS, NVS_READONLY, &handle);
    if (err != ESP_OK) {
        return err == ESP_ERR_NVS_NOT_FOUND ? ESP_ERR_NOT_FOUND : err;
    }
    record_t record;
    err = load_record(handle, &record);
    nvs_close(handle);
    if (err != ESP_OK) {
        return err;
    }

    char build[17] = "unknown";
    if (record.has_image) {
        static const char hex[] = "0123456789abcdef";
        for (size_t i = 0; i < sizeof(record.image.build); i++) {
            build[2 * i] = hex[record.image.build[i] >> 4];
            build[2 * i + 1] = hex[record.image.build[i] & 15];
        }
    }

    int header = snprintf(out, capacity, "crashes=%" PRIu32 "\nreason=%s firmware=%s build=%s\n",
                          record.count, reset_name(record.reason),
                          record.has_image ? record.image.version : "unknown", build);
    if (header < 0 || (size_t)header >= capacity) {
        out[0] = '\0';
        return ESP_ERR_INVALID_SIZE;
    }

    size_t end = (size_t)header;
    for (size_t i = 0; i < EVENT_COUNT; i++) {
        uint8_t event = record.events[i];
        if (event == 0 || event >= sizeof(s_events) / sizeof(s_events[0])) {
            continue;
        }

        const char *text = s_events[event].text;
        size_t size = strlen(text);
        if (size + 1 >= capacity - end) {
            out[0] = '\0';
            return ESP_ERR_INVALID_SIZE;
        }
        memcpy(out + end, text, size);
        end += size;
        out[end++] = '\n';
    }

    out[end] = '\0';
    *length = end;
    return ESP_OK;
}
