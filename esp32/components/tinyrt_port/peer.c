/* Level 13 附近徽章直连：ESP-NOW，无需路由器和中转服务器。
 *
 * 空中格式：8 字节宿主头 + 应用数据（≤ 1400 字节，总长 ≤ ESP-NOW v2 的 1470）。
 *   [0..1] 'T' 'P'  [2] 协议版本  [3] 标志（bit0 发送方按配对密钥加密了这条单播）
 *   [4..7] app_id 的 FNV-1a 哈希（小端）
 * 只把同一应用的包交给 Guest；Guest 只看到会话内对端编号，看不到 MAC。
 *
 * 线程：open/send/recv/pair/close 在应用 owner 线程；收发回调在 Wi-Fi 任务；射频启停在
 * 本模块的工作任务里做（可能耗时上百毫秒，且 BLE 刚结束时要按内存不足重试）。
 * s_lock 保护会话状态、对端表和接收队列。ESP-NOW 调用一律在锁外进行。 */
#include "tinyrt_port_network.h"
#include "tinyrt_runtime.h"
#include "net_session.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_now.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "psa/crypto.h"
#include <stdatomic.h>
#include <string.h>

static const char *TAG = "app_peer";

#define HEADER 8u
#define VERSION 1u
#define FLAG_KEYED 1u
#define QUEUE 16u
#define SLOTS 8u
#define PAIRED_MAX 6u
#define RATE_PER_S 200u
#define BURST 20u
#define INFLIGHT_MAX 6
#define DEFAULT_CHANNEL 1u

enum { RADIO_OFF, RADIO_STARTING, RADIO_READY, RADIO_FAILED };

typedef struct {
    uint8_t mac[6], lmk[16];
    uint32_t id, seen;
    bool used, paired, added, keyed;
} slot_t;

typedef struct {
    uint32_t peer;
    int32_t rssi;
    uint32_t length;
    uint8_t data[TINYRT_PEER_MAX_BYTES];
} packet_t;

static SemaphoreHandle_t s_lock;
static TaskHandle_t s_worker;
static packet_t *s_queue;
static uint32_t s_head, s_count, s_dropped;
static slot_t s_slots[SLOTS];
static uint8_t s_retired[SLOTS][6];
static uint32_t s_retired_count;
static uint32_t s_next_id, s_seen;
static uint32_t s_app_hash, s_session_hash;
static bool s_want_open;
static uint32_t s_gen;
static uint8_t s_channel, s_mac[6];
static atomic_int s_radio, s_inflight;
static int64_t s_token_us;
static uint32_t s_tokens_milli;
static uint8_t s_frame[HEADER + TINYRT_PEER_MAX_BYTES];
/* 只由工作任务读写。 */
static bool s_attached;
static uint32_t s_attached_gen;

static const uint8_t BROADCAST[6] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};

