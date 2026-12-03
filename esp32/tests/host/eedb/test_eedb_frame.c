#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "svc_eedb_frame.h"

/* 与 Python 主机共用的固定帧测试向量。 */
static const uint8_t FOCUS_REQ[] = {0x45, 0x45, 0x44, 0x42, 0x01, 0x23, 0x07, 0x00, 0x00,
                                    0x00, 0x00, 0x00, 0x00, 0x00, 0x37, 0xB4, 0xF1, 0xBD};
static const uint8_t TAP_REQ[] = {0x45, 0x45, 0x44, 0x42, 0x01, 0x11, 0x07, 0x00, 0x00, 0x00, 0x06, 0x00,
                                  0x00, 0x00, 0xE9, 0x00, 0x78, 0x00, 0x00, 0x00, 0xDD, 0x86, 0x59, 0x48};
static const uint8_t TAP_OK[] = {0x45, 0x45, 0x44, 0x42, 0x01, 0x91, 0x07, 0x00, 0x00, 0x00,
                                 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0xE6, 0x1E, 0xFD, 0x57};

static const uint8_t CRASHLOG_REQ[] = {0x45, 0x45, 0x44, 0x42, 0x01, 0x04, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00,
                                       0x00, 0x00, 0xF1, 0x49, 0x41, 0x82};
static const uint8_t CRASHLOG_MISSING[] = {0x45, 0x45, 0x44, 0x42, 0x01, 0x84, 0x08, 0x00, 0x00, 0x00, 0x02, 0x00,
                                           0x00, 0x00, 0x07, 0x00, 0x25, 0xBB, 0x16, 0x36};

static int frames, ota_frames;
static uint8_t payload[SVC_EEDB_REQ_MAX], ota_data[512];
static size_t ota_size;
static svc_eedb_req_t received;
static void capture(const svc_eedb_req_t *req)
{
    ++frames;
    memcpy(payload, req->payload, req->length);
    received = *req;
    received.payload = payload;
}
static void ota(const uint8_t *data, size_t size, bool first)
{
    if (first) { ++ota_frames; ota_size = 0; }
    assert(size <= sizeof(ota_data) - ota_size);
    memcpy(ota_data + ota_size, data, size);
    ota_size += size;
}
static int feed_all(svc_eedb_rx_t *rx, const uint8_t *data, size_t n, svc_eedb_req_t *req)
{
    frames = 0;
    for (size_t i = 0; i < n; i++) svc_eedb_receive(rx, data + i, 1, sizeof(ota_data), capture, ota);
    *req = received;
    return frames;
}

static size_t request(uint8_t *out, const char *magic, uint8_t type, const uint8_t *p, size_t len)
{
    memcpy(out, magic, 4);
    out[4] = 1; out[5] = type;
    memset(out + 6, 0, 8);
    out[10] = (uint8_t)len; out[11] = (uint8_t)(len >> 8);
    if (len) memcpy(out + 14, p, len);
    uint32_t crc = svc_eedb_crc32(out + 4, 10 + len);
    for (unsigned i = 0; i < 4; ++i) out[14 + len + i] = (uint8_t)(crc >> (i * 8));
    return 18 + len;
}

static void test_shared_stream(void)
{
    uint8_t text[262] = {0}, stream[400], outer[128];
    svc_eedb_rx_t rx = {0};
    /* 两种外层帧都能透明承载另一种格式的字节。 */
    request(text + 6, "EEOT", 0x70, NULL, 0);
    size_t n = request(stream, "EEDB", SVC_EEDB_TEXT_COMMIT, text, sizeof(text));
    size_t ota_len = request(outer, "EEOT", 0x70, CRASHLOG_REQ, sizeof(CRASHLOG_REQ));
    memcpy(stream + n, outer, ota_len);
    memcpy(stream + n + ota_len, CRASHLOG_REQ, sizeof(CRASHLOG_REQ));
    size_t total = n + ota_len + sizeof(CRASHLOG_REQ);
    for (size_t chunk = 1; chunk <= total; chunk += 7) {
        frames = ota_frames = 0;
        for (size_t i = 0; i < total; i += chunk)
            svc_eedb_receive(&rx, stream + i, total - i < chunk ? total - i : chunk,
                             sizeof(ota_data), capture, ota);
        assert(frames == 2 && ota_frames == 1 && ota_size == ota_len && !memcmp(outer, ota_data, ota_len));
        assert(!rx.used && !rx.remaining && !rx.dropped);
        for (size_t i = 0; i < sizeof(rx.buf); ++i) assert(rx.buf[i] == 0);
    }
    svc_eedb_receive(&rx, stream, n - 1, sizeof(ota_data), capture, ota);
    assert(rx.remaining == 1);
    svc_eedb_rx_reset(&rx);
    for (size_t i = 0; i < sizeof(rx.buf); ++i) assert(rx.buf[i] == 0);
}

