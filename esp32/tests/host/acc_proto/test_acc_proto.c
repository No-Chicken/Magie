#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "acc_device_session.h"
#include "acc_host_session.h"

/* PROTOCOL.md 测试向量；tools/tests/test_acc_proto.py 校验同一组字节。 */
static const uint8_t PAD_INNER[] = {0x01, 0x10, 0x05, 0x0A, 0x01, 0x80, 0x00, 0x00, 0x7F,
                                    0x00, 0x00, 0x00, 0x00, 0x00, 0x4B, 0x98};
static const uint8_t PAD_WIRE[] = {0x07, 0x01, 0x10, 0x05, 0x0A, 0x01, 0x80, 0x01, 0x02,
                                   0x7F, 0x01, 0x01, 0x01, 0x01, 0x03, 0x4B, 0x98, 0x00};
static const uint8_t HELLO_INNER[] = {0x01, 0x01, 0x00, 0x16, 0x00, 0x01, 0x00, 0x00, 0x01, 0x00,
                                      0x00, 0x01, 0x0F, 0xF3, 0x00, 0x00, 0x00, 0x00, 0x07, 0x44,
                                      0x49, 0x59, 0x20, 0x50, 0x61, 0x64, 0x9E, 0x95};
static const uint8_t HELLO_WIRE[] = {0x03, 0x01, 0x01, 0x02, 0x16, 0x02, 0x01, 0x01, 0x02, 0x01,
                                     0x01, 0x04, 0x01, 0x0F, 0xF3, 0x01, 0x01, 0x01, 0x0B, 0x07,
                                     0x44, 0x49, 0x59, 0x20, 0x50, 0x61, 0x64, 0x9E, 0x95, 0x00};
static const uint8_t WELCOME_INNER[] = {0x01, 0x02, 0x00, 0x04, 0x00, 0x00, 0x01, 0x00, 0x39, 0xAC};
static const uint8_t WELCOME_WIRE[] = {0x03, 0x01, 0x02, 0x02, 0x04, 0x01, 0x02, 0x01, 0x03, 0x39, 0xAC, 0x00};

static const acc_hello_t DIY_PAD = {
    .caps = ACC_CAP_GAMEPAD, .product_id = 1, .fw_version = 0x0100,
    .buttons_present = 0xF30F, .name_len = 7, .name = "DIY Pad",
};

static size_t wire(const uint8_t *inner, size_t n, uint8_t *out)
{
    size_t len = acc_cobs_encode(inner, n, out);
    out[len++] = 0;
    return len;
}

/* ---- 宿主回调记录 ---- */
typedef struct {
    uint8_t frames[64][ACC_FRAME_MAX];
    size_t sizes[64];
    unsigned sent, pads, homes;
    acc_gamepad_t pad;
    bool connected;
} record_t;

static int record_send(void *ctx, const uint8_t *frame, size_t n)
{
    record_t *r = ctx;
    assert(r->sent < 64);
    memcpy(r->frames[r->sent], frame, n);
    r->sizes[r->sent++] = n;
    return 0;
}

static void record_pad(void *ctx, const acc_gamepad_t *state, bool connected)
{
    record_t *r = ctx;
    r->pad = *state;
    r->connected = connected;
    r->pads++;
}

static void record_home(void *ctx) { ((record_t *)ctx)->homes++; }

static record_t rec;
static const acc_host_ops_t HOST_OPS = {record_send, record_pad, record_home, &rec, NULL};

static uint8_t last_type(void)
{
    acc_frame_t f = {0};
    assert(rec.sent && !acc_frame_decode(rec.frames[rec.sent - 1], rec.sizes[rec.sent - 1], &f));
    return f.type;
}

static void frame_to_host(acc_host_t *h, uint32_t now, uint8_t type, uint8_t seq, const void *p, uint8_t len)
{
    uint8_t f[ACC_FRAME_MAX];
    size_t n = acc_frame_encode(type, seq, p, len, f);
    assert(n);
    acc_host_on_frame(h, now, f, n);
}

static void send_pad(acc_host_t *h, uint32_t now, uint8_t seq, const acc_gamepad_t *pad)
{
    uint8_t p[ACC_GAMEPAD_SIZE];
    acc_gamepad_pack(pad, p);
    frame_to_host(h, now, ACC_MSG_INPUT_GAMEPAD, seq, p, sizeof(p));
}

/* 进入 ACTIVE，时间停在 t=100。 */
static void active_host(acc_host_t *h)
{
    memset(&rec, 0, sizeof(rec));
    acc_host_init(h, &HOST_OPS);
    acc_host_rx_level(h, 0, true);
    acc_host_tick(h, 10);
    assert(h->phase == ACC_HOST_WAIT_HELLO);
    acc_host_on_frame(h, 100, HELLO_INNER, sizeof(HELLO_INNER));
    assert(h->phase == ACC_HOST_ACTIVE);
    memset(&rec, 0, sizeof(rec));
}