static uint32_t fnv(uint32_t hash, const void *data, size_t length)
{
    for (size_t i = 0; i < length; ++i) {
        hash ^= ((const uint8_t *)data)[i];
        hash *= 16777619u;
    }
    return hash;
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* PMK 与 LMK 都由 app_id 哈希派生，LMK 另混入双方屏幕上的配对码。 */
static bool derive_key(const char *label, uint32_t hash, uint32_t code, bool with_code, uint8_t out[16])
{
    uint8_t input[32] = {0}, digest[32];
    size_t label_len = strlen(label), used = label_len, digest_len = 0;
    memcpy(input, label, label_len);
    put32(input + used, hash); used += 4;
    if (with_code) { put32(input + used, code); used += 4; }
    bool ok = psa_crypto_init() == PSA_SUCCESS &&
              psa_hash_compute(PSA_ALG_SHA_256, input, used, digest, sizeof(digest), &digest_len) == PSA_SUCCESS &&
              digest_len == sizeof(digest);
    if (ok) memcpy(out, digest, 16);
    return ok;
}

void tinyrt_port_peer_set_app(const char *app_id, size_t length)
{
    s_app_hash = fnv(2166136261u, app_id, length);
}

static void reset_session_locked(void)
{
    s_head = s_count = s_dropped = 0;
    memset(s_slots, 0, sizeof(s_slots));
    s_retired_count = 0;
    s_next_id = s_seen = 0;
}

/* 未知发送方占空位，或顶替最久没出现、未配对的对端。已登记到 ESP-NOW 的地址
 * 记入待删列表，由 owner 线程删除（回调里不调用 ESP-NOW 管理接口）。 */
static slot_t *learn_locked(const uint8_t mac[6])
{
    slot_t *victim = NULL;
    for (unsigned i = 0; i < SLOTS; ++i) {
        slot_t *slot = &s_slots[i];
        if (slot->used && !memcmp(slot->mac, mac, 6)) {
            slot->seen = ++s_seen;
            return slot;
        }
        if (!slot->used) {
            if (!victim || victim->used) victim = slot;
        } else if (!slot->paired && (!victim || (victim->used && slot->seen < victim->seen))) {
            victim = slot;
        }
    }
    if (!victim) return NULL;
    if (victim->used && victim->added) {
        if (s_retired_count == SLOTS) return NULL;
        memcpy(s_retired[s_retired_count++], victim->mac, 6);
    }
    memset(victim, 0, sizeof(*victim));
    victim->used = true;
    victim->id = ++s_next_id;
    victim->seen = ++s_seen;
    memcpy(victim->mac, mac, 6);
    return victim;
}

static slot_t *find_locked(uint32_t id)
{
    for (unsigned i = 0; i < SLOTS; ++i)
        if (s_slots[i].used && s_slots[i].id == id) return &s_slots[i];
    return NULL;
}

static void on_receive(const esp_now_recv_info_t *info, const uint8_t *data, int length)
{
    if (!info || !info->src_addr || !data || length < (int)HEADER ||
        length > (int)(HEADER + TINYRT_PEER_MAX_BYTES) || data[0] != 'T' || data[1] != 'P' || data[2] != VERSION)
        return;
    bool unicast = info->des_addr && !(info->des_addr[0] & 1u);
    int32_t rssi = info->rx_ctrl ? info->rx_ctrl->rssi : 0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_want_open && atomic_load(&s_radio) == RADIO_READY && get32(data + 4) == s_session_hash) {
        slot_t *slot = learn_locked(info->src_addr);
        /* 配对后的对端只接受加密单播；ESP-NOW 已丢弃解不开的包。 */
        bool clear_from_paired = slot && slot->paired && unicast && !(data[3] & FLAG_KEYED);
        if (!slot || clear_from_paired || s_count == QUEUE) {
            ++s_dropped;
        } else {
            packet_t *packet = &s_queue[(s_head + s_count++) % QUEUE];
            packet->peer = slot->id;
            packet->rssi = rssi;
            packet->length = (uint32_t)length - HEADER;
            memcpy(packet->data, data + HEADER, packet->length);
        }
    }
    xSemaphoreGive(s_lock);
}

static void on_sent(const esp_now_send_info_t *info, esp_now_send_status_t status)
{
    (void)info; (void)status;
    int value = atomic_load(&s_inflight);
    while (value > 0 && !atomic_compare_exchange_weak(&s_inflight, &value, value - 1)) {}
}

static esp_err_t register_peer(const uint8_t mac[6], bool encrypt, const uint8_t lmk[16])
{
    esp_now_peer_info_t info = {0};
    memcpy(info.peer_addr, mac, 6);
    info.channel = 0; /* 当前信道：空闲射频的固定信道或所连 AP 的信道 */
    info.ifidx = WIFI_IF_STA;
    info.encrypt = encrypt;
    if (encrypt) memcpy(info.lmk, lmk, 16);
    esp_err_t err = esp_now_add_peer(&info);
    if (err == ESP_ERR_ESPNOW_EXIST) err = esp_now_mod_peer(&info);
    /* 默认 1 Mbps 下 1 KB 要占空口约 9 ms，与 BLE 分时时更挤。改用 11g 6 Mbps（约 1.5 ms），
     * 近距离联机足够；设置失败时沿用默认速率。 */
    if (err == ESP_OK) {
        esp_now_rate_config_t rate = {.phymode = WIFI_PHY_MODE_11G, .rate = WIFI_PHY_RATE_6M};
        esp_err_t rate_err = esp_now_set_peer_rate_config(mac, &rate);
        if (rate_err != ESP_OK) ESP_LOGW(TAG, "peer rate stays default: %s", esp_err_to_name(rate_err));
    }
    return err;
}

static esp_err_t configure_espnow(uint32_t hash)
{
    uint8_t pmk[16];
    esp_err_t err = derive_key("TinyRT peer PMK", hash, 0, false, pmk) ? ESP_OK : ESP_FAIL;
    if (err == ESP_OK) err = esp_now_register_recv_cb(on_receive);
    if (err == ESP_OK) err = esp_now_register_send_cb(on_sent);
    if (err == ESP_OK) err = esp_now_set_pmk(pmk);
    if (err == ESP_OK) err = register_peer(BROADCAST, false, NULL);
    memset(pmk, 0, sizeof(pmk));
    return err;
}

static bool generation_changed(uint32_t gen)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool changed = s_gen != gen || !s_want_open;
    xSemaphoreGive(s_lock);
    return changed;
}

