#include "fake_ble_lifecycle.h"
#include "fake_ble_host.h"
#include "host/ble_store.h"
#include "host/ble_sm.h"
#include "ble_pairing_store.h"
#include "fake_ble_store.h"
#include "nvs.h"
static int restart_attempts(void) {return initialized-1;}
static int pairing_open_count(void) {ble_ota_security_status_t status;ble_ota_security_status_get(&status);return status.pairing_open?1:0;}
static void reset_pairing(void)
{
    stop_result=deinit_result=disable_result=controller_deinit_result=tx_deinit_result=0;
    if(port_initialized)CHECK(ble_ota_stop()==ESP_OK);
    reset();
    start_ok();
    ble_ota_xfer_active=false;ble_ota_sink=NULL;
    ble_hs_cfg.sync_cb();
    ble_ota_security=(ble_ota_security_status_t){.bonded=true,.connected=true,.authenticated=true,.passkey_visible=true,.passkey=123456};
    ble_ota_owner_valid=true;ble_ota_pairing_until_us=999;ble_ota_conn_handle=5;
    memset(&ble_ota_owner,1,sizeof(ble_ota_owner));
    fake_ble_conn_find_calls=fake_ble_terminations=0;
    clear_error=clear_error_type=flush_error=0;delete_calls=flush_calls=0;
    for(int i=1;i<9;i++)ram[i]=durable[i]=2;
    for(unsigned i=0;i<2;i++) {
        mappings[i].identity=(ble_addr_t){.type=0,.val={1,2,3,4,5,(uint8_t)(10+i)}};
        mappings[i].rpa=(ble_addr_t){.type=1,.val={11,12,13,14,15,(uint8_t)(20+i)}};
        mappings[i].in_ram=mappings[i].in_nvs=true;
    }
    ble_ota_sink_valid[0]=false;ble_ota_sink_valid[2]=true;ble_ota_sinks[2]=sink;ble_ota_sinks[2].ctx=(void *)(uintptr_t)42;
    ble_pairing_store_reset();
}
int main(void) {
    reset();
    /* Cold boot: durable bond exists before NimBLE or the pairing view starts. */
    fake_ble_stored_bond=true;
    ble_ota_security_status_t cold;
    ble_ota_security_status_get(&cold);
    CHECK(cold.bonded && !cold.connected && !cold.authenticated && !cold.pairing_open);
    CHECK(initialized==0 && fake_ble_store_reads==1);
    ble_ota_security_status_get(&cold);
    CHECK(cold.bonded && fake_ble_store_reads==1);
    bool stored=true;
    fake_ble_stored_bond=false;
    CHECK(ble_pairing_store_has_peers(&stored)==ESP_OK && !stored);
    fake_ble_store_error=ESP_ERR_NVS_NOT_FOUND;
    CHECK(ble_pairing_store_has_peers(&stored)==ESP_OK && !stored);
    fake_ble_store_error=ESP_FAIL;
    CHECK(ble_pairing_store_has_peers(&stored)==ESP_FAIL);
    fake_ble_store_error=0;
    const ble_ota_sink_t *pairing_sinks[BLE_OTA_TARGET_COUNT]={0};
    CHECK(ble_ota_start(pairing_sinks)==ESP_OK);
    ble_hs_cfg.sync_cb();
    ble_ota_security_status_get(&cold);
    CHECK(!cold.bonded); /* Host store supersedes the cold-boot snapshot. */
    CHECK(ble_ota_pairing_open(120000)==ESP_OK);
    CHECK(pairing_open_count()==1);
    ble_ota_management_disconnect();
    CHECK(pairing_open_count()==1); /* An interrupted peer can retry on the same page. */
    struct ble_gap_event pin_request={.type=BLE_GAP_EVENT_PASSKEY_ACTION,
        .passkey={.conn_handle=3,.params={.action=BLE_SM_IOACT_DISP}}};
    CHECK(fake_ble_gap_callback(&pin_request,fake_ble_gap_arg)==0);
    ble_ota_security_status_get(&cold);
    CHECK(cold.passkey_visible);
    CHECK(ble_ota_stop()==ESP_OK);
    CHECK(ble_ota_start(pairing_sinks)==ESP_OK);
    ble_hs_cfg.sync_cb();
    ble_ota_security_status_get(&cold);
    CHECK(!cold.bonded && !cold.pairing_open && !cold.passkey_visible && !cold.passkey);
    CHECK(ble_ota_pairing_open(120000)==ESP_OK && pairing_open_count()==1);
    CHECK(ble_ota_stop()==ESP_OK);
    CHECK(mtx_init(&task_state_lock,mtx_plain)==thrd_success);
    CHECK(mtx_init(&checks_lock,mtx_plain)==thrd_success);
    CHECK(mtx_init(&queue_lock,mtx_plain)==thrd_success);
    CHECK(cnd_init(&queue_condition)==thrd_success);
    reset_pairing();ble_ota_xfer_active=true;CHECK(ble_ota_pairing_recover(120000)==ESP_ERR_INVALID_STATE);CHECK(!stopped && !delete_calls);
    ble_ota_xfer_active=false;CHECK(ble_ota_callback_enter());CHECK(ble_ota_pairing_recover(120000)==ESP_ERR_INVALID_STATE);
    ble_ota_callback_leave();CHECK(!stopped && !ble_ota_recovering);
    ble_ota_host_synced=false;CHECK(ble_ota_pairing_recover(120000)==ESP_ERR_INVALID_STATE);ble_ota_host_synced=true;
    CHECK(ble_ota_pairing_recover(120001)==ESP_ERR_INVALID_ARG);CHECK(!stopped);
    stop_result=1;CHECK(ble_ota_pairing_recover(120000)==ESP_FAIL);
    CHECK(ble_ota_enabled && ble_ota_recovering && callbacks_running && !delete_calls && !deinitialized);
    CHECK(fake_ble_gatt_access(2,5,NULL)==BLE_ATT_ERR_UNLIKELY);
    CHECK(fake_ble_gatt_access(0,5,NULL)==BLE_ATT_ERR_UNLIKELY);
    CHECK(fake_ble_gatt_access(1,5,NULL)==BLE_ATT_ERR_UNLIKELY);
    struct ble_gap_event event={.type=BLE_GAP_EVENT_CONNECT,.connect={.status=0,.conn_handle=8}};
    CHECK(fake_ble_gap_callback(&event,fake_ble_gap_arg)==0);ble_hs_cfg.sync_cb();ble_hs_cfg.reset_cb(3);
    CHECK(!fake_ble_conn_find_calls && fake_ble_terminations>=1 && ble_ota_security.authenticated);
    stop_result=0;clear_error=7;CHECK(ble_ota_pairing_recover(120000)==ESP_FAIL);
    CHECK(!callbacks_running && ble_ota_port_stopped && !ble_ota_security.authenticated && !ble_ota_security.connected);
    CHECK(ram[2]==1 && durable[2]==2 && !pairing_open_count() && !restart_attempts() && !deinitialized);
    CHECK(ram[1]==2 && durable[1]==2); /* owner anchor survives a partial failure */
    int before=delete_calls;flush_error=9;CHECK(ble_ota_pairing_recover(120000)==ESP_FAIL);
    CHECK(delete_calls==before && durable[2]==2);
    clear_error=flush_error=0;deinit_result=ESP_FAIL;
    CHECK(ble_ota_pairing_recover(120000)==ESP_FAIL && !pairing_open_count() && !restart_attempts());
    CHECK(ble_ota_recovery_cleared && ble_ota_port_stopped && !ble_ota_security.authenticated);
    CHECK(ram[6]==0 && durable[6]==0); /* Both nonzero identity -> RPA mappings removed. */
    for(int i=1;i<9;i++)if(i!=4 && i!=7)CHECK(!ram[i] && !durable[i]);
    CHECK(ram[7]==2 && durable[7]==2);
    before=delete_calls;deinit_result=0;init_result=ESP_FAIL;
    CHECK(ble_ota_pairing_recover(120000)==ESP_FAIL && !ble_ota_enabled && !pairing_open_count());
    CHECK(delete_calls==before);init_result=0;
    CHECK(ble_ota_pairing_recover(120000)==ESP_OK && pairing_open_count()==1 && !ble_ota_recovering);
    CHECK(stopped==2 && !ble_ota_security.bonded && !ble_ota_owner_valid && !ble_ota_security.passkey && ble_ota_pairing_until_us>esp_timer_get_time());
    CHECK(ble_ota_conn_handle==BLE_HS_CONN_HANDLE_NONE && ram[7]==2 && durable[7]==2);
    CHECK(!ble_ota_sink_valid[0] && !ble_ota_sink_valid[1] && ble_ota_sink_valid[2] && (uintptr_t)ble_ota_sinks[2].ctx==42);
    struct os_mbuf empty={0};struct ble_gatt_access_ctxt ctxt={BLE_GATT_ACCESS_OP_WRITE_CHR,&empty};
    CHECK(fake_ble_gatt_access(2,8,&ctxt)==BLE_ATT_ERR_INSUFFICIENT_AUTHEN &&
        fake_ble_gatt_access(0,8,&ctxt)==BLE_ATT_ERR_INSUFFICIENT_AUTHEN &&
        fake_ble_gatt_access(1,8,&ctxt)==BLE_ATT_ERR_INSUFFICIENT_AUTHEN);
    CHECK(fake_ble_conn_find_calls==3 && ble_ota_callbacks==0);
    /* Cancel/close after failed clear must not reopen a pairing window. */
    reset_pairing();clear_error=7;CHECK(ble_ota_pairing_recover(120000)==ESP_FAIL);
    CHECK(ble_ota_stop()==ESP_OK && !ble_ota_enabled && !pairing_open_count());
    CHECK(durable[1]==2 && durable[2]==2 && !ble_ota_recovering);
    /* RPA deletion also removes RAM before durable commit. Keep OUR_SEC until
     * the missed persist succeeds, then clear the second peer mapping too. */
    reset_pairing();clear_error=7;clear_error_type=BLE_STORE_OBJ_TYPE_PEER_ADDR;
    CHECK(ble_ota_pairing_recover(120000)==ESP_FAIL);
    CHECK(ram[6]==1 && durable[6]==2 && ram[1]==2 && durable[1]==2 && !pairing_open_count());
    CHECK(!mappings[0].in_ram && mappings[0].in_nvs && mappings[1].in_ram && mappings[1].in_nvs);
    before=delete_calls;clear_error=0;flush_error=9;
    CHECK(ble_ota_pairing_recover(120000)==ESP_FAIL && delete_calls==before && ram[1]==2);
    flush_error=0;CHECK(ble_ota_pairing_recover(120000)==ESP_OK && pairing_open_count()==1);
    CHECK(!ram[6] && !durable[6] && !ram[1] && !durable[1]);
    CHECK(!mappings[0].in_nvs && !mappings[1].in_nvs && ram[7]==2 && durable[7]==2);
    /* Unpair restarts the radio without accepting a new pairing until Start pairing. */
    reset_pairing();
    CHECK(ble_ota_pairing_recover(0)==ESP_OK);
    CHECK(!pairing_open_count() && !ble_ota_security.passkey_visible && !ble_ota_security.bonded);
    CHECK(!durable[1] && !durable[2] && durable[7]==2);
    CHECK(ble_ota_pairing_open(120000)==ESP_OK && pairing_open_count()==1);
    CHECK(ble_ota_stop()==ESP_OK);printf("PAIRING %u checks PASS\n",checks);return 0;
}