static void test_vectors(void)
{
    assert(acc_crc16((const uint8_t *)"123456789", 9) == 0x29B1);
    uint8_t inner[ACC_FRAME_MAX], out[ACC_WIRE_MAX];
    acc_gamepad_t pad = {.buttons = ACC_BTN_A | ACC_BTN_RIGHT, .lx = 127}, back = {0};
    uint8_t p[ACC_GAMEPAD_SIZE];
    acc_gamepad_pack(&pad, p);
    size_t n = acc_frame_encode(ACC_MSG_INPUT_GAMEPAD, 5, p, sizeof(p), inner);
    assert(n == sizeof(PAD_INNER) && !memcmp(inner, PAD_INNER, n));
    assert(wire(inner, n, out) == sizeof(PAD_WIRE) && !memcmp(out, PAD_WIRE, sizeof(PAD_WIRE)));
    acc_frame_t f = {0};
    assert(!acc_frame_decode(PAD_INNER, sizeof(PAD_INNER), &f) && acc_gamepad_unpack(f.payload, f.len, &back));
    assert(back.buttons == pad.buttons && back.lx == 127);

    uint8_t hp[ACC_HELLO_FIXED + ACC_HELLO_NAME_MAX];
    uint8_t hl = acc_hello_pack(&DIY_PAD, hp);
    n = acc_frame_encode(ACC_MSG_HELLO, 0, hp, hl, inner);
    assert(n == sizeof(HELLO_INNER) && !memcmp(inner, HELLO_INNER, n));
    assert(wire(inner, n, out) == sizeof(HELLO_WIRE) && !memcmp(out, HELLO_WIRE, sizeof(HELLO_WIRE)));

    const acc_welcome_t w = {.session = 1};
    uint8_t wp[ACC_WELCOME_SIZE];
    acc_welcome_pack(&w, wp);
    n = acc_frame_encode(ACC_MSG_WELCOME, 0, wp, sizeof(wp), inner);
    assert(n == sizeof(WELCOME_INNER) && !memcmp(inner, WELCOME_INNER, n));
    assert(wire(inner, n, out) == sizeof(WELCOME_WIRE) && !memcmp(out, WELCOME_WIRE, sizeof(WELCOME_WIRE)));
}

static void test_cobs_boundaries(void)
{
    static uint8_t in[600], enc[700], dec[700];
    static const uint8_t fills[] = {0x00, 0xFF, 0x01};
    for (size_t f = 0; f < sizeof(fills); f++) {
        for (size_t len = 0; len <= sizeof(in); len++) {
            memset(in, fills[f], len);
            if (f == 2) for (size_t i = 0; i < len; i++) in[i] = (uint8_t)(i % 255 + 1);
            size_t n = acc_cobs_encode(in, len, enc);
            assert(n <= len + len / 254 + 1 && !memchr(enc, 0, n));
            assert(acc_cobs_decode(enc, n, dec) == len || (len == 0 && n == 1));
            assert(!memcmp(dec, in, len));
        }
    }
    const uint8_t bad[] = {0x05, 0x11, 0x22};
    assert(acc_cobs_decode(bad, sizeof(bad), dec) == 0);
}

static void test_decode_rejects(void)
{
    acc_frame_t f = {0};
    uint8_t buf[ACC_FRAME_MAX + 1];
    memcpy(buf, PAD_INNER, sizeof(PAD_INNER));
    assert(acc_frame_decode(buf, 5, &f) == ACC_FRAME_ERR_SHORT);
    assert(acc_frame_decode(buf, ACC_FRAME_MAX + 1, &f) == ACC_FRAME_ERR_SHORT);
    assert(acc_frame_decode(buf, sizeof(PAD_INNER) - 1, &f) == ACC_FRAME_ERR_LEN);
    buf[5] ^= 1;
    assert(acc_frame_decode(buf, sizeof(PAD_INNER), &f) == ACC_FRAME_ERR_CRC);
    buf[5] ^= 1;
    uint8_t v2[ACC_FRAME_MAX];
    size_t n = acc_frame_encode(ACC_MSG_NOP, 0, NULL, 0, v2);
    v2[0] = 2;
    uint16_t crc = acc_crc16(v2, n - 2);
    v2[n - 2] = (uint8_t)crc;
    v2[n - 1] = (uint8_t)(crc >> 8);
    assert(acc_frame_decode(v2, n, &f) == ACC_FRAME_ERR_VER);
    uint8_t big[ACC_PAYLOAD_MAX + 1] = {0};
    assert(acc_frame_encode(0x10, 0, big, sizeof(big), v2) == 0);
    assert(acc_frame_encode(0x10, 0, big, ACC_PAYLOAD_MAX, v2) == ACC_FRAME_MAX);
    acc_gamepad_t pad;
    const uint8_t neg[ACC_GAMEPAD_SIZE] = {0, 0, 0, 0, 0x80, 0x81, 0, 0, 0, 0};
    assert(acc_gamepad_unpack(neg, sizeof(neg), &pad) && pad.lx == -127 && pad.ly == -127);
    assert(!acc_gamepad_unpack(neg, 9, &pad));
    acc_hello_t h;
    uint8_t hp[ACC_HELLO_FIXED + ACC_HELLO_NAME_MAX];
    acc_hello_t named = DIY_PAD;
    named.name[1] = '\n';
    uint8_t hl = acc_hello_pack(&named, hp);
    assert(acc_hello_unpack(hp, hl, &h) && !strcmp(h.name, "D?Y Pad"));
    assert(!acc_hello_unpack(hp, (uint8_t)(hl - 1), &h));
    hp[14] = 33;
    assert(!acc_hello_unpack(hp, (uint8_t)(ACC_HELLO_FIXED + 33), &h));
}

