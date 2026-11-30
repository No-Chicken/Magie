#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "svc_eedb_frame.h"

/* 与 tools/tests/test_eedb_proto.py 共用的 TAP 和 CRASHLOG 测试向量。 */
static const uint8_t TAP_REQ[] = {0x45, 0x45, 0x44, 0x42, 0x01, 0x11, 0x07, 0x00, 0x00, 0x00, 0x06, 0x00,
                                  0x00, 0x00, 0xE9, 0x00, 0x78, 0x00, 0x00, 0x00, 0xDD, 0x86, 0x59, 0x48};
static const uint8_t TAP_OK[] = {0x45, 0x45, 0x44, 0x42, 0x01, 0x91, 0x07, 0x00, 0x00, 0x00,
                                 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0xE6, 0x1E, 0xFD, 0x57};

static const uint8_t CRASHLOG_REQ[] = {0x45, 0x45, 0x44, 0x42, 0x01, 0x04, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00,
                                       0x00, 0x00, 0xF1, 0x49, 0x41, 0x82};
static const uint8_t CRASHLOG_MISSING[] = {0x45, 0x45, 0x44, 0x42, 0x01, 0x84, 0x08, 0x00, 0x00, 0x00, 0x02, 0x00,
                                           0x00, 0x00, 0x07, 0x00, 0x25, 0xBB, 0x16, 0x36};

static int feed_all(svc_eedb_rx_t *rx, const uint8_t *data, size_t n, svc_eedb_req_t *req)
{
    int frames = 0;
    for (size_t i = 0; i < n; i++) frames += svc_eedb_feed(rx, data[i], req);
    return frames;
}

int main(void)
{
    assert(svc_eedb_crc32((const uint8_t *)"123456789", 9) == 0xCBF43926u);

    svc_eedb_rx_t rx = {0};
    svc_eedb_req_t req = {0};
    assert(feed_all(&rx, TAP_REQ, sizeof(TAP_REQ), &req) == 1);
    assert(req.type == SVC_EEDB_TAP && req.seq == 7 && req.length == 6);
    assert(req.payload[0] == 0xE9 && req.payload[2] == 0x78);
    assert((int)req.length == svc_eedb_request_size(req.type));

    uint8_t out[SVC_EEDB_FRAME_MAX];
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
