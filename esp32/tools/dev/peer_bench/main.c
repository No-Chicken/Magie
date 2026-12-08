/* Level 13 直连实测：两台徽章运行同一应用，各自以 30 Hz 发送约 1 KB 的包。
 * 包里回显对方上一包的发送时间和本机持有时长，收到后算出往返时间，单向延迟取一半；
 * 按对方序号统计丢包。左半屏点按清零，右半屏点按切换单播/广播。
 * 延迟包含收端轮询间隔（10 ms 时钟，平均约 5 ms），即应用实际感受到的延迟。
 * 启动时打开 BLE 手机输入窗口并订阅手柄，用于测 BLE 手柄同时连接时的影响。 */
#include "tinyrt.h"

#define PAYLOAD 1000u
#define SEND_MS 33u
#define TICK_MS 10
#define MAGIC 0x31424e50u /* "PNB1" */
#define NONE 0xffffffffu
#define BUCKETS 256u

typedef struct {
    uint32_t magic, sender, seq, t_send, echo_t, echo_hold;
} head_t;

static uint8_t tx[PAYLOAD], rx[TINYRT_PEER_MAX_BYTES];
static uint32_t me, seq, next_send, next_draw, next_log, start_ms;
static int32_t open_rc, link_rc;
static uint32_t pad_events;
static int unicast = 1;
/* 发送统计 */
static uint32_t tx_ok, tx_busy, tx_err;
/* 接收统计：只跟踪第一个出现的对端（另一台徽章） */
static uint32_t peer_id, peer_sender, rx_count, first_seq, max_seq, have_seq, stale;
static uint32_t echo_t = NONE, echo_local;
static int32_t rssi_last, rssi_min = 0, rssi_max = -128;
static uint32_t rtt_n, rtt_sum, rtt_max, hist[BUCKETS + 1];
/* 实际时钟间隔：宿主出帧后才计下一次时钟，轮询等待约为它的一半 */
static uint32_t last_tick, tick_n, tick_sum, tick_max;

static void reset_stats(uint32_t now)
{
    tx_ok = tx_busy = tx_err = 0;
    rx_count = first_seq = max_seq = have_seq = stale = 0;
    rtt_n = rtt_sum = rtt_max = 0;
    rssi_min = 0; rssi_max = -128;
    for (uint32_t i = 0; i <= BUCKETS; ++i) hist[i] = 0;
    tick_n = tick_sum = tick_max = 0;
    pad_events = 0;
    start_ms = now;
}

static uint32_t percentile(uint32_t pct)
{
    if (!rtt_n) return 0;
    uint32_t want = (rtt_n * pct + 99u) / 100u, seen = 0;
    for (uint32_t i = 0; i <= BUCKETS; ++i) {
        seen += hist[i];
        if (seen >= want) return i;
    }
    return BUCKETS;
}

/* 最小的数字格式化：Guest 没有 libc。 */
static char *put_str(char *p, const char *s) { while (*s) *p++ = *s++; return p; }
static char *put_u(char *p, uint32_t v)
{
    char tmp[10]; int n = 0;
    do { tmp[n++] = (char)('0' + v % 10u); v /= 10u; } while (v);
    while (n) *p++ = tmp[--n];
    return p;
}
static char *put_i(char *p, int32_t v)
{
    if (v < 0) { *p++ = '-'; return put_u(p, (uint32_t)(-(v + 1)) + 1u); }
    return put_u(p, (uint32_t)v);
}
/* 十分之一精度，例如 3.5 */
static char *put_tenths(char *p, uint32_t tenths)
{
    p = put_u(p, tenths / 10u);
    *p++ = '.';
    return put_u(p, tenths % 10u);
}

static uint32_t expected(void) { return have_seq ? max_seq - first_seq + 1u : 0u; }
static uint32_t lost(void) { uint32_t e = expected(); return e > rx_count ? e - rx_count : 0u; }