static void test_uart_rx(void)
{
    acc_uart_rx_t rx = {0};
    uint8_t frame[ACC_FRAME_MAX];
    size_t got = 0;
    /* 乱码 + 半帧拖累紧随其后的一帧，再下一帧恢复。 */
    const uint8_t junk[] = {0x00, 0x00, 0x55, 0xAA};
    for (size_t i = 0; i < sizeof(junk); i++) assert(!acc_uart_rx_feed(&rx, junk[i], frame));
    for (size_t i = 0; i < sizeof(PAD_WIRE); i++) got = acc_uart_rx_feed(&rx, PAD_WIRE[i], frame);
    for (size_t i = 0; i < sizeof(PAD_WIRE); i++) got = acc_uart_rx_feed(&rx, PAD_WIRE[i], frame);
    assert(got == sizeof(PAD_INNER) && !memcmp(frame, PAD_INNER, got));
    for (unsigned i = 0; i < ACC_WIRE_MAX + 5; i++) assert(!acc_uart_rx_feed(&rx, 0x42, frame));
    assert(!acc_uart_rx_feed(&rx, 0, frame) && rx.overflows == 1);
    for (size_t i = 0; i < sizeof(HELLO_WIRE); i++) got = acc_uart_rx_feed(&rx, HELLO_WIRE[i], frame);
    assert(got == sizeof(HELLO_INNER) && !memcmp(frame, HELLO_INNER, got));
}

static void test_presence(void)
{
    acc_host_t h;
    memset(&rec, 0, sizeof(rec));
    acc_host_init(&h, &HOST_OPS);
    acc_host_rx_level(&h, 100, true);
    acc_host_tick(&h, 109);
    assert(h.phase == ACC_HOST_ABSENT);
    acc_host_tick(&h, 110);
    assert(h.phase == ACC_HOST_WAIT_HELLO);
    acc_host_rx_level(&h, 200, false);
    acc_host_tick(&h, 249);
    assert(h.phase == ACC_HOST_WAIT_HELLO);
    acc_host_tick(&h, 250);
    assert(h.phase == ACC_HOST_ABSENT);
    /* ABSENT 时 UART 关着：即使有帧也不处理。 */
    acc_host_on_frame(&h, 260, HELLO_INNER, sizeof(HELLO_INNER));
    assert(h.phase == ACC_HOST_ABSENT && rec.sent == 0 && rec.pads == 0);
}

static void test_handshake_and_input(void)
{
    acc_host_t h;
    memset(&rec, 0, sizeof(rec));
    acc_host_init(&h, &HOST_OPS);
    acc_host_rx_level(&h, 0, true);   /* 开机时 RX 已为高 */
    acc_host_tick(&h, 10);
    acc_host_on_frame(&h, 20, HELLO_INNER, sizeof(HELLO_INNER));
    assert(h.phase == ACC_HOST_ACTIVE && h.session == 1 && h.hello.caps == 1 && !strcmp(h.hello.name, "DIY Pad"));
    assert(rec.sent == 1 && rec.sizes[0] == sizeof(WELCOME_INNER) && !memcmp(rec.frames[0], WELCOME_INNER, sizeof(WELCOME_INNER)));
    assert(rec.pads == 1 && rec.connected && rec.pad.buttons == 0);

    acc_host_on_frame(&h, 30, PAD_INNER, sizeof(PAD_INNER));
    assert(rec.pads == 2 && rec.pad.buttons == (ACC_BTN_A | ACC_BTN_RIGHT) && rec.pad.lx == 127);
    acc_host_on_frame(&h, 40, PAD_INNER, sizeof(PAD_INNER));
    assert(rec.pads == 2);   /* 心跳不重复投递 */
    assert(h.stats.seq_gap == 0);
}

static void test_home_and_reserved_bits(void)
{
    acc_host_t h;
    active_host(&h);
    acc_gamepad_t pad = {.buttons = ACC_BTN_HOME | 0x00020000u | ACC_BTN_B | 0x01000000u};
    send_pad(&h, 110, 1, &pad);
    assert(rec.homes == 1 && rec.pad.buttons == (ACC_BTN_B | 0x01000000u));
    send_pad(&h, 120, 2, &pad);
    assert(rec.homes == 1);
    pad.buttons = ACC_BTN_B;
    send_pad(&h, 130, 3, &pad);
    pad.buttons |= ACC_BTN_HOME;
    send_pad(&h, 140, 4, &pad);
    assert(rec.homes == 2);
}

