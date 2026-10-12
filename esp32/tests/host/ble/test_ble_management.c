#include "fake_ble_management.h"
static int send_request(void)
{
    struct os_mbuf m={.data={0xa7,1,TINYRT_OP_APP_INFO,0,1,0,0,0,0,0},.size=10};
    struct ble_gatt_access_ctxt ctx={BLE_GATT_ACCESS_OP_WRITE_CHR,&m};
    return fake_ble_gatt_access(2,ble_ota_conn_handle,&ctx);
}
static void run_event(void)
{
    CHECK(queued_event && queued_event->queued);
    struct ble_npl_event *e=queued_event;queued_event=NULL;e->queued=false;
    int before=notifications;e->fn(e);CHECK(notifications-before<=2 && mbufs==0);
}
static void tick(void)
{
    CHECK(timer.active);now=timer.due;pool_used=0;fire_timer();run_event();
}
static void begin_case(void)
{
    CHECK(events_live==0 && timers_live==0 && mbufs==0);
    requests=notifications=attempts=pool_used=completed=0;
    now=0;reply_size=248;authorized=ble_ota_enabled=callback_allowed=true;
    ble_ota_recovering=false;ble_ota_owner_valid=true;ble_ota_mgmt_val_handle=21;
    ble_ota_management=(ble_ota_management_t){.request=request};
    CHECK(ble_gatts_add_svcs(ble_ota_gatt_svcs)==0);
    allocation_failures=notify_failure=fail_at_attempt=0;
    timer_create_result=timer_join_result=timer_delete_result=timer_start_result=0;
    ble_ota_conn_handle=3;callback_in_flight=false;
    tinyrt_mgmt_reset(&received);tinyrt_mgmt_reset(&ble_ota_mgmt_rx);
    CHECK(ble_ota_management_tx_init()==ESP_OK);
}
static void finish_case(void)
{
    CHECK(ble_ota_management_tx_deinit()==ESP_OK);
    CHECK(!timer.live && !queued_event && !ble_ota_mgmt_tx.active && events_live==0 && timers_live==0);
}
int main(void)
{
    for(unsigned size=248;size<=254;size+=6) {
        begin_case();reply_size=size;
        CHECK(send_request()==0 && requests==1 && notifications==0);
        CHECK(send_request()==BLE_ATT_ERR_INSUFFICIENT_RES && requests==1);
        authorized=false;
        CHECK(send_request()==BLE_ATT_ERR_INSUFFICIENT_AUTHEN && requests==1);
        authorized=true;
        for(unsigned i=0;ble_ota_mgmt_tx.active;i++) { CHECK(i<30);tick(); }
        CHECK(completed==1 && received.total==size+2 && received.payload[0]==0 && received.payload[1]==0);
        for(unsigned i=0;i<size;i++)CHECK(received.payload[i+2]==(uint8_t)i);
        CHECK(notifications==(int)((size+11)/10) && attempts==notifications);
        finish_case();
    }
    puts("PASS 250/256-byte replies drain in batches, authenticate before busy, and cannot be overwritten");
    begin_case();CHECK(send_request()==0);allocation_failures=1;tick();
    CHECK(ble_ota_mgmt_tx.offset==0 && notifications==0 && timer.active);
    for(int i=0;i<3;i++) {
        notify_failure=i==0?BLE_HS_ENOMEM:i==1?BLE_HS_EAGAIN:BLE_HS_EBUSY;
        tick();CHECK(ble_ota_mgmt_tx.offset==0 && notifications==0 && mbufs==0);
    }
    while(ble_ota_mgmt_tx.active)tick();
    CHECK(completed==1 && received.total==250);finish_case();
    begin_case();CHECK(send_request()==0);fail_at_attempt=2;tick();
    CHECK(ble_ota_mgmt_tx.offset==10 && notifications==1 && timer.active);
    while(ble_ota_mgmt_tx.active)tick();
    CHECK(completed==1 && received.total==250 && notifications==25);
    for(unsigned i=0;i<248;i++)CHECK(received.payload[i+2]==(uint8_t)i);
    finish_case();
    puts("PASS allocation and consumed-mbuf transient failures retry the same fragment");
    begin_case();CHECK(send_request()==0);allocation_failures=1000;
    int64_t deadline=ble_ota_mgmt_tx.deadline_us;
    for(unsigned i=0;ble_ota_mgmt_tx.active;i++) {
        CHECK(i<501);CHECK(ble_ota_mgmt_tx.deadline_us==deadline);
        if(i%50==0)CHECK(send_request()==BLE_ATT_ERR_INSUFFICIENT_RES && requests==1);
        tick();
    }
    CHECK(now==5000000 && !timer.active && notifications==0);
    allocation_failures=0;CHECK(send_request()==0 && requests==2);finish_case();
    puts("PASS retry deadline is absolute and releases the pending request");
    begin_case();CHECK(send_request()==0);tick();CHECK(notifications==2);
    fire_timer(); /* Already queued before disconnect. */
    ble_ota_management_disconnect();ble_ota_conn_handle=7;tinyrt_mgmt_reset(&received);
    CHECK(!ble_ota_mgmt_tx.active && send_request()==0);
    int old_count=notifications;run_event();CHECK(notifications==old_count);
    while(ble_ota_mgmt_tx.active)tick();
    CHECK(last_notify_conn==7 && completed==1 && received.total==250);finish_case();
    puts("PASS disconnect drops the old reply and a stale event cannot send into a new session");
    begin_case();CHECK(send_request()==0);authorized=false;tick();
    CHECK(!ble_ota_mgmt_tx.active && notifications==0);finish_case();
    begin_case();CHECK(send_request()==0);notify_failure=BLE_HS_ENOTCONN;tick();
    CHECK(!ble_ota_mgmt_tx.active && notifications==0 && mbufs==0);finish_case();
    begin_case();CHECK(send_request()==0);callback_allowed=false;ble_ota_recovering=true;tick();
    CHECK(!ble_ota_mgmt_tx.active && notifications==0);finish_case();
    begin_case();timer_start_result=ESP_FAIL;
    CHECK(send_request()==BLE_ATT_ERR_INSUFFICIENT_RES && !ble_ota_mgmt_tx.active);finish_case();
    begin_case();CHECK(send_request()==0);callback_in_flight=true;timer_join_result=ESP_ERR_TIMEOUT;
    CHECK(ble_ota_management_tx_deinit()==ESP_ERR_TIMEOUT && events_live==1 && timers_live==1);
    timer_join_result=0;timer_delete_result=ESP_FAIL;
    CHECK(ble_ota_management_tx_deinit()==ESP_FAIL && events_live==1 && timers_live==1 && !callback_in_flight);
    timer_delete_result=0;finish_case();
    CHECK(notifications==0);
    puts("PASS timer join precedes queued event cleanup; failures retain retryable ownership");
    timer_create_result=ESP_ERR_NO_MEM;
    CHECK(ble_ota_management_tx_init()==ESP_ERR_NO_MEM && events_live==0 && timers_live==0);
    CHECK(ble_ota_management_tx_deinit()==ESP_OK);
    printf("BLE_MANAGEMENT %u checks PASS\n",checks);return 0;
}