static void on_packet(uint32_t from, int32_t rssi, const uint8_t *data, int32_t length, uint32_t now)
{
    if (length < (int32_t)sizeof(head_t)) return;
    head_t h;
    for (uint32_t i = 0; i < sizeof(h); ++i) ((uint8_t *)&h)[i] = data[i];
    if (h.magic != MAGIC || h.sender == me) return;
    if (h.sender != peer_sender) {
        /* 新的对端（或对方重开了应用）：接收统计从头算。 */
        peer_sender = h.sender;
        peer_id = from;
        rx_count = first_seq = max_seq = have_seq = stale = 0;
        rtt_n = rtt_sum = rtt_max = 0;
        for (uint32_t i = 0; i <= BUCKETS; ++i) hist[i] = 0;
    }
    peer_id = from;
    rssi_last = rssi;
    if (rssi < rssi_min) rssi_min = rssi;
    if (rssi > rssi_max) rssi_max = rssi;
    if (!have_seq) { first_seq = max_seq = h.seq; have_seq = 1; }
    if (h.seq < first_seq) { ++stale; return; }
    if (h.seq > max_seq) max_seq = h.seq;
    ++rx_count;
    echo_t = h.t_send;
    echo_local = now;
    if (h.echo_t != NONE) {
        uint32_t rtt = now - h.echo_t - h.echo_hold;
        if (rtt < 10000u) {
            ++rtt_n;
            rtt_sum += rtt;
            if (rtt > rtt_max) rtt_max = rtt;
            ++hist[rtt < BUCKETS ? rtt : BUCKETS];
        }
    }
}

static void send_one(uint32_t now)
{
    head_t h = {MAGIC, me, seq, now, echo_t, echo_t == NONE ? 0u : now - echo_local};
    for (uint32_t i = 0; i < sizeof(h); ++i) tx[i] = ((uint8_t *)&h)[i];
    uint32_t to = unicast && peer_id ? peer_id : TINYRT_PEER_BROADCAST;
    int32_t rc = peer_send(to, tx, PAYLOAD);
    if (rc == 0) {
        ++tx_ok;
        ++seq;
        echo_t = NONE; /* 每次接收只回显一次，避免重复计样本 */
    } else if (rc == 1) {
        ++tx_busy;
    } else {
        ++tx_err;
        if (rc == -2 && to) peer_id = 0; /* 对端编号失效时退回广播 */
    }
}

static void log_summary(uint32_t now)
{
    char line[200], *p = line;
    p = put_str(p, "peer_bench t="); p = put_u(p, (now - start_ms) / 1000u);
    p = put_str(p, unicast ? " mode=uc" : " mode=bc");
    p = put_str(p, " tx="); p = put_u(p, tx_ok);
    p = put_str(p, " busy="); p = put_u(p, tx_busy);
    p = put_str(p, " err="); p = put_u(p, tx_err);
    p = put_str(p, " rx="); p = put_u(p, rx_count);
    p = put_str(p, " exp="); p = put_u(p, expected());
    p = put_str(p, " lost="); p = put_u(p, lost());
    debug_log(line, (uint32_t)(p - line)); /* 单行 ≤ 128 字节，分两行打 */
    p = line;
    p = put_str(p, "peer_bench"); p = put_str(p, " rtt_avg10="); p = put_u(p, rtt_n ? rtt_sum * 10u / rtt_n : 0u);
    p = put_str(p, " p50="); p = put_u(p, percentile(50));
    p = put_str(p, " p95="); p = put_u(p, percentile(95));
    p = put_str(p, " p99="); p = put_u(p, percentile(99));
    p = put_str(p, " max="); p = put_u(p, rtt_max);
    p = put_str(p, " rssi="); p = put_i(p, rssi_last);
    p = put_str(p, " tick_avg10="); p = put_u(p, tick_n ? tick_sum * 10u / tick_n : 0u);
    p = put_str(p, " tick_max="); p = put_u(p, tick_max);
    p = put_str(p, " link="); p = put_i(p, link_status());
    p = put_str(p, " pad="); p = put_u(p, pad_events);
    debug_log(line, (uint32_t)(p - line));
}

int32_t tinyrt_init(int32_t width, int32_t height)
{
    (void)width; (void)height;
    me = random_u32() | 1u;
    for (uint32_t i = sizeof(head_t); i < PAYLOAD; ++i) tx[i] = (uint8_t)i;
    open_rc = peer_open(TINYRT_PEER_CHANNEL_DEFAULT, 0);
    input_events(TINYRT_IN_GAMEPAD);
    link_rc = link_open(TINYRT_LINK_BLE);
    clock_interval(TICK_MS);
    uint32_t now = now_ms();
    reset_stats(now);
    next_send = now + SEND_MS;
    next_draw = now;
    next_log = now + 5000u;
    return 0;
}