static void test_host_state_and_timeout(void)
{
    acc_host_t h;
    active_host(&h);
    acc_host_tick(&h, 299);
    assert(rec.sent == 0);
    acc_host_tick(&h, 300);
    assert(rec.sent == 1 && last_type() == ACC_MSG_HOST_STATE);
    acc_gamepad_t pad = {.buttons = ACC_BTN_A};
    send_pad(&h, 310, 1, &pad);
    acc_host_tick(&h, 310 + ACC_HOST_TIMEOUT_MS - 1);
    assert(h.phase == ACC_HOST_ACTIVE);
    acc_host_tick(&h, 310 + ACC_HOST_TIMEOUT_MS);
    assert(h.phase == ACC_HOST_WAIT_HELLO && !rec.connected && rec.pad.buttons == 0);

    active_host(&h);
    acc_host_rx_level(&h, 150, false);
    acc_host_tick(&h, 100 + ACC_HOST_TIMEOUT_MS);
    assert(h.phase == ACC_HOST_ABSENT && !rec.connected);
}

static void test_rehello_rate_limit(void)
{
    acc_host_t h;
    memset(&rec, 0, sizeof(rec));
    acc_host_init(&h, &HOST_OPS);
    acc_host_rx_level(&h, 0, true);
    acc_host_tick(&h, 10);
    acc_gamepad_t pad = {.buttons = ACC_BTN_A};
    send_pad(&h, 20, 0, &pad);
    send_pad(&h, 50, 1, &pad);
    send_pad(&h, 119, 2, &pad);
    assert(rec.sent == 1 && last_type() == ACC_MSG_BYE && rec.frames[0][4] == ACC_BYE_REHELLO);
    send_pad(&h, 120, 3, &pad);
    assert(rec.sent == 2 && rec.pads == 0);
}

static void test_rehello_restart_and_bye(void)
{
    acc_host_t h;
    active_host(&h);
    acc_gamepad_t pad = {.buttons = ACC_BTN_X};
    send_pad(&h, 110, 1, &pad);
    /* 外设重启：先松开（仍连接），session 递增，回 WELCOME。 */
    acc_host_on_frame(&h, 120, HELLO_INNER, sizeof(HELLO_INNER));
    assert(h.phase == ACC_HOST_ACTIVE && h.session == 2 && rec.connected && rec.pad.buttons == 0);
    assert(last_type() == ACC_MSG_WELCOME && rec.frames[rec.sent - 1][6] == 2);
    send_pad(&h, 130, 1, &pad);
    const uint8_t reason = ACC_BYE_NORMAL;
    frame_to_host(&h, 140, ACC_MSG_BYE, 2, &reason, 1);
    assert(h.phase == ACC_HOST_WAIT_HELLO && !rec.connected && rec.pad.buttons == 0);
}

static void test_crc_fuse_and_class(void)
{
    acc_host_t h;
    active_host(&h);
    uint8_t bad[sizeof(PAD_INNER)];
    memcpy(bad, PAD_INNER, sizeof(bad));
    bad[6] ^= 1;
    for (unsigned i = 0; i < ACC_HOST_CRC_LIMIT; i++) acc_host_on_frame(&h, 110 + i * 10, bad, sizeof(bad));
    assert(h.phase == ACC_HOST_ACTIVE && h.stats.crc_err == ACC_HOST_CRC_LIMIT);
    acc_host_on_frame(&h, 400, bad, sizeof(bad));
    assert(h.phase == ACC_HOST_WAIT_HELLO && !rec.connected);

    memset(&rec, 0, sizeof(rec));
    acc_hello_t other = DIY_PAD;
    other.caps = 0;
    uint8_t hp[ACC_HELLO_FIXED + ACC_HELLO_NAME_MAX];
    uint8_t hl = acc_hello_pack(&other, hp);
    frame_to_host(&h, 500, ACC_MSG_HELLO, 0, hp, hl);
    assert(h.phase == ACC_HOST_WAIT_HELLO && last_type() == ACC_MSG_WELCOME && rec.frames[0][4] == ACC_WELCOME_CLASS);
}

static void test_types_and_rate_limit(void)
{
    acc_host_t h;
    active_host(&h);
    frame_to_host(&h, 110, 0x7A, 1, NULL, 0);
    frame_to_host(&h, 110, ACC_MSG_NOP, 2, NULL, 0);
    assert(h.stats.unknown_type == 0);
    frame_to_host(&h, 110, 0x12, 3, NULL, 0);
    assert(h.stats.unknown_type == 1);
    frame_to_host(&h, 110, ACC_MSG_INPUT_GAMEPAD, 10, NULL, 0);
    assert(h.stats.len_err == 1 && h.stats.seq_gap == 6);
    /* 新的 100 ms 窗口里第 51 帧起丢弃。 */
    for (unsigned i = 0; i <= ACC_HOST_RATE_LIMIT; i++) frame_to_host(&h, 1000, ACC_MSG_NOP, (uint8_t)(11 + i), NULL, 0);
    assert(h.stats.rate_drop == 1);
}

