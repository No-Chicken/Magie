#include "svc_device_info.h"
#include "device_versions.h"
#include "tinyrt_package.h"
#include "esp_app_desc.h"
#include "esp_idf_version.h"
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include "sdkconfig.h"

/* 开发固件带 EEDB 调试桥，手机端与 ota.py 据此识别。 */
#if CONFIG_MAGIE_EEDB
#define INFO_EEDB ",\"eedb\":true"
#else
#define INFO_EEDB ""
#endif

static pthread_once_t s_once = PTHREAD_ONCE_INIT;
static svc_device_info_t s_info;
static char s_build[17];

static void initialize(void)
{
    const esp_app_desc_t *app = esp_app_get_description();
    static const char hex[] = "0123456789abcdef";
    for (unsigned i = 0; i < 8; ++i) {
        s_build[2*i] = hex[app->app_elf_sha256[i] >> 4];
        s_build[2*i+1] = hex[app->app_elf_sha256[i] & 15];
    }
    s_info = (svc_device_info_t){
        .firmware_version = app->version,
        .tinyrt_version = SVC_BUILT_TINYRT_VERSION,
        .sdk_version = SVC_BUILT_SDK_VERSION,
        .esp_idf_version = esp_get_idf_version(),
        .lvgl_version = SVC_BUILT_LVGL_VERSION,
        .firmware_build = s_build,
    };
}

const svc_device_info_t *svc_device_info_get(void)
{
    pthread_once(&s_once, initialize);
    return &s_info;
}

size_t svc_device_info_json(char *data, size_t capacity)
{
    if (!data || !capacity) return 0;
    data[0] = 0;
    const svc_device_info_t *info = svc_device_info_get();
    const char *values[] = {info->firmware_version, info->tinyrt_version, info->sdk_version,
                           info->esp_idf_version, info->lvgl_version, info->firmware_build};
    /* 构建版本为 ASCII，JSON 禁止未转义的引号/控制字符；无效时不发截断信息。 */
    for (unsigned i = 0; i < sizeof(values)/sizeof(values[0]); ++i) {
        if (!values[i]) return 0;
        for (const unsigned char *p = (const unsigned char *)values[i]; *p; ++p)
            if (*p < 32 || *p >= 127 || *p == '"' || *p == '\\') return 0;
    }
    int n = snprintf(data, capacity,
        "{\"schema\":1,\"abi\":%u,\"api_level\":%u,\"firmware\":\"%s\",\"tinyrt\":\"%s\",\"sdk\":\"%s\","
        "\"esp_idf\":\"%s\",\"lvgl\":\"%s\",\"build\":\"%s\",\"transports\":[\"ble\",\"usb\",\"wifi\"],\"perm\":1%s}",
        TINYRT_PACKAGE_ABI_VERSION, TINYRT_HOST_API_LEVEL, values[0], values[1], values[2], values[3], values[4], values[5], INFO_EEDB);
    if (n < 0 || (size_t)n >= capacity || n > 254) {data[0] = 0; return 0;}
    return (size_t)n;
}
