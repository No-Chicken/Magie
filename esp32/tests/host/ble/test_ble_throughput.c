#include "fake_ble_management.h"
extern int fake_ble_param_requests, fake_ble_param_result;
extern struct ble_gap_upd_params fake_ble_last_params;
extern uint16_t fake_ble_interval, fake_ble_latency;
static int begin_error, aborts, finishes;
static esp_err_t begin(void *ctx,uint32_t size)
{ (void)ctx;CHECK(size==1);return begin_error; }
static esp_err_t write_data(void *ctx,const void *data,size_t size)
{ (void)ctx;(void)data;(void)size;return ESP_OK; }
static esp_err_t finish(void *ctx) { (void)ctx;finishes++;return ESP_OK; }
static void abort_transfer(void *ctx) { (void)ctx;aborts++; }
static void command(uint8_t op)
{
    uint8_t data[]={op,1,0,0,0,BLE_OTA_TARGET_PACKAGE};
    CHECK(fake_ble_gatt_write(0,ble_ota_conn_handle,data,op==BLE_OTA_OP_START?6:1)==0);
}
static void poll_at(int64_t time) { now=time;ble_ota_transfer_params_check(); }
int main(void)
{
    ble_ota_enabled=authorized=ble_ota_owner_valid=true;
    ble_ota_conn_handle=3;fake_ble_interval=48;
    ble_ota_sinks[BLE_OTA_TARGET_PACKAGE]=(ble_ota_sink_t){
        .begin=begin,.write=write_data,.finish=finish,.abort=abort_transfer};
    ble_ota_sink_valid[BLE_OTA_TARGET_PACKAGE]=true;
    CHECK(ble_gatts_add_svcs(ble_ota_gatt_svcs)==0);
    poll_at(0);CHECK(fake_ble_param_requests==0);
    command(BLE_OTA_OP_START);CHECK(ble_ota_xfer_active);
    poll_at(999999);CHECK(fake_ble_param_requests==0);
    poll_at(1000000);CHECK(fake_ble_param_requests==1);
    CHECK(fake_ble_last_params.itvl_min==6 && fake_ble_last_params.itvl_max==12 && fake_ble_last_params.latency==0);
    for(int i=0;i<100;i++)ble_ota_transfer_params_check();
    CHECK(fake_ble_param_requests==1);
    poll_at(5999999);CHECK(fake_ble_param_requests==1);
    fake_ble_interval=12;poll_at(6000000);CHECK(fake_ble_param_requests==1);
    /* Central overrides a previously fast connection after START. */
    fake_ble_interval=48;fake_ble_param_result=BLE_HS_EALREADY;
    poll_at(7000000);CHECK(fake_ble_param_requests==2 && ble_ota_xfer_active);
    poll_at(12000000);CHECK(fake_ble_param_requests==3);
    poll_at(60000000);CHECK(fake_ble_param_requests==3);
    command(BLE_OTA_OP_ABORT);CHECK(!ble_ota_xfer_active && aborts==1);
    poll_at(70000000);CHECK(fake_ble_param_requests==3);
    /* A new transfer gets a fresh budget, but auth loss never negotiates. */
    command(BLE_OTA_OP_START);authorized=false;
    poll_at(71000000);CHECK(fake_ble_param_requests==3);
    authorized=true;fake_ble_param_result=0;
    poll_at(72000000);CHECK(fake_ble_param_requests==4);
    command(BLE_OTA_OP_FINISH);CHECK(!ble_ota_xfer_active && finishes==1);
    poll_at(90000000);CHECK(fake_ble_param_requests==4);
    /* Failed START must not arm a later request. */
    begin_error=ESP_FAIL;command(BLE_OTA_OP_START);CHECK(!ble_ota_xfer_active);
    poll_at(100000000);CHECK(fake_ble_param_requests==4);
    begin_error=0;command(BLE_OTA_OP_START);
    ble_ota_conn_handle=BLE_HS_CONN_HANDLE_NONE;
    poll_at(101000000);CHECK(fake_ble_param_requests==4);
    ble_ota_conn_handle=3;command(BLE_OTA_OP_ABORT);
    /* A low interval with nonzero latency still needs a throughput request. */
    fake_ble_interval=12;fake_ble_latency=4;command(BLE_OTA_OP_START);
    poll_at(102000000);CHECK(fake_ble_param_requests==5);
    command(BLE_OTA_OP_ABORT);CHECK(mbufs==0);
    printf("BLE transfer parameter lifecycle: %u checks passed\n",checks);
    return 0;
}