static void worker(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        for (;;) {
            xSemaphoreTake(s_lock, portMAX_DELAY);
            bool want = s_want_open;
            uint32_t gen = s_gen, hash = s_session_hash;
            uint8_t channel = s_channel, mac[6];
            memcpy(mac, s_mac, sizeof(mac));
            xSemaphoreGive(s_lock);
            if (!want || (s_attached && s_attached_gen != gen)) {
                if (s_attached) net_session_peer_detach();
                s_attached = false;
            }
            if (!want || s_attached) break;
            bool follows_ap = false;
            esp_err_t err = ESP_FAIL;
            int64_t started = esp_timer_get_time();
            for (unsigned attempt = 0; attempt < 5; ++attempt) {
                err = net_session_peer_attach(channel, mac, &follows_ap);
                if (err != ESP_ERR_NO_MEM || generation_changed(gen)) break;
                /* BLE 结束后的控制器缓冲异步回收；只重试明确的内存不足。 */
                vTaskDelay(pdMS_TO_TICKS(150u << attempt));
            }
            if (err == ESP_OK) err = configure_espnow(hash);
            if (err == ESP_OK) {
                s_attached = true;
                s_attached_gen = gen;
            } else {
                net_session_peer_detach();
            }
            ESP_LOGI(TAG, "radio %s channel=%u follow_ap=%d in %lld ms", err == ESP_OK ? "ready" : esp_err_to_name(err),
                     (unsigned)channel, (int)follows_ap, (long long)((esp_timer_get_time() - started) / 1000));
            xSemaphoreTake(s_lock, portMAX_DELAY);
            bool again = s_gen != gen;
            if (!again) atomic_store(&s_radio, err == ESP_OK ? RADIO_READY : RADIO_FAILED);
            xSemaphoreGive(s_lock);
            if (!again) break;
        }
    }
}

/* 锁、接收队列和工作任务在首次打开时创建并常驻，回调与关闭之间不存在释放竞争。 */
static bool ensure_resources(void)
{
    if (!s_lock && !(s_lock = xSemaphoreCreateMutex())) return false;
    if (!s_queue) {
        s_queue = heap_caps_malloc(QUEUE * sizeof(packet_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_queue) s_queue = heap_caps_malloc(QUEUE * sizeof(packet_t), MALLOC_CAP_8BIT);
        if (!s_queue) return false;
    }
    if (!s_worker && xTaskCreate(worker, "app_peer", 4096, NULL, 3, &s_worker) != pdPASS) {
        s_worker = NULL;
        return false;
    }
    return true;
}

int32_t tinyrt_port_peer_open(uint32_t channel, uint32_t flags)
{
    if (flags || (channel != 0 && channel != 1 && channel != 6 && channel != 11)) return -1;
    if (!ensure_resources()) return -2;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    ++s_gen;
    s_want_open = true;
    s_channel = (uint8_t)(channel ? channel : DEFAULT_CHANNEL);
    /* 每次打开换一个随机的本地管理单播地址，不暴露设备标识。 */
    esp_fill_random(s_mac, sizeof(s_mac));
    s_mac[0] = (uint8_t)((s_mac[0] & 0xfeu) | 0x02u);
    s_session_hash = s_app_hash;
    reset_session_locked();
    s_tokens_milli = BURST * 1000u;
    s_token_us = esp_timer_get_time();
    atomic_store(&s_inflight, 0);
    atomic_store(&s_radio, RADIO_STARTING);
    xSemaphoreGive(s_lock);
    xTaskNotifyGive(s_worker);
    return 0;
}

void tinyrt_port_peer_close(void)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool notify = s_want_open;
    ++s_gen;
    s_want_open = false;
    reset_session_locked();
    atomic_store(&s_radio, RADIO_OFF);
    xSemaphoreGive(s_lock);
    if (notify) xTaskNotifyGive(s_worker);
}

/* 删除被顶替对端在 ESP-NOW 里的登记。owner 线程，锁外调用 ESP-NOW。 */
static void flush_retired(void)
{
    uint8_t retired[SLOTS][6];
    xSemaphoreTake(s_lock, portMAX_DELAY);
    uint32_t count = s_retired_count;
    memcpy(retired, s_retired, sizeof(retired));
    s_retired_count = 0;
    xSemaphoreGive(s_lock);
    for (uint32_t i = 0; i < count; ++i) esp_now_del_peer(retired[i]);
}

