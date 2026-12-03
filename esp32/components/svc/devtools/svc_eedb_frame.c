#include "../svc_eedb_frame.h"

#include <string.h>

static const uint8_t MAGIC[4] = {'E', 'E', 'D', 'B'};

static uint32_t get32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

size_t svc_eedb_focus_payload(uint8_t *out, uint32_t token, uint8_t flags, uint16_t max,
                              const char *hint, uint8_t hint_len, const uint8_t *value, uint16_t value_len)
{
    put32(out, token);
    out[4] = flags;
    out[5] = (uint8_t)max;
    out[6] = (uint8_t)(max >> 8);
    out[7] = hint_len;
    out[8] = (uint8_t)value_len;
    out[9] = (uint8_t)(value_len >> 8);
    if (hint_len) memcpy(out + 10, hint, hint_len);
    size_t value_bytes = (flags & SVC_EEDB_TEXT_SECRET) ? 0 : value_len;
    if (value_bytes) memcpy(out + 10 + hint_len, value, value_bytes);
    return 10u + hint_len + value_bytes;
}

uint32_t svc_eedb_crc32(const uint8_t *data, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    while (n--) {
        crc ^= *data++;
        for (int i = 0; i < 8; i++) crc = (crc >> 1) ^ ((crc & 1u) ? 0xEDB88320u : 0u);
    }
    return ~crc;
}

int svc_eedb_request_size(uint8_t type)
{
    switch (type) {
#ifdef MAGIE_BLE_HIL
    case SVC_EEDB_HIL_PUBLIC_CHALLENGE:
#endif
    case SVC_EEDB_HELLO: case SVC_EEDB_STATUS: case SVC_EEDB_REBOOT: case SVC_EEDB_CRASHLOG:
    case SVC_EEDB_RELEASE: case SVC_EEDB_UI_PAGE: case SVC_EEDB_APP_LIST: case SVC_EEDB_APP_STOP:
    case SVC_EEDB_MIC_READ: case SVC_EEDB_MIC_CLOSE: case SVC_EEDB_TEXT_FOCUS:
        return 0;
    case SVC_EEDB_MIC_START: return 6;  /* blocks:u32 gain:i8 features:u8 */
    case SVC_EEDB_TOUCH: return 5;      /* action:u8 x:i16 y:i16 */
    case SVC_EEDB_TAP: return 6;        /* x:i16 y:i16 hold_ms:u16 */
    case SVC_EEDB_SWIPE: return 10;     /* x1 y1 x2 y2:i16 ms:u16 */
    case SVC_EEDB_KEY: return 2;        /* key:u8 action:u8 */
    case SVC_EEDB_GAMEPAD: return 11;   /* buttons:u32 lx ly rx ry:i8 lt rt:u8 connected:u8 */
    case SVC_EEDB_MOTION: return 7;     /* enable:u8 ax ay az:i16 */
    case SVC_EEDB_TEXT_COMMIT: return 262; /* token:u32 length:u16 text[256] */
    case SVC_EEDB_CAPTURE: return 1;    /* scale:u8 */
    case SVC_EEDB_READ: return 6;       /* offset:u32 len:u16 */
    case SVC_EEDB_UI_TREE: return 1;    /* max_nodes:u8 */
    case SVC_EEDB_APP_LAUNCH: case SVC_EEDB_APP_REMOVE: return (int)SVC_EEDB_APP_ID_LEN;
    default: return -1;
    }
}

void svc_eedb_rx_reset(svc_eedb_rx_t *rx)
{
    volatile uint8_t *p = rx->buf;
    for (size_t i = 0; i < rx->used; ++i) p[i] = 0;
    rx->used = rx->remaining = 0;
}

static void header_byte(svc_eedb_rx_t *rx, uint8_t b)
{
    if (rx->used >= 4 || (rx->used < 2 && b == 'E') ||
        (rx->used == 2 && (b == 'D' || b == 'O')) ||
        (rx->used == 3 && b == (rx->buf[2] == 'D' ? 'B' : 'T'))) {
        rx->buf[rx->used++] = b;
    } else if (b != 'E') {
        rx->used = 0;
    } else if (rx->used != 2) {
        rx->buf[0] = b;
        rx->used = 1;
    }
}

void svc_eedb_receive(svc_eedb_rx_t *rx, const uint8_t *data, size_t size, size_t ota_max,
                      void (*eedb)(const svc_eedb_req_t *), void (*eeot)(const uint8_t *, size_t, bool))
{
    while (size) {
        if (!rx->remaining) {
            header_byte(rx, *data++);
            --size;
            if (rx->used != SVC_EEDB_HEADER) continue;
            bool ota = rx->buf[2] == 'O';
            uint32_t len = get32(rx->buf + 10);
            if (rx->buf[4] != SVC_EEDB_VERSION || len > (ota ? ota_max : SVC_EEDB_REQ_MAX)) {
                ++rx->dropped;
                svc_eedb_rx_reset(rx);
                continue;
            }
            rx->remaining = (size_t)len + 4;
            if (ota) eeot(rx->buf, rx->used, true);
        } else {
            size_t n = size < rx->remaining ? size : rx->remaining;
            bool ota = rx->buf[2] == 'O';
            if (ota) {
                eeot(data, n, false);
            } else {
                memcpy(rx->buf + rx->used, data, n);
                rx->used += n;
            }
            data += n;
            size -= n;
            rx->remaining -= n;
            if (rx->remaining) continue;
            if (!ota) {
                if (svc_eedb_crc32(rx->buf + 4, rx->used - 8) == get32(rx->buf + rx->used - 4)) {
                    svc_eedb_req_t req = {rx->buf[5], get32(rx->buf + 6), get32(rx->buf + 10),
                                          rx->buf + SVC_EEDB_HEADER};
                    eedb(&req);
                } else ++rx->dropped;
            }
            svc_eedb_rx_reset(rx);
        }
    }
}

size_t svc_eedb_encode(uint8_t type, uint32_t seq, uint16_t status, const void *data, size_t length,
                       uint8_t *out, size_t capacity)
{
    size_t total = SVC_EEDB_HEADER + 2u + length + 4u;
    if (length > SVC_EEDB_DATA_MAX || capacity < total || (length && !data)) return 0;
    memcpy(out, MAGIC, sizeof(MAGIC));
    out[4] = SVC_EEDB_VERSION;
    out[5] = (uint8_t)(type | 0x80u);
    put32(out + 6, seq);
    put32(out + 10, (uint32_t)(2u + length));
    out[14] = (uint8_t)status;
    out[15] = (uint8_t)(status >> 8);
    if (length) memcpy(out + 16, data, length);
    put32(out + total - 4u, svc_eedb_crc32(out + 4, total - 8u));
    return total;
}
