#include "svc_apps_state.h"
#include "svc_apps_wire.h"
#include "svc_transfer_internal.h"
#include <stdlib.h>
#include <string.h>

void svc_apps_release(svc_apps_request_t *r) {
    if (r && atomic_fetch_sub(&r->refs, 1) == 1) {
        if (r->done)
            vSemaphoreDelete(r->done);
        free(r);
    }
}

svc_apps_request_t *svc_apps_request_new(uint32_t kind, const void *data, uint32_t length, bool wait) {
    if (length > BLE_OTA_CHUNK_SIZE || (length && !data))
        return NULL;
    svc_apps_request_t *r = calloc(1, sizeof(*r) + length);
    if (!r)
        return NULL;
    atomic_init(&r->refs, 1);
    atomic_init(&r->management_taken, false);
    r->kind = kind;
    r->length = length;
    r->epoch = atomic_load(&svc_apps_disconnect_epoch);
    if (length)
        memcpy(r->data, data, length);
    if (wait) {
        r->done = xSemaphoreCreateBinary();
        if (!r->done) {
            free(r);
            return NULL;
        }
    }
    return r;
}

/* 调用方保留自己的引用；队列持独立引用，超时不回收 worker 借用的请求。 */
esp_err_t svc_apps_rpc(svc_apps_request_t *r) {
    if (!svc_apps_queue || !r)
        return ESP_ERR_INVALID_STATE;
    atomic_fetch_add(&r->refs, 1);
    if (xQueueSend(svc_apps_queue, &r, 0) != pdTRUE) {
        svc_apps_release(r);
        return ESP_ERR_INVALID_STATE;
    }
    /* USB START includes sector-by-sector staging erase. The largest supported
     * package can take well over 30 s; retain the normal budget for other RPCs. */
    uint32_t timeout_ms=r->kind==CMD_BEGIN && svc_transfer_channel()==SVC_TRANSFER_USB?90000u:30000u;
    if (xSemaphoreTake(r->done, pdMS_TO_TICKS(timeout_ms)) != pdTRUE)
        return ESP_ERR_TIMEOUT;
    return ESP_OK;
}

/* Worker claims once before dispatch. A waiter that wins on timeout cancels queued work. */
bool svc_apps_management_claim(svc_apps_request_t *r) {
    return !atomic_exchange(&r->management_taken, true);
}

static esp_err_t svc_apps_sink_call(uint32_t kind, const void *p, uint32_t size) {
    svc_apps_request_t *r = svc_apps_request_new(kind, p, size, true);
    if (!r)
        return ESP_ERR_NO_MEM;
    esp_err_t e = svc_apps_rpc(r);
    if (e == ESP_OK) e = r->result == TINYRT_OK ? ESP_OK : (esp_err_t)(0x7000u + (unsigned)r->result);
    svc_apps_release(r);
    return e;
}

static void invalidate_management(void);
static esp_err_t svc_apps_sink_begin(void *c, uint32_t total) {
    (void)c;
    if (!svc_apps_owns_ble()) return ESP_ERR_INVALID_STATE;
    uint8_t b[4];
    svc_apps_put32(b, total);
    esp_err_t err = svc_apps_sink_call(CMD_BEGIN, b, 4);
    /* 传输层在 begin 失败时不调用 abort，worker 迟到完成的 BEGIN 会把大厅留在「接收中」，
     * 之后的 START 一律 BUSY。换代让 worker 下一轮丢弃这次安装。 */
    if (err == ESP_ERR_TIMEOUT) invalidate_management();
    return err;
}

static esp_err_t svc_apps_sink_write(void *c, const void *p, size_t size) {
    (void)c;
    if (size > BLE_OTA_CHUNK_SIZE)
        return ESP_ERR_INVALID_SIZE;
    return svc_apps_sink_call(CMD_WRITE, p, (uint32_t)size);
}

static esp_err_t svc_apps_sink_finish(void *c) {
    (void)c;
    return svc_apps_sink_call(CMD_FINISH, NULL, 0);
}

static void invalidate_management(void) {
    atomic_fetch_add(&svc_apps_disconnect_epoch, 1);
}
static void svc_apps_sink_abort(void *c) {
    (void)c;
    invalidate_management();
}