int32_t tinyrt_port_peer_send(uint32_t peer, const void *data, uint32_t length)
{
    if (length > TINYRT_PEER_MAX_BYTES || (length && !data)) return -1;
    int state = atomic_load(&s_radio);
    if (state == RADIO_STARTING) return 1;
    if (state != RADIO_READY) return -2;
    flush_retired();
    uint8_t mac[6], lmk[16];
    bool keyed = false, needs_register = false;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    slot_t *slot = peer ? find_locked(peer) : NULL;
    if (peer && !slot) {
        xSemaphoreGive(s_lock);
        return -2;
    }
    int64_t now = esp_timer_get_time();
    uint64_t refill = (uint64_t)(now - s_token_us) * RATE_PER_S / 1000u;
    s_token_us = now;
    uint64_t tokens = s_tokens_milli + refill;
    s_tokens_milli = (uint32_t)(tokens > BURST * 1000u ? BURST * 1000u : tokens);
    if (s_tokens_milli < 1000u || atomic_load(&s_inflight) >= INFLIGHT_MAX) {
        xSemaphoreGive(s_lock);
        return 1;
    }
    s_tokens_milli -= 1000u;
    if (slot) {
        memcpy(mac, slot->mac, 6);
        memcpy(lmk, slot->lmk, 16);
        keyed = slot->paired;
        needs_register = !slot->added || slot->keyed != slot->paired;
    } else {
        memcpy(mac, BROADCAST, 6);
    }
    xSemaphoreGive(s_lock);
    if (needs_register) {
        esp_err_t err = register_peer(mac, keyed, lmk);
        if (err != ESP_OK) {
            memset(lmk, 0, sizeof(lmk));
            return err == ESP_ERR_ESPNOW_FULL || err == ESP_ERR_ESPNOW_NO_MEM ? 1 : -2;
        }
        xSemaphoreTake(s_lock, portMAX_DELAY);
        slot = find_locked(peer);
        if (slot && !memcmp(slot->mac, mac, 6)) { slot->added = true; slot->keyed = keyed; }
        xSemaphoreGive(s_lock);
    }
    memset(lmk, 0, sizeof(lmk));
    s_frame[0] = 'T'; s_frame[1] = 'P'; s_frame[2] = VERSION;
    s_frame[3] = keyed ? FLAG_KEYED : 0u;
    put32(s_frame + 4, s_session_hash);
    if (length) memcpy(s_frame + HEADER, data, length);
    atomic_fetch_add(&s_inflight, 1);
    esp_err_t err = esp_now_send(mac, s_frame, HEADER + length);
    if (err != ESP_OK) {
        on_sent(NULL, ESP_NOW_SEND_FAIL);
        return err == ESP_ERR_ESPNOW_NO_MEM ? 1 : -2;
    }
    return 0;
}

int32_t tinyrt_port_peer_recv(uint32_t *peer, int32_t *rssi, void *dst, uint32_t capacity)
{
    if (!peer || !rssi || (capacity && !dst)) return -1;
    int state = atomic_load(&s_radio);
    if (state == RADIO_FAILED) return -2;
    if (state == RADIO_OFF || !s_lock) return -1;
    flush_retired();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int32_t result = TINYRT_PEER_PENDING;
    if (s_count) {
        packet_t *packet = &s_queue[s_head];
        *peer = packet->peer;
        *rssi = packet->rssi;
        if (capacity < packet->length) {
            result = TINYRT_PEER_SHORT_BUFFER;
        } else {
            if (packet->length) memcpy(dst, packet->data, packet->length);
            result = (int32_t)packet->length;
            s_head = (s_head + 1) % QUEUE;
            --s_count;
        }
    }
    xSemaphoreGive(s_lock);
    return result;
}

int32_t tinyrt_port_peer_pair(uint32_t peer, uint32_t code)
{
    if (!peer || code > TINYRT_PEER_CODE_MAX) return -1;
    if (atomic_load(&s_radio) == RADIO_OFF || !s_lock) return -1;
    uint8_t lmk[16];
    if (!derive_key("TinyRT peer LMK", s_session_hash, code, true, lmk)) return -2;
    flush_retired();
    uint8_t mac[6];
    xSemaphoreTake(s_lock, portMAX_DELAY);
    slot_t *slot = find_locked(peer);
    unsigned paired = 0;
    for (unsigned i = 0; i < SLOTS; ++i) paired += s_slots[i].used && s_slots[i].paired;
    bool allowed = slot && (slot->paired || paired < PAIRED_MAX);
    if (allowed) memcpy(mac, slot->mac, 6);
    xSemaphoreGive(s_lock);
    /* 立即按新密钥登记，对方发来的加密单播才能解开。 */
    int32_t result = allowed && register_peer(mac, true, lmk) == ESP_OK ? 0 : -2;
    if (!result) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        slot = find_locked(peer);
        if (slot && !memcmp(slot->mac, mac, 6)) {
            memcpy(slot->lmk, lmk, sizeof(lmk));
            slot->paired = slot->added = slot->keyed = true;
        } else {
            result = -2;
        }
        xSemaphoreGive(s_lock);
    }
    memset(lmk, 0, sizeof(lmk));
    return result;
}