static void test_random_stream(void)
{
    acc_host_t h;
    active_host(&h);
    acc_uart_rx_t rx = {0};
    uint8_t frame[ACC_FRAME_MAX];
    srand(12345);
    for (uint32_t i = 0; i < 100000; i++) {
        uint8_t byte = (uint8_t)(rand() & 0xFF);
        if (byte < 8) byte = 0;
        size_t n = acc_uart_rx_feed(&rx, byte, frame);
        if (n) acc_host_on_frame(&h, 110 + i / 100, frame, n);
        if (!(i % 100)) acc_host_tick(&h, 110 + i / 100);
    }
    assert(rx.overflows + rx.cobs_errors + h.stats.crc_err + h.stats.len_err > 0);
}

/* ---- 外设侧 ---- */
static record_t dev_rec;
static int dev_send(void *ctx, const uint8_t *frame, size_t n) { return record_send(ctx, frame, n); }
static const acc_device_ops_t DEV_OPS = {dev_send, &dev_rec, NULL};

static uint8_t dev_type(unsigned index)
{
    acc_frame_t f = {0};
    assert(!acc_frame_decode(dev_rec.frames[index], dev_rec.sizes[index], &f));
    return f.type;
}

static void test_device_session(void)
{
    acc_device_t d;
    memset(&dev_rec, 0, sizeof(dev_rec));
    acc_device_init(&d, &DEV_OPS, &DIY_PAD);
    acc_device_tick(&d, 0);
    assert(dev_rec.sent == 1 && dev_rec.sizes[0] == sizeof(HELLO_INNER) && !memcmp(dev_rec.frames[0], HELLO_INNER, sizeof(HELLO_INNER)));
    acc_device_tick(&d, 99);
    assert(dev_rec.sent == 1);
    acc_device_tick(&d, 100);
    assert(dev_rec.sent == 2);

    acc_device_on_frame(&d, 110, WELCOME_INNER, sizeof(WELCOME_INNER));
    assert(d.phase == ACC_DEVICE_ACTIVE && d.session == 1 && dev_type(2) == ACC_MSG_INPUT_GAMEPAD);
    acc_gamepad_t pad = {.buttons = ACC_BTN_A};
    acc_device_set_input(&d, 112, &pad);
    assert(dev_rec.sent == 3);   /* 距上一帧不足 4 ms，延后 */
    acc_device_tick(&d, 114);
    assert(dev_rec.sent == 4);
    acc_device_tick(&d, 213);
    assert(dev_rec.sent == 4);
    acc_device_tick(&d, 214);
    assert(dev_rec.sent == 5);   /* 100 ms 心跳 */

    const uint8_t reason = ACC_BYE_REHELLO;
    uint8_t bye[ACC_FRAME_MAX];
    size_t n = acc_frame_encode(ACC_MSG_BYE, 0, &reason, 1, bye);
    acc_device_on_frame(&d, 220, bye, n);
    assert(d.phase == ACC_DEVICE_IDLE && dev_type(5) == ACC_MSG_HELLO);

    acc_welcome_t w = {.status = ACC_WELCOME_CLASS};
    uint8_t wp[ACC_WELCOME_SIZE], wf[ACC_FRAME_MAX];
    acc_welcome_pack(&w, wp);
    n = acc_frame_encode(ACC_MSG_WELCOME, 0, wp, sizeof(wp), wf);
    acc_device_on_frame(&d, 230, wf, n);
    acc_device_tick(&d, 1219);
    assert(dev_rec.sent == 6);
    acc_device_tick(&d, 1220);
    assert(dev_rec.sent == 7);

    acc_device_on_frame(&d, 1300, WELCOME_INNER, sizeof(WELCOME_INNER));
    assert(d.phase == ACC_DEVICE_ACTIVE);
    acc_device_tick(&d, 1300 + ACC_DEVICE_TIMEOUT_MS);
    assert(d.phase == ACC_DEVICE_IDLE && dev_type(dev_rec.sent - 1) == ACC_MSG_HELLO);
}

/* ---- 双方经 COBS 线路对接 ---- */
static acc_host_t link_host;
static acc_device_t link_dev;
static acc_uart_rx_t to_host, to_dev;
static uint32_t link_now;
static bool line_up = true;

static void pump(acc_uart_rx_t *rx, const uint8_t *frame, size_t n, bool host_side)
{
    uint8_t w[ACC_WIRE_MAX], inner[ACC_FRAME_MAX];
    size_t len = wire(frame, n, w);
    if (!line_up) return;
    for (size_t i = 0; i < len; i++) {
        size_t got = acc_uart_rx_feed(rx, w[i], inner);
        if (!got) continue;
        if (host_side) acc_host_on_frame(&link_host, link_now, inner, got);
        else acc_device_on_frame(&link_dev, link_now, inner, got);
    }
}
static int host_to_dev(void *ctx, const uint8_t *f, size_t n) { (void)ctx; pump(&to_dev, f, n, false); return 0; }
static int dev_to_host(void *ctx, const uint8_t *f, size_t n) { (void)ctx; pump(&to_host, f, n, true); return 0; }
static unsigned host_received, device_received;
static uint8_t last_vendor[ACC_PAYLOAD_MAX];
static void host_vendor(void *ctx, uint8_t type, const uint8_t *data, uint8_t len) {
    (void)ctx;
    assert(type == 0x7f && len == ACC_PAYLOAD_MAX);
    memcpy(last_vendor, data, len);
    host_received++;
}
static void device_vendor(void *ctx, uint8_t type, const uint8_t *data, uint8_t len) {
    (void)ctx; (void)data;
    assert(type == 0x70 && len == 0);
    device_received++;
}
static const acc_host_ops_t LINK_HOST_OPS = {host_to_dev, record_pad, record_home, &rec, host_vendor};
static const acc_device_ops_t LINK_DEV_OPS = {dev_to_host, NULL, device_vendor};

