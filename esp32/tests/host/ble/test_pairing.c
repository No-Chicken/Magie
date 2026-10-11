#include "fake_ble_lifecycle.h"
#include "fake_ble_host.h"
#include "host/ble_store.h"
#include "ble_pairing_store.h"
#include "fake_ble_store.h"
static int restart_attempts(void) {return initialized-1;}
static int pairing_open_count(void) {ble_ota_security_status_t status;ble_ota_security_status_get(&status);return status.pairing_open?1:0;}
static void reset_pairing(void)
{
    stop_result=deinit_result=disable_result=controller_deinit_result=tx_deinit_result=0;
    if(port_initialized)CHECK(ble_ota_stop()==ESP_OK);
    reset();
    start_ok();
    s_xfer_active=false;s_sink=NULL;
    ble_hs_cfg.sync_cb();
    s_security=(ble_ota_security_status_t){.bonded=true,.connected=true,.authenticated=true,.passkey_visible=true,.passkey=123456};
    s_owner_valid=true;s_pairing_until_us=999;s_conn_handle=5;
    memset(&s_owner,1,sizeof(s_owner));
    fake_ble_conn_find_calls=fake_ble_terminations=0;
    clear_error=clear_error_type=flush_error=0;delete_calls=flush_calls=0;
    for(int i=1;i<9;i++)ram[i]=durable[i]=2;
    for(unsigned i=0;i<2;i++) {
        mappings[i].identity=(ble_addr_t){.type=0,.val={1,2,3,4,5,(uint8_t)(10+i)}};
        mappings[i].rpa=(ble_addr_t){.type=1,.val={11,12,13,14,15,(uint8_t)(20+i)}};
        mappings[i].in_ram=mappings[i].in_nvs=true;
    }
    s_sink_valid[0]=false;s_sink_valid[2]=true;s_sinks[2]=sink;s_sinks[2].ctx=(void *)(uintptr_t)42;
    ble_pairing_store_reset();
}
int main(void) {
    CHECK(mtx_init(&task_state_lock,mtx_plain)==thrd_success);
    CHECK(mtx_init(&checks_lock,mtx_plain)==thrd_success);
    CHECK(mtx_init(&queue_lock,mtx_plain)==thrd_success);
    CHECK(cnd_init(&queue_condition)==thrd_success);
    reset_pairing();s_xfer_active=true;CHECK(ble_ota_pairing_recover(120000)==ESP_ERR_INVALID_STATE);CHECK(!stopped && !delete_calls);
    s_xfer_active=false;CHECK(callback_enter());CHECK(ble_ota_pairing_recover(120000)==ESP_ERR_INVALID_STATE);
    callback_leave();CHECK(!stopped && !s_recovering);
    s_host_synced=false;CHECK(ble_ota_pairing_recover(120000)==ESP_ERR_INVALID_STATE);s_host_synced=true;
    CHECK(ble_ota_pairing_recover(0)==ESP_ERR_INVALID_ARG);CHECK(!stopped);
    stop_result=1;CHECK(ble_ota_pairing_recover(120000)==ESP_FAIL);
    CHECK(s_enabled && s_recovering && callbacks_running && !delete_calls && !deinitialized);
    CHECK(fake_ble_gatt_access(2,5,NULL)==BLE_ATT_ERR_UNLIKELY);
    CHECK(fake_ble_gatt_access(0,5,NULL)==BLE_ATT_ERR_UNLIKELY);
    CHECK(fake_ble_gatt_access(1,5,NULL)==BLE_ATT_ERR_UNLIKELY);
    struct ble_gap_event event={.type=BLE_GAP_EVENT_CONNECT,.connect={.status=0,.conn_handle=8}};
    CHECK(fake_ble_gap_callback(&event,fake_ble_gap_arg)==0);ble_hs_cfg.sync_cb();ble_hs_cfg.reset_cb(3);
    CHECK(!fake_ble_conn_find_calls && fake_ble_terminations>=1 && s_security.authenticated);
    stop_result=0;clear_error=7;CHECK(ble_ota_pairing_recover(120000)==ESP_FAIL);
    CHECK(!callbacks_running && s_port_stopped && !s_security.authenticated && !s_security.connected);
    CHECK(ram[2]==1 && durable[2]==2 && !pairing_open_count() && !restart_attempts() && !deinitialized);
    CHECK(ram[1]==2 && durable[1]==2); /* owner anchor survives a partial failure */
    int before=delete_calls;flush_error=9;CHECK(ble_ota_pairing_recover(120000)==ESP_FAIL);
    CHECK(delete_calls==before && durable[2]==2);
    clear_error=flush_error=0;deinit_result=ESP_FAIL;
    CHECK(ble_ota_pairing_recover(120000)==ESP_FAIL && !pairing_open_count() && !restart_attempts());
    CHECK(s_recovery_cleared && s_port_stopped && !s_security.authenticated);
    CHECK(ram[6]==0 && durable[6]==0); /* Both nonzero identity -> RPA mappings removed. */
    for(int i=1;i<9;i++)if(i!=4 && i!=7)CHECK(!ram[i] && !durable[i]);
    CHECK(ram[7]==2 && durable[7]==2);
    before=delete_calls;deinit_result=0;init_result=ESP_FAIL;
    CHECK(ble_ota_pairing_recover(120000)==ESP_FAIL && !s_enabled && !pairing_open_count());
    CHECK(delete_calls==before);init_result=0;
    CHECK(ble_ota_pairing_recover(120000)==ESP_OK && pairing_open_count()==1 && !s_recovering);
    CHECK(stopped==2 && !s_security.bonded && !s_owner_valid && !s_security.passkey && s_pairing_until_us>esp_timer_get_time());
    CHECK(s_conn_handle==BLE_HS_CONN_HANDLE_NONE && ram[7]==2 && durable[7]==2);
    CHECK(!s_sink_valid[0] && !s_sink_valid[1] && s_sink_valid[2] && (uintptr_t)s_sinks[2].ctx==42);
    struct os_mbuf empty={0};struct ble_gatt_access_ctxt ctxt={BLE_GATT_ACCESS_OP_WRITE_CHR,&empty};
    CHECK(fake_ble_gatt_access(2,8,&ctxt)==BLE_ATT_ERR_INSUFFICIENT_AUTHEN &&
        fake_ble_gatt_access(0,8,&ctxt)==BLE_ATT_ERR_INSUFFICIENT_AUTHEN &&
        fake_ble_gatt_access(1,8,&ctxt)==BLE_ATT_ERR_INSUFFICIENT_AUTHEN);
    CHECK(fake_ble_conn_find_calls==3 && s_callbacks==0);
    /* Cancel/close after failed clear must not reopen a pairing window. */
    reset_pairing();clear_error=7;CHECK(ble_ota_pairing_recover(120000)==ESP_FAIL);
    CHECK(ble_ota_stop()==ESP_OK && !s_enabled && !pairing_open_count());
    CHECK(durable[1]==2 && durable[2]==2 && !s_recovering);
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
    CHECK(ble_ota_stop()==ESP_OK);printf("PAIRING %u checks PASS\n",checks);return 0;
}
