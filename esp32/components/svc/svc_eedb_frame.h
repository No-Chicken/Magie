#pragma once
/* EEDB 帧编解码与命令长度表，纯 C，主机测试直接编译。格式见 tools/docs/EEDB.md。
 * "EEDB" | ver:u8=1 | type:u8 | seq:u32 | length:u32 | payload | crc32:u32，小端，
 * CRC32（与 zlib 相同）覆盖 ver..payload。响应 type|0x80，payload 以 status:u16 开头。 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SVC_EEDB_VERSION   1u
#define SVC_EEDB_HEADER    14u
#define SVC_EEDB_REQ_MAX   262u
#define SVC_EEDB_DATA_MAX  4096u
#define SVC_EEDB_FRAME_MAX (SVC_EEDB_HEADER + 2u + SVC_EEDB_DATA_MAX + 4u)

enum {
    SVC_EEDB_HELLO = 0x01, SVC_EEDB_STATUS = 0x02, SVC_EEDB_REBOOT = 0x03, SVC_EEDB_CRASHLOG = 0x04,
#ifdef MAGIE_BLE_HIL
    SVC_EEDB_HIL_PUBLIC_CHALLENGE = 0x05,
#endif
    SVC_EEDB_TOUCH = 0x10, SVC_EEDB_TAP = 0x11, SVC_EEDB_SWIPE = 0x12,
    SVC_EEDB_KEY = 0x20, SVC_EEDB_GAMEPAD = 0x21, SVC_EEDB_MOTION = 0x22,
    SVC_EEDB_TEXT_FOCUS = 0x23, SVC_EEDB_TEXT_COMMIT = 0x24,
    SVC_EEDB_CAPTURE = 0x30, SVC_EEDB_READ = 0x31, SVC_EEDB_RELEASE = 0x32,
    SVC_EEDB_UI_TREE = 0x40, SVC_EEDB_UI_PAGE = 0x41,
    SVC_EEDB_APP_LIST = 0x50, SVC_EEDB_APP_LAUNCH = 0x51, SVC_EEDB_APP_STOP = 0x52, SVC_EEDB_APP_REMOVE = 0x53,
    SVC_EEDB_MIC_START = 0x60, SVC_EEDB_MIC_READ = 0x61, SVC_EEDB_MIC_CLOSE = 0x62,
};

enum {
    SVC_EEDB_OK = 0, SVC_EEDB_BAD_LEN = 1, SVC_EEDB_BAD_ARG = 2, SVC_EEDB_BUSY = 3,
    SVC_EEDB_NOT_SUPPORTED = 4, SVC_EEDB_PRIVATE = 5, SVC_EEDB_RATE_LIMIT = 6,
    SVC_EEDB_NOT_FOUND = 7, SVC_EEDB_TIMEOUT = 8, SVC_EEDB_FAILED = 9,
};

#define SVC_EEDB_APP_ID_LEN 64u
#define SVC_EEDB_TEXT_SECRET 1u

/* 输入为已验证的焦点元数据，out 容量至少为 10 + 32 + 256 字节。 */
size_t svc_eedb_focus_payload(uint8_t *out, uint32_t token, uint8_t flags, uint16_t max,
                              const char *hint, uint8_t hint_len, const uint8_t *value, uint16_t value_len);

uint32_t svc_eedb_crc32(const uint8_t *data, size_t n);
/* 命令的请求 payload 必须正好这么长；未知命令返回 -1。 */
int svc_eedb_request_size(uint8_t type);

typedef struct {
    uint8_t buf[SVC_EEDB_HEADER + SVC_EEDB_REQ_MAX + 4u];
    size_t used;
    size_t remaining;
    uint32_t dropped;
} svc_eedb_rx_t;
typedef struct {
    uint8_t type;
    uint32_t seq, length;
    const uint8_t *payload;   /* 仅回调期间有效。 */
} svc_eedb_req_t;
/* 同一串口按外层帧分派。EEOT 直接流入现有 OTA 缓冲，EEDB 校验后同步分派。 */
void svc_eedb_receive(svc_eedb_rx_t *rx, const uint8_t *data, size_t size, size_t ota_max,
                      void (*eedb)(const svc_eedb_req_t *), void (*eeot)(const uint8_t *, size_t, bool));
void svc_eedb_rx_reset(svc_eedb_rx_t *rx);
/* 编码响应帧；容量不足或数据超长返回 0。 */
size_t svc_eedb_encode(uint8_t type, uint32_t seq, uint16_t status, const void *data, size_t length,
                       uint8_t *out, size_t capacity);