int32_t tinyrt_event(int32_t kind, int32_t x, int32_t y, int32_t arg)
{
    (void)y; (void)arg;
    uint32_t now = now_ms();
    if (kind == TINYRT_EV_GAMEPAD) { ++pad_events; return 0; }
    if (kind == TINYRT_TOUCH_RELEASE) {
        if (x < 233) reset_stats(now);
        else unicast = !unicast;
        next_draw = now;
        return 0;
    }
    if (kind != TINYRT_CLOCK_EVENT || open_rc) return 0;
    if (last_tick) {
        uint32_t d = now - last_tick;
        ++tick_n; tick_sum += d;
        if (d > tick_max) tick_max = d;
    }
    last_tick = now;
    for (int i = 0; i < 16; ++i) {
        uint32_t from = 0;
        int32_t rssi = 0;
        int32_t n = peer_recv(&from, &rssi, rx, sizeof(rx));
        if (n < 0) break;
        on_packet(from, rssi, rx, n, now);
    }
    if ((int32_t)(now - next_send) >= 0) {
        send_one(now);
        next_send += SEND_MS;
        if ((int32_t)(now - next_send) > 100) next_send = now + SEND_MS;
    }
    if ((int32_t)(now - next_log) >= 0) {
        log_summary(now);
        next_log += 5000u;
    }
    return 0;
}

static void line(int32_t y, const char *text, char *end, uint32_t rgb)
{
    draw_text(70, y, text, (uint32_t)(end - text), rgb);
}

int32_t tinyrt_render(void)
{
    uint32_t now = now_ms();
    if ((int32_t)(now - next_draw) < 0) return draw_skip();
    next_draw = now + 500u;
    draw_clear(0x101820);
    char buf[96], *p;
    p = put_str(buf, "PEER BENCH  "); p = put_str(p, unicast ? "UNICAST" : "BROADCAST");
    line(110, buf, p, 0xffd166);
    if (open_rc) {
        /* 网站模拟器、旧固件或射频不可用：peer_open 返回 -2，游戏应退回单机。 */
        p = put_str(buf, "SOLO MODE  peer_open "); p = put_i(p, open_rc);
        line(150, buf, p, 0xff6b6b);
        return 0;
    }
    p = put_str(buf, "t "); p = put_u(p, (now - start_ms) / 1000u);
    p = put_str(p, "s  tx "); p = put_u(p, tx_ok);
    p = put_str(p, " busy "); p = put_u(p, tx_busy);
    p = put_str(p, " err "); p = put_u(p, tx_err);
    line(150, buf, p, 0xffffff);
    p = put_str(buf, "rx "); p = put_u(p, rx_count);
    p = put_str(p, " lost "); p = put_u(p, lost());
    uint32_t e = expected();
    p = put_str(p, " ("); p = put_tenths(p, e ? lost() * 1000u / e : 0u); p = put_str(p, "%)");
    line(185, buf, p, 0xffffff);
    p = put_str(buf, "1-way avg "); p = put_tenths(p, rtt_n ? rtt_sum * 5u / rtt_n : 0u);
    p = put_str(p, " p50 "); p = put_tenths(p, percentile(50) * 5u);
    line(220, buf, p, 0x8ecae6);
    p = put_str(buf, "p95 "); p = put_tenths(p, percentile(95) * 5u);
    p = put_str(p, " p99 "); p = put_tenths(p, percentile(99) * 5u);
    p = put_str(p, " max "); p = put_tenths(p, rtt_max * 5u);
    p = put_str(p, " ms");
    line(255, buf, p, 0x8ecae6);
    p = put_str(buf, "peer #"); p = put_u(p, peer_id);
    p = put_str(p, " rssi "); p = put_i(p, rssi_last);
    p = put_str(p, " ("); p = put_i(p, rssi_max > rssi_min ? rssi_min : rssi_last);
    p = put_str(p, ".."); p = put_i(p, rssi_max > -128 ? rssi_max : rssi_last); p = put_str(p, ")");
    line(290, buf, p, 0xcccccc);
    p = put_str(buf, "BLE link "); p = put_i(p, link_status());
    p = put_str(p, " pad "); p = put_u(p, pad_events);
    line(325, buf, p, 0xcccccc);
    p = put_str(buf, "left: reset  right: mode");
    line(360, buf, p, 0x777777);
    return 0;
}
