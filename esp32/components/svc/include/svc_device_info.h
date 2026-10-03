#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

/* 设备构建绑定版本；SDK 指随该固件构建的 SDK，不是手机本地安装版本。 */
typedef struct {
    const char *firmware_version;
    const char *tinyrt_version;
    const char *sdk_version;
    const char *esp_idf_version;
    const char *lvgl_version;
    const char *firmware_build;
} svc_device_info_t;

/** 返回只读静态快照，可在任意服务/UI 任务中读取。 */
const svc_device_info_t *svc_device_info_get(void);
/** schema 1 JSON，共用 BLE 和 USB；不足时返回 0，绝不截断回复。 */
size_t svc_device_info_json(char *data, size_t capacity);
#ifdef __cplusplus
}
#endif