static void run_until(uint32_t end)
{
    for (; link_now < end; link_now++) {
        acc_device_tick(&link_dev, link_now);
        if (!(link_now % 10)) acc_host_tick(&link_host, link_now);
    }
}

static void test_end_to_end_scenarios(void)
{
    memset(&rec, 0, sizeof(rec));
    acc_host_init(&link_host, &LINK_HOST_OPS);
    acc_device_init(&link_dev, &LINK_DEV_OPS, &DIY_PAD);
    assert(acc_host_send_vendor(&link_host, 0, 0x70, NULL, 0) == -2);
    assert(acc_device_send_vendor(&link_dev, 0, 0x70, NULL, 0) == -2);
    acc_host_rx_level(&link_host, 0, true);
    run_until(200);
    assert(link_host.phase == ACC_HOST_ACTIVE && link_dev.phase == ACC_DEVICE_ACTIVE);
    acc_gamepad_t pad = {.buttons = ACC_BTN_A};
    acc_device_set_input(&link_dev, link_now, &pad);
    run_until(210);
    assert(rec.connected && rec.pad.buttons == ACC_BTN_A);

    /* 抖动 < 350 ms：按键保持，不松开。 */
    unsigned pads = rec.pads;
    line_up = false;
    run_until(450);
    line_up = true;
    run_until(560);
    assert(link_host.phase == ACC_HOST_ACTIVE && rec.pads == pads && rec.pad.buttons == ACC_BTN_A);

    /* 断开 350..600 ms：吧唧先松开，恢复后 REHELLO 重新握手并按真实状态投递。 */
    line_up = false;
    run_until(560 + 450);
    assert(link_host.phase == ACC_HOST_WAIT_HELLO && !rec.connected);
    assert(link_dev.phase == ACC_DEVICE_ACTIVE);
    line_up = true;
    uint32_t resumed = link_now;
    run_until(resumed + 120);
    assert(link_host.phase == ACC_HOST_ACTIVE && rec.connected && rec.pad.buttons == ACC_BTN_A);
    assert(link_host.session == 2);
    uint8_t payload[ACC_PAYLOAD_MAX];
    for (unsigned i = 0; i < sizeof(payload); ++i) payload[i] = (uint8_t)i;
    assert(!host_received && !device_received);
    assert(acc_device_send_vendor(&link_dev, link_now, 0x7f, payload, sizeof(payload)) == 0);
    assert(host_received == 1 && !memcmp(last_vendor,payload,sizeof(payload)));
    assert(acc_host_send_vendor(&link_host, link_now, 0x70, NULL, 0) == 0 && device_received == 1);
    assert(acc_device_send_vendor(&link_dev, link_now+1, 0x7f, payload, sizeof(payload)) == 1);
    assert(acc_host_send_vendor(&link_host, link_now+1, 0x70, NULL, 0) == 1);
    /* Malicious peers can bypass TX checks. RX has its own independent limiter. */
    uint8_t frame[ACC_FRAME_MAX];
    size_t size = acc_frame_encode(0x7f, 1, payload, sizeof(payload), frame);
    acc_host_on_frame(&link_host, link_now+1, frame, size);
    assert(host_received == 1);
    size = acc_frame_encode(0x70, 2, NULL, 0, frame);
    acc_device_on_frame(&link_dev, link_now+1, frame, size);
    assert(device_received == 1);
    assert(acc_host_send_vendor(&link_host, link_now+20, ACC_MSG_INPUT_GAMEPAD, NULL, 0) == -1);
    assert(acc_host_send_vendor(&link_host, link_now+20, 0x170, NULL, 0) == -1);
    assert(acc_device_send_vendor(&link_dev, link_now+20, 0x7f, payload, 59) == -1);
    run_until(link_now+20);
    assert(acc_device_send_vendor(&link_dev, link_now, 0x7f, payload, sizeof(payload)) == 0 && host_received == 2);
}

static unsigned text_count, ack_count, prompt_count;
static uint8_t received_text[128], received_len, ack_status;

static uint8_t record_text(void *ctx, uint8_t field, const uint8_t *data, uint8_t len)
{
    (void)ctx;
    assert(field == 1 && len <= sizeof(received_text));
    memcpy(received_text, data, len);
    received_len = len;
    text_count++;
    return ACC_TEXT_OK;
}

static void record_ack(void *ctx, uint8_t field, uint8_t status)
{
    (void)ctx;
    assert(field == 1);
    ack_count++;
    ack_status = status;
}

static void record_prompt(void *ctx, const acc_prompt_t *p)
{
    (void)ctx;
    assert(p->field == 1 && p->label_len == 3 && !memcmp(p->label, "Key", 3));
    prompt_count++;
}

