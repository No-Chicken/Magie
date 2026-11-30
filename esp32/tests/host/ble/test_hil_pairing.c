#include "fake_ble_lifecycle.h"
#include "fake_ble_host.h"
#include "ble_hil_identity.h"
#include "ble_pairing_store.h"
#include "host/ble_sm.h"
#include "svc_eedb_frame.h"

static bool reject_crypto, reject_inject;
static unsigned challenges, injections;

esp_err_t ble_hil_identity_address(uint8_t out_be[6])
{
    const uint8_t address[6]={0xc2,0x12,0x34,0x56,0x78,0x90};
    memcpy(out_be,address,sizeof(address));
    return ESP_OK;
}

int ble_hs_id_set_rnd(const uint8_t *address)
{
    CHECK(address[0]==0x90 && address[5]==0xc2);
    return 0;
}

esp_err_t ble_hil_new_challenge(uint32_t *pin,uint8_t challenge[16])
{
    if (reject_crypto) return ESP_FAIL;
    challenges++;
    memset(challenge,(int)challenges,16);
    *pin=100000+challenges;
    return ESP_OK;
}

int ble_sm_inject_io(uint16_t conn,struct ble_sm_io *io)
{
    uint8_t out[16];
    CHECK(conn==3 && io->action==BLE_SM_IOACT_DISP && io->passkey==100000+challenges);
    CHECK(!ble_ota_hil_display_challenge(out));
    injections++;
    return reject_inject ? 1 : 0;
}

static void gap(struct ble_gap_event event)
{
    CHECK(fake_ble_gap_callback && fake_ble_gap_callback(&event,fake_ble_gap_arg)==0);
}

int main(void)
{
    const ble_ota_sink_t *pairing_sinks[BLE_OTA_TARGET_COUNT]={0};
    struct ble_gap_event connect={.type=BLE_GAP_EVENT_CONNECT,.connect={.conn_handle=3}};
    struct ble_gap_event display={.type=BLE_GAP_EVENT_PASSKEY_ACTION,
        .passkey={.conn_handle=3,.params={.action=BLE_SM_IOACT_DISP}}};
    uint8_t out[16];
    CHECK(svc_eedb_request_size(SVC_EEDB_HIL_PUBLIC_CHALLENGE)==0);
    reset();
    bool stored=true;
    CHECK(ble_pairing_store_has_peers(&stored)==ESP_OK && !stored);
    fake_ble_stored_bond=true;
    CHECK(ble_pairing_store_has_peers(&stored)==ESP_OK && stored);
    fake_ble_stored_bond=false;
    CHECK(ble_ota_start(pairing_sinks)==ESP_OK);
    ble_hs_cfg.sync_cb();
    CHECK(!ble_ota_hil_display_challenge(out));
    CHECK(ble_ota_pairing_open(120000)==ESP_OK);
    gap(display);
    CHECK(!challenges && fake_ble_terminations==1);
    gap(connect);
    CHECK(!ble_ota_hil_display_challenge(out));
    gap(display);
    CHECK(ble_ota_hil_display_challenge(out) && out[0]==1 && out[15]==1);
    CHECK(!ble_ota_hil_display_challenge(NULL));
    ble_ota_pairing_until_us=esp_timer_get_time();
    CHECK(!ble_ota_hil_display_challenge(out));
    CHECK(ble_ota_pairing_open(120000)==ESP_OK && !ble_ota_hil_display_challenge(out));
    gap(display);
    CHECK(ble_ota_hil_display_challenge(out) && out[0]==2);
    gap((struct ble_gap_event){.type=BLE_GAP_EVENT_DISCONNECT});
    CHECK(!ble_ota_hil_display_challenge(out));
    gap(connect);
    CHECK(!ble_ota_hil_display_challenge(out));
    reject_crypto=true;
    gap(display);
    CHECK(!ble_ota_hil_display_challenge(out) && injections==2 && fake_ble_terminations==2);
    reject_crypto=false;
    reject_inject=true;
    gap(display);
    CHECK(!ble_ota_hil_display_challenge(out) && injections==3 && fake_ble_terminations==3);
    reject_inject=false;
    gap(display);
    CHECK(ble_ota_hil_display_challenge(out) && out[0]==4);
    gap((struct ble_gap_event){.type=BLE_GAP_EVENT_PARING_COMPLETE,.pairing_complete={.conn_handle=3,.status=1}});
    CHECK(!ble_ota_hil_display_challenge(out));
    gap(display);
    CHECK(ble_ota_hil_display_challenge(out));
    CHECK(ble_ota_stop()==ESP_OK && !ble_ota_hil_display_challenge(out));
    CHECK(ble_ota_start(pairing_sinks)==ESP_OK);
    ble_hs_cfg.sync_cb();
    CHECK(ble_ota_pairing_open(120000)==ESP_OK && !ble_ota_hil_display_challenge(out));
    CHECK(ble_ota_stop()==ESP_OK);
    puts("PASS HIL public pairing challenge lifetime and fail-closed DISPLAY");
    return 0;
}
