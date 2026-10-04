#pragma once
#include "svc_ota.h"
#include "svc_assets.h"

/* 纯状态选择，可独立于 LVGL 验证重进、交替传输和短传输。 */
typedef enum {
    UI_TRANSFER_WAITING, UI_TRANSFER_CONNECTED, UI_TRANSFER_RECEIVING,
    UI_TRANSFER_SUCCESS, UI_TRANSFER_FAILED, UI_TRANSFER_SEARCH_TIMEOUT, UI_TRANSFER_PAIRING
} ui_transfer_state_t;
typedef struct {
    ui_transfer_state_t state;
    bool firmware;
    uint32_t received, total;
    esp_err_t err;
    int64_t started_us;
    uint32_t passkey;
    svc_transfer_channel_t transport;
} ui_transfer_status_t;

static inline ui_transfer_status_t ui_transfer_select(
    int64_t session, esp_err_t channel_error,
    const svc_ota_status_t *ota, const svc_assets_status_t *asset)
{
    ui_transfer_status_t st = {
        .transport = ota->transport,
        .state = ota->connected ? UI_TRANSFER_CONNECTED : UI_TRANSFER_WAITING,
    };
    if (ota->transport == SVC_TRANSFER_BLE && ota->pairing_open && ota->passkey_visible) {
        st.state = UI_TRANSFER_PAIRING;
        st.passkey = ota->passkey;
    }
    if (channel_error != ESP_OK) {
        st.state = UI_TRANSFER_FAILED;
        st.err = channel_error;
        return st;
    }
    bool firmware = ota->started_us >= session && ota->started_us > 0 &&
                    ota->started_us >= asset->started_us;
    bool assets = ota->transport == SVC_TRANSFER_BLE && asset->started_us >= session && asset->started_us > 0 &&
                  asset->started_us > ota->started_us;
    if (firmware) {
        st.started_us = ota->started_us;
        st.firmware = true;
        st.received = ota->received;
        st.total = ota->total;
        st.err = ota->err;
        switch (ota->state) {
        case SVC_OTA_STATE_RECEIVING: st.state = UI_TRANSFER_RECEIVING; break;
        case SVC_OTA_STATE_SUCCESS: st.state = UI_TRANSFER_SUCCESS; break;
        case SVC_OTA_STATE_FAILED: st.state = UI_TRANSFER_FAILED; break;
        default: break;
        }
    } else if (assets) {
        st.started_us = asset->started_us;
        st.received = asset->received;
        st.total = asset->total;
        st.err = asset->err;
        switch (asset->state) {
        case SVC_ASSETS_STATE_RECEIVING: st.state = UI_TRANSFER_RECEIVING; break;
        case SVC_ASSETS_STATE_SUCCESS: st.state = UI_TRANSFER_SUCCESS; break;
        case SVC_ASSETS_STATE_FAILED: st.state = UI_TRANSFER_FAILED; break;
        default: break;
        }
    }
    return st;
}

static inline bool ui_transfer_search_expired(const svc_ota_status_t *ota, int64_t elapsed_us)
{
    bool pairing = ota->transport == SVC_TRANSFER_BLE && ota->pairing_open;
    return elapsed_us >= (pairing ? 120000000 : 30000000);
}