static void text_hello(acc_host_t *h)
{
    const acc_hello_t hello = {.caps = ACC_CAP_TEXT};
    uint8_t p[ACC_HELLO_FIXED + ACC_HELLO_NAME_MAX];
    uint8_t n = acc_hello_pack(&hello, p);
    frame_to_host(h, 0, ACC_MSG_HELLO, 0, p, n);
    assert(h->phase == ACC_HOST_ACTIVE);
}

static void chunk(acc_host_t *h, uint8_t txn, uint8_t total, uint8_t offset,
                  const uint8_t *data, uint8_t len)
{
    const acc_text_chunk_t c = {txn, 1, total, offset, len, data};
    uint8_t p[ACC_PAYLOAD_MAX];
    uint8_t n = acc_text_chunk_pack(&c, p);
    assert(n == 4 + len);
    frame_to_host(h, 0, ACC_MSG_INPUT_TEXT, 0, p, n);
}

static void check_ack(unsigned index, uint8_t txn, uint8_t status)
{
    const uint8_t want[] = {txn, 1, status};
    assert(index < rec.sent);
    acc_frame_t f;
    assert(!acc_frame_decode(rec.frames[index], rec.sizes[index], &f));
    assert(f.type == ACC_MSG_TEXT_ACK && f.len == 3 && !memcmp(f.payload, want, 3));
}

static void test_text_session(void)
{
    acc_host_ops_t ops = HOST_OPS;
    ops.on_text = record_text;
    acc_host_t h;
    memset(&rec, 0, sizeof(rec));
    acc_host_init_link(&h, &ops);
    acc_host_link(&h, 0, true);
    text_hello(&h);
    assert(rec.sent == 1 && rec.frames[0][4] == ACC_WELCOME_OK && rec.pads == 0);
    acc_host_tick(&h, 5000);
    assert(h.phase == ACC_HOST_ACTIVE && rec.sent == 1);

    uint8_t value[64];
    memset(value, 'x', sizeof(value));
    memcpy(value + 53, "\xe5\xae\xb6", 3);
    for (unsigned i = 0; i < 2; i++) {
        chunk(&h, 7, 64, 0, value, 54);
        chunk(&h, 7, 64, 54, value + 54, 10);
        assert(text_count == 1 && rec.sent == 2 + i);
        check_ack(1 + i, 7, ACC_TEXT_OK);
    }
    assert(received_len == 64 && !memcmp(received_text, value, 64));
    chunk(&h, 8, 64, 54, value + 54, 10);
    check_ack(3, 8, ACC_TEXT_INVALID);
    chunk(&h, 8, 64, 0, value, 54);
    acc_host_link(&h, 1, false);
    acc_host_link(&h, 2, true);
    text_hello(&h);
    chunk(&h, 8, 64, 54, value + 54, 10);
    check_ack(5, 8, ACC_TEXT_INVALID);
    chunk(&h, 8, 64, 0, value, 54);
    chunk(&h, 8, 64, 54, value + 54, 10);
    check_ack(6, 8, ACC_TEXT_OK);
    assert(text_count == 2);
    chunk(&h, 9, 1, 0, (const uint8_t *)"\xff", 1);
    check_ack(7, 9, ACC_TEXT_INVALID);
    assert(text_count == 2);
    uint8_t bad[] = {10,4,1,0,'x'};
    frame_to_host(&h, 0, ACC_MSG_INPUT_TEXT, 0, bad, sizeof(bad));
    bad[1] = 1;
    bad[2] = 129;
    frame_to_host(&h, 0, ACC_MSG_INPUT_TEXT, 0, bad, sizeof(bad));
    assert(rec.sent == 8 && h.stats.len_err == 2);
    bad[2] = 0;
    frame_to_host(&h, 0, ACC_MSG_INPUT_TEXT, 0, bad, sizeof(bad));
    check_ack(8, 10, ACC_TEXT_INVALID);
    chunk(&h, 11, 0, 0, NULL, 0);
    check_ack(9, 11, ACC_TEXT_OK);
    assert(received_len == 0 && text_count == 3);
}

static void test_prompts_and_text_vectors(void)
{
    static const uint8_t expected[] = {1,0x11,0,12,7,1,8,0,'1','2','3','4','5','6','7','8',0xf3,0x26};
    uint8_t p[ACC_PAYLOAD_MAX], f[ACC_FRAME_MAX];
    const acc_text_chunk_t c = {7,1,8,0,8,(const uint8_t *)"12345678"};
    uint8_t len = acc_text_chunk_pack(&c, p);
    assert(acc_frame_encode(ACC_MSG_INPUT_TEXT, 0, p, len, f) == sizeof(expected));
    assert(!memcmp(f, expected, sizeof(expected)));

    acc_host_t h;
    memset(&rec, 0, sizeof(rec));
    acc_host_init_link(&h, &HOST_OPS);
    acc_prompt_t prompt = {.field=1, .flags=1, .max=64, .label_len=3, .label="Key"};
    const uint8_t prompt_wire[] = {1,1,64,3,'K','e','y'};
    assert(acc_prompt_pack(&prompt, p) == sizeof(prompt_wire));
    assert(!memcmp(p, prompt_wire, sizeof(prompt_wire)));
    assert(acc_host_set_prompt(&h, &prompt) == 0);
    prompt.field = 0;
    assert(acc_host_set_prompt(&h, &prompt) == 0);
    acc_host_link(&h, 0, true);
    text_hello(&h);
    assert(rec.sent == 3 && rec.frames[1][4] == 0 && rec.frames[2][4] == 1);
    assert(last_type() == ACC_MSG_TEXT_PROMPT);
    prompt.max = 0;
    assert(acc_host_set_prompt(&h, &prompt) == 0 && rec.frames[3][6] == 0);
    text_hello(&h);
    assert(rec.sent == 6 && rec.frames[5][4] == 1);
    chunk(&h, 1, 1, 0, (const uint8_t *)"x", 1);
    check_ack(6, 1, ACC_TEXT_BUSY);
}

