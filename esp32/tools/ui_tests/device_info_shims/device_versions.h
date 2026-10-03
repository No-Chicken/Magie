#pragma once
extern char test_tinyrt_version[256],test_sdk_version[32],test_lvgl_version[32];
#define SVC_BUILT_TINYRT_VERSION test_tinyrt_version
#define SVC_BUILT_SDK_VERSION test_sdk_version
#define SVC_BUILT_LVGL_VERSION test_lvgl_version
/* A stale build-time firmware value must not replace the running descriptor. */
#define SVC_BUILT_FIRMWARE_VERSION "stale-build-value"
