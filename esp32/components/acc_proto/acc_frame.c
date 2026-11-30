#include "acc_frame.h"
#include "acc_wipe.h"

#include <string.h>

uint16_t acc_crc16(const uint8_t *data, size_t n)
{
    /* 不查表：8 位外设 MCU 也算得起，64 字节帧只要几十微秒。 */
    uint16_t crc = 0xFFFF;
    while (n--) {
        crc ^= (uint16_t)(*data++ << 8);
        for (int i = 0; i < 8; i++)
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
    }
    return crc;
}

size_t acc_cobs_encode(const uint8_t *in, size_t n, uint8_t *out)
{
    /* code 字节记录到下一个 0 的距离；满 254 个非零字节就另起一块。 */
    size_t code_at = 0, o = 1;
    uint8_t code = 1;
    for (size_t i = 0; i < n; i++) {
        if (in[i]) {
            out[o++] = in[i];
            if (++code != 0xFF) continue;
        }
        out[code_at] = code;
        code_at = o++;
        code = 1;
    }
    out[code_at] = code;
    return o;
}

size_t acc_cobs_decode(const uint8_t *in, size_t n, uint8_t *out)
{
    /* 输出位置永远不超过读取位置，因此允许原地解码。 */
    size_t i = 0, o = 0;
    while (i < n) {
        uint8_t code = in[i++];
        if (!code || i + code - 1 > n) return 0;
        for (uint8_t k = 1; k < code; k++) {
            if (!in[i]) return 0;
            out[o++] = in[i++];
        }
        if (code != 0xFF && i < n) out[o++] = 0;
    }
    return o;
}

size_t acc_frame_encode(uint8_t type, uint8_t seq, const void *payload, uint8_t len,
                        uint8_t out[ACC_FRAME_MAX])
{
    if (len > ACC_PAYLOAD_MAX || (len && !payload)) return 0;
    out[0] = ACC_PROTO_VERSION;
    out[1] = type;
    out[2] = seq;
    out[3] = len;
    if (len) memcpy(out + ACC_FRAME_HEADER, payload, len);
    size_t n = ACC_FRAME_HEADER + len;
    uint16_t crc = acc_crc16(out, n);
    out[n++] = (uint8_t)crc;
    out[n++] = (uint8_t)(crc >> 8);
    return n;
}

int acc_frame_decode(const uint8_t *buf, size_t n, acc_frame_t *out)
{
    if (n < ACC_FRAME_MIN || n > ACC_FRAME_MAX) return ACC_FRAME_ERR_SHORT;
    if ((size_t)ACC_FRAME_HEADER + buf[3] + 2u != n) return ACC_FRAME_ERR_LEN;
    if (acc_crc16(buf, n - 2) != (uint16_t)(buf[n - 2] | buf[n - 1] << 8)) return ACC_FRAME_ERR_CRC;
    if (buf[0] != ACC_PROTO_VERSION) return ACC_FRAME_ERR_VER;
    out->type = buf[1];
    out->seq = buf[2];
    out->len = buf[3];
    out->payload = buf + ACC_FRAME_HEADER;
    return 0;
}

size_t acc_uart_rx_feed(acc_uart_rx_t *rx, uint8_t byte, uint8_t frame[ACC_FRAME_MAX])
{
    if (byte) {
        if (rx->discarding) return 0;
        if (rx->n == sizeof(rx->buf)) {
            /* 超长还没见到 0x00：丢弃直到下一个分隔符。 */
            rx->discarding = true;
            acc_wipe(rx->buf, rx->n);
            rx->overflows++;
            return 0;
        }
        rx->buf[rx->n++] = byte;
        return 0;
    }
    size_t n = rx->n;
    bool discarding = rx->discarding;
    rx->n = 0;
    rx->discarding = false;
    /* 连续 0x00 产生的空帧合法，发送方可以用它冲掉对端残留的半帧。 */
    if (discarding || !n) return 0;
    size_t len = acc_cobs_decode(rx->buf, n, rx->buf);
    if (!len || len > ACC_FRAME_MAX) {
        acc_wipe(rx->buf, n);
        rx->cobs_errors++;
        return 0;
    }
    memcpy(frame, rx->buf, len);
    acc_wipe(rx->buf, n);
    return len;
}