static void test_prompt_limits_and_replay(void)
{
    acc_host_t h;
    acc_host_ops_t ops = HOST_OPS;
    ops.on_text = record_text;
    memset(&rec, 0, sizeof(rec));
    text_count = 0;
    acc_host_init_link(&h, &ops);
    acc_host_link(&h, 0, true);
    text_hello(&h);
    acc_prompt_t prompt = {.field=1, .max=1};
    assert(!acc_host_set_prompt(&h, &prompt));
    const uint8_t data[] = "ab";
    chunk(&h, 1, 2, 0, data, 2);
    check_ack(2, 1, ACC_TEXT_INVALID);
    chunk(&h, 2, 1, 0, data, 1);
    check_ack(3, 2, ACC_TEXT_OK);
    assert(!acc_host_set_prompt(&h, &prompt));
    chunk(&h, 2, 1, 0, data, 1);
    check_ack(5, 2, ACC_TEXT_OK);
    assert(text_count == 1);
    prompt.max = 0;
    assert(!acc_host_set_prompt(&h, &prompt));
    chunk(&h, 3, 1, 0, data, 1);
    check_ack(7, 3, ACC_TEXT_BUSY);
    assert(text_count == 1);
    prompt.max = 2;
    assert(!acc_host_set_prompt(&h, &prompt));
    chunk(&h, 4, 2, 0, data, 1);
    acc_host_clear_prompts(&h);
    chunk(&h, 4, 2, 1, data + 1, 1);
    check_ack(10, 4, ACC_TEXT_INVALID);
    assert(text_count == 1);
}

static void test_device_text_retransmit(void)
{
    acc_device_t d;
    acc_device_ops_t ops = DEV_OPS;
    ops.on_text_ack = record_ack;
    ops.on_prompt = record_prompt;
    const acc_hello_t hello = {.caps=ACC_CAP_TEXT};
    memset(&dev_rec, 0, sizeof(dev_rec));
    acc_device_init(&d, &ops, &hello);
    uint8_t data[64], frame[ACC_FRAME_MAX];
    memset(data, 'x', sizeof(data));
    assert(acc_device_send_text(&d, 0, 1, data, 64) == -2);
    acc_device_on_frame(&d, 0, WELCOME_INNER, sizeof(WELCOME_INNER));
    const uint8_t prompt_wire[] = {1,1,64,3,'K','e','y'};
    size_t n = acc_frame_encode(ACC_MSG_TEXT_PROMPT, 0, prompt_wire, sizeof(prompt_wire), frame);
    acc_device_on_frame(&d, 0, frame, n);
    assert(prompt_count == 1);
    assert(acc_device_send_text(&d, 0, 1, data, 64) == 0);
    assert(acc_device_send_text(&d, 0, 1, data, 64) == 1);
    uint8_t txn = dev_rec.frames[dev_rec.sent - 1][4];
    uint8_t zeros[4] = {0};
    n = acc_frame_encode(ACC_MSG_HOST_STATE, 0, zeros, 4, frame);
    for (uint32_t i = 1; i <= 4; i++) {
        acc_device_on_frame(&d, i * 300, frame, n);
        acc_device_tick(&d, i * 300);
    }
    unsigned chunks = 0;
    for (unsigned i = 0; i < dev_rec.sent; i++) {
        if (dev_type(i) == ACC_MSG_INPUT_TEXT) {
            assert(dev_rec.frames[i][4] == txn && dev_rec.frames[i][7] == (chunks % 2 ? 54 : 0));
            chunks++;
        }
    }
    assert(chunks == 8 && ack_count == 1 && ack_status == ACC_TEXT_BUSY);
}

int main(void)
{
    test_text_session();
    test_prompts_and_text_vectors();
    test_device_text_retransmit();
    test_prompt_limits_and_replay();
    test_vectors();
    test_cobs_boundaries();
    test_decode_rejects();
    test_uart_rx();
    test_presence();
    test_handshake_and_input();
    test_home_and_reserved_bits();
    test_host_state_and_timeout();
    test_rehello_rate_limit();
    test_rehello_restart_and_bye();
    test_crc_fuse_and_class();
    test_types_and_rate_limit();
    test_random_stream();
    test_device_session();
    test_end_to_end_scenarios();
    puts("acc_proto tests passed");
    return 0;
}