static const ble_ota_sink_t sink = {
    .begin = svc_apps_sink_begin, .write = svc_apps_sink_write, .finish = svc_apps_sink_finish, .abort = svc_apps_sink_abort};

const ble_ota_sink_t *svc_apps_sink(void) {
    return svc_apps_ready() ? &sink : NULL;
}

static uint32_t management_epoch(void) { return atomic_load(&svc_apps_disconnect_epoch); }
static bool prepare_op(uint8_t op) {return op==0x13 || op==0x20;}
static bool management_mutates(uint8_t op) {return prepare_op(op) || (op>=0x14 && op<=0x16);}

static uint16_t management_request(uint32_t epoch, uint8_t op, const uint8_t *p, uint16_t size, uint8_t *out,
                                   uint16_t *outsize, bool *reserve) {
    if (!outsize || !out)
        return TINYRT_INVALID_ARGUMENT;
    uint16_t cap = *outsize;
    *outsize = 0;
    /* OTA may expose the same GATT service, but cannot authorize app writes. */
    if (op >= 0x15 && op <= 0x16 && (!svc_apps_owns_ble() || svc_apps_receive_remote_only())) return TINYRT_BUSY;
    svc_apps_request_t *r = svc_apps_request_new(CMD_MGMT, p, size, true);
    if (!r)
        return TINYRT_NO_MEMORY;
    r->epoch = epoch;
    r->opcode = op;
    esp_err_t wait = svc_apps_rpc(r);
    tinyrt_status_t e = TINYRT_BUSY;
    if (wait == ESP_OK) {
        e = r->result;
        if (r->reply_length <= cap) {
            memcpy(out, r->reply, r->reply_length);
            *outsize = r->reply_length;
        } else
            e = TINYRT_NO_SPACE;
    } else if (wait == ESP_ERR_TIMEOUT && !svc_apps_management_claim(r) && prepare_op(op)) {
        /* An executing PREPARE can no longer obtain the caller's channel reservation.
         * Discard its state before the worker accepts START, even if PREPARE finishes later. */
        unsigned expected=epoch;
        atomic_compare_exchange_strong(&svc_apps_disconnect_epoch,&expected,epoch+1u);
    }
    *reserve = e==TINYRT_OK && prepare_op(op) && svc_apps_owns_ble();
    svc_apps_release(r);
    return (uint16_t)e;
}

static uint16_t management_ble(void *ctx,uint8_t op,const uint8_t *data,uint16_t length,uint8_t *reply,uint16_t *reply_length) {
    (void)ctx;return svc_transfer_management(SVC_TRANSFER_BLE,op,data,length,reply,reply_length);
}
static void management_disconnected(void *ctx) {
    (void)ctx;svc_transfer_disconnected(SVC_TRANSFER_BLE);
}
esp_err_t svc_apps_management_configure(void) {
    static const svc_transfer_management_ops_t ops={
        .epoch=management_epoch,.invalidate=invalidate_management,
        .mutates=management_mutates,.request=management_request
    };
    const ble_ota_management_t m = {.request = management_ble, .disconnected = management_disconnected};
    esp_err_t err=ble_ota_management_configure(&m);
    if (err==ESP_OK) svc_transfer_register_management(&ops);
    return err;
}

esp_err_t svc_apps_pairing_open(void) {
    esp_err_t err=svc_apps_management_close();
    if(err!=ESP_OK) return err;
    const ble_ota_sink_t *sinks[BLE_OTA_TARGET_COUNT]={0};
    return svc_transfer_open(sinks);
}

esp_err_t svc_apps_connection_get(svc_apps_connection_t *out) {
    if (!out)
        return ESP_ERR_INVALID_ARG;
    ble_ota_security_status_t s;
    ble_ota_security_status_get(&s);
    *out = (svc_apps_connection_t){s.bonded,       s.connected,       s.authenticated,
                                   s.pairing_open, s.passkey_visible, s.passkey};
    return ESP_OK;
}

esp_err_t svc_apps_pairing_close(void) { return svc_transfer_close(); }
esp_err_t svc_apps_pairing_begin(bool replace)
{
    return replace ? ble_ota_pairing_recover(120000) : ble_ota_pairing_open(120000);
}

esp_err_t svc_apps_pairing_forget(void)
{
    return ble_ota_pairing_recover(0);
}