int main(void)
{
    assert(svc_eedb_crc32((const uint8_t *)"123456789", 9) == 0xCBF43926u);

    svc_eedb_rx_t rx = {0};
    svc_eedb_req_t req = {0};
    assert(feed_all(&rx, FOCUS_REQ, sizeof(FOCUS_REQ), &req) == 1);
    assert(req.type == SVC_EEDB_TEXT_FOCUS && req.seq == 7 && req.length == 0);
    assert(feed_all(&rx, TAP_REQ, sizeof(TAP_REQ), &req) == 1);
    assert(req.type == SVC_EEDB_TAP && req.seq == 7 && req.length == 6);
    assert(req.payload[0] == 0xE9 && req.payload[2] == 0x78);
    assert((int)req.length == svc_eedb_request_size(req.type));

    uint8_t out[SVC_EEDB_FRAME_MAX];
    memset(out, 0xa5, sizeof(out));
    assert(svc_eedb_focus_payload(out, 7, SVC_EEDB_TEXT_SECRET, 32, "key", 3, NULL, 6) == 13);
    assert(out[8] == 6 && out[9] == 0 && !memcmp(out + 10, "key", 3) && out[13] == 0xa5);
    assert(svc_eedb_focus_payload(out, 8, 0, 32, "net", 3, (const uint8_t *)"abc", 3) == 16);
    assert(out[8] == 3 && out[9] == 0 && !memcmp(out + 10, "netabc", 6) && out[16] == 0xa5);
    assert(svc_eedb_encode(SVC_EEDB_TAP, 7, SVC_EEDB_OK, NULL, 0, out, sizeof(out)) == sizeof(TAP_OK));
    assert(!memcmp(out, TAP_OK, sizeof(TAP_OK)));

    assert(feed_all(&rx, CRASHLOG_REQ, sizeof(CRASHLOG_REQ), &req) == 1);
    assert(req.type == SVC_EEDB_CRASHLOG && req.seq == 8 && req.length == 0);
    assert((int)req.length == svc_eedb_request_size(req.type));
    assert(svc_eedb_encode(req.type, req.seq, SVC_EEDB_NOT_FOUND, NULL, 0, out, sizeof(out)) ==
           sizeof(CRASHLOG_MISSING));
    assert(!memcmp(out, CRASHLOG_MISSING, sizeof(CRASHLOG_MISSING)));

    /* 日志文本、"EEE" 重叠前缀、坏 CRC、超长 length 混在一起：只有好帧被取出。 */
    uint8_t stream[256];
    size_t n = 0;
    const char *log = "I (123) ui: hello EEE";
    memcpy(stream + n, log, strlen(log)); n += strlen(log);
    memcpy(stream + n, TAP_REQ + 1, sizeof(TAP_REQ) - 1); n += sizeof(TAP_REQ) - 1;   /* 接在 "EEE" 后 */
    memcpy(stream + n, TAP_REQ, sizeof(TAP_REQ)); stream[n + 15] ^= 1; n += sizeof(TAP_REQ);
    const uint8_t huge[] = {'E', 'E', 'D', 'B', 1, 0x11, 0, 0, 0, 0, 0xFF, 0xFF, 0, 0};
    memcpy(stream + n, huge, sizeof(huge)); n += sizeof(huge);
    memcpy(stream + n, TAP_REQ, sizeof(TAP_REQ)); n += sizeof(TAP_REQ);
    memset(&rx, 0, sizeof(rx));
    assert(feed_all(&rx, stream, n, &req) == 2);
    assert(rx.dropped == 2 && req.type == SVC_EEDB_TAP);

    /* 命令长度表：未知命令 -1，定长命令与文档一致。 */
    assert(svc_eedb_request_size(0x7E) == -1);
    assert(svc_eedb_request_size(SVC_EEDB_TEXT_FOCUS) == 0 && svc_eedb_request_size(SVC_EEDB_TEXT_COMMIT) == 262);
    test_shared_stream();
    assert(svc_eedb_request_size(0x05) == -1); /* 普通开发版没有 HIL 公开挑战命令。 */
    assert(svc_eedb_request_size(SVC_EEDB_MIC_START) == 6);
    assert(svc_eedb_request_size(SVC_EEDB_MIC_READ) == 0 && svc_eedb_request_size(SVC_EEDB_MIC_CLOSE) == 0);
    assert(svc_eedb_request_size(SVC_EEDB_GAMEPAD) == 11 && svc_eedb_request_size(SVC_EEDB_APP_LAUNCH) == 64);
    assert(svc_eedb_request_size(SVC_EEDB_HELLO) == 0 && svc_eedb_request_size(SVC_EEDB_SWIPE) == 10);

    /* 编码边界：数据超过 4096 或容量不足返回 0。 */
    static uint8_t big[SVC_EEDB_DATA_MAX + 1];
    assert(svc_eedb_encode(SVC_EEDB_READ, 1, 0, big, SVC_EEDB_DATA_MAX, out, sizeof(out)) == SVC_EEDB_FRAME_MAX);
    assert(svc_eedb_encode(SVC_EEDB_READ, 1, 0, big, SVC_EEDB_DATA_MAX + 1, out, sizeof(out)) == 0);
    assert(svc_eedb_encode(SVC_EEDB_READ, 1, 0, NULL, 0, out, 19) == 0);
    puts("eedb frame tests passed");
    return 0;
}
