#include "fake_ble_lifecycle.h"
static int thread_stop_result;
static struct test_gate *caller_finished;
static int caller_stop(void *arg)
{ (void)arg;thread_stop_result=ble_ota_stop();gate_signal(caller_finished);return 0; }
static struct test_gate *self_checked;
static int self_result;
static void stop_from_callback(struct ble_npl_event *event)
{ (void)event;self_result=ble_ota_stop();gate_signal(self_checked); }

int main(void)
{
    if(mtx_init(&task_state_lock,mtx_plain)!=thrd_success || mtx_init(&checks_lock,mtx_plain)!=thrd_success ||
       mtx_init(&queue_lock,mtx_plain)!=thrd_success ||
       cnd_init(&queue_condition)!=thrd_success)return 2;
    reset();internal_free=37955;internal_largest=24576;
    CHECK(ble_ota_start(sinks)==ESP_ERR_NO_MEM && initialized==0 && !ble_ota_enabled && !ble_ota_port_stopped && !ble_ota_host_task_handle);
    CHECK(ble_ota_stop()==ESP_OK && initialized==0 && !port_initialized);
    internal_free=44u*1024u-1;internal_largest=11776;
    CHECK(ble_ota_start(sinks)==ESP_ERR_NO_MEM && initialized==0 && !ble_ota_enabled);
    internal_free=44u*1024u;internal_largest=11776;
    CHECK(ble_ota_start(sinks)==ESP_OK && initialized==1 && ble_ota_enabled);
    /* Idempotent start does not reject a running controller's smaller free heap. */
    internal_free=1;internal_largest=1;
    CHECK(ble_ota_start(sinks)==ESP_OK && initialized==1);
    CHECK(ble_ota_stop()==ESP_OK && !port_initialized);
    puts("PASS controller budget failure leaves no owner/port and retries after memory recovery");

    reset(); dynamic_heap_exhausted=true;
    CHECK(ble_ota_start(sinks)==ESP_OK);
    CHECK(ble_ota_stop()==ESP_OK && task_deleted==1 && !task_is_suspended());
    CHECK(ble_ota_start(sinks)==ESP_OK);
    CHECK(ble_ota_stop()==ESP_OK && task_deleted==2);
    puts("PASS static host stack survives dynamic heap exhaustion and immediate reuse");

    reset(); start_ok();
    suspend_entered=gate_create(); suspend_release=gate_create(); caller_finished=gate_create();
    thrd_t suspend_caller;
    CHECK(thrd_create(&suspend_caller,caller_stop,NULL)==thrd_success);
    CHECK(gate_wait(suspend_entered,10000));
    CHECK(!ble_ota_host_running && !task_is_suspended());
    CHECK(!gate_wait(caller_finished,100) && task_deleted==0 && host_freed==0);
    gate_signal(suspend_release);
    CHECK(thrd_join(suspend_caller,NULL)==thrd_success && thread_stop_result==ESP_OK);
    CHECK(task_deleted==1 && host_freed==1 && !ble_ota_host_task_handle);
    gate_destroy(suspend_entered); gate_destroy(suspend_release); gate_destroy(caller_finished);
    suspend_entered=suspend_release=caller_finished=NULL;
    puts("PASS stop waits for actual suspension after the host exit flag before deleting static buffers");

    reset(); create_result=0;
    CHECK(ble_ota_start(sinks)==ESP_ERR_NO_MEM);
    CHECK(!ble_ota_enabled && !ble_ota_port_stopped && !port_initialized && !pending_task);
    CHECK(initialized==1 && created==1 && deinitialized==1 && stopped==0);
    CHECK(ble_ota_stop()==ESP_OK && deinitialized==1);
    create_result=pdPASS;
    CHECK(ble_ota_start(sinks)==ESP_OK && ble_ota_enabled && initialized==2 && created==2);
    CHECK(ble_ota_stop()==ESP_OK && !port_initialized);
    puts("PASS task allocation failure returns NO_MEM, releases port, and permits retry");

    reset(); create_result=0; deinit_result=ESP_FAIL;
    CHECK(ble_ota_start(sinks)==ESP_ERR_NO_MEM && !ble_ota_enabled && ble_ota_port_stopped);
    CHECK(port_initialized && stopped==0 && deinitialized==1);
    CHECK(ble_ota_stop()==ESP_FAIL && !ble_ota_enabled && ble_ota_port_stopped);
    CHECK(stopped==0 && deinitialized==2);
    CHECK(ble_ota_start(sinks)==ESP_FAIL && !ble_ota_enabled);
    CHECK(initialized==1 && created==1 && stopped==0 && deinitialized==3);
    deinit_result=ESP_OK; create_result=pdPASS;
    CHECK(ble_ota_start(sinks)==ESP_OK && ble_ota_enabled);
    CHECK(initialized==2 && created==2 && deinitialized==4);
    CHECK(ble_ota_stop()==ESP_OK && !port_initialized);
    puts("PASS failed rollback remains owned, disabled, and retryable without a phantom host stop");

    for (int stage=0; stage<3; stage++) {
        reset(); create_result=0;
        if (stage==0) deinit_result=ESP_FAIL;
        if (stage==1) disable_result=ESP_FAIL;
        if (stage==2) controller_deinit_result=ESP_FAIL;
        CHECK(ble_ota_start(sinks)==ESP_ERR_NO_MEM && !ble_ota_enabled && ble_ota_port_stopped);
        CHECK(ble_ota_start(sinks)==ESP_FAIL && !ble_ota_enabled && ble_ota_port_stopped);
        CHECK(initialized==1 && created==1 && stopped==0);
        CHECK(host_freed==(stage>0) && controller_disabled==(stage>1) && controller_freed==0);
        deinit_result=disable_result=controller_deinit_result=ESP_OK;
        CHECK(ble_ota_stop()==ESP_OK && !ble_ota_enabled && !ble_ota_port_stopped);
        CHECK(!ble_ota_host_deinitialized && !ble_ota_controller_disabled);
        CHECK(host_freed==1 && controller_disabled==1 && controller_freed==1);
        create_result=pdPASS;
        CHECK(ble_ota_start(sinks)==ESP_OK && ble_ota_enabled);
        CHECK(ble_ota_stop()==ESP_OK && !port_initialized);
        CHECK(host_freed==2 && controller_disabled==2 && controller_freed==2);
    }
    puts("PASS partial host/controller rollback resumes exactly once at every failed stage");
    reset();tx_init_result=ESP_ERR_NO_MEM;
    CHECK(ble_ota_start(sinks)==ESP_ERR_NO_MEM && !port_initialized && created==0);
    CHECK(host_freed==1 && controller_freed==1 && !tx_initialized);
    tx_init_result=0;start_ok();tx_deinit_result=ESP_FAIL;
    CHECK(ble_ota_stop()==ESP_FAIL && ble_ota_port_stopped && tx_initialized);
    CHECK(host_freed==1 && controller_freed==1);
    tx_deinit_result=0;
    CHECK(ble_ota_stop()==ESP_OK && !tx_initialized && stopped==1);

    for (int stage=0; stage<3; stage++) {
        reset();
        if (stage==0) init_result=ESP_FAIL;
        if (stage==1) count_result=1;
        if (stage==2) add_result=1;
        CHECK(ble_ota_start(sinks)==ESP_FAIL && !ble_ota_enabled && !port_initialized);
        CHECK(created==0 && stopped==0 && deinitialized==(stage!=0));
        init_result=count_result=add_result=0;
        start_ok();
        CHECK(ble_ota_stop()==ESP_OK);
    }
    reset();
    start_ok();
    CHECK(ble_ota_start(sinks)==ESP_OK && created==1 && initialized==1);
    CHECK(ble_ota_stop()==ESP_OK);
    CHECK(stopped==1 && aborted==1 && deinitialized==1 && management_cleared==1);
    CHECK(delayed>=1 && task_deleted==1 && sdk_task_deinit==0);
    CHECK(!ble_ota_enabled && !ble_ota_host_synced && ble_ota_conn_handle==BLE_HS_CONN_HANDLE_NONE);
    CHECK(ble_ota_stop()==ESP_OK);
    CHECK(stopped==1 && aborted==1 && deinitialized==1 && management_cleared==1);
    puts("PASS stop waits for callbacks and host return before deinit; repeated stop is idle");

    reset(); start_ok(); stop_result=1;
    CHECK(ble_ota_stop()==ESP_FAIL);
    CHECK(aborted==0 && deinitialized==0 && management_cleared==0 && callbacks_running);
    CHECK(ble_ota_enabled && pending_task);
    stop_result=0;
    CHECK(ble_ota_stop()==ESP_OK && stopped==2 && deinitialized==1);
    puts("PASS failed host stop retains live transfer resources and remains retryable");

    reset(); start_ok(); deinit_result=ESP_FAIL;
    CHECK(ble_ota_stop()==ESP_FAIL && ble_ota_enabled && stopped==1);
    deinit_result=ESP_OK;
    CHECK(ble_ota_stop()==ESP_OK && !ble_ota_enabled && stopped==1 && deinitialized==2);
    reset();start_ok();hold_completion=true;
    int64_t timeout_start=esp_timer_get_time();
    CHECK(svc_ota_disable()==ESP_ERR_TIMEOUT);
    CHECK(esp_timer_get_time()-timeout_start>=5000000 && esp_timer_get_time()-timeout_start<6500000);
    CHECK(stopped==1 && completion_ready && ble_ota_host_running && tx_initialized && port_initialized);
    CHECK(aborted==0 && deinitialized==0 && !ble_ota_enabled);
    CHECK(ble_ota_start(sinks)==ESP_ERR_INVALID_STATE && initialized==1 && created==1);
    ble_npl_eventq_put(&host_queue,&completion_event);
    CHECK(svc_ota_disable()==ESP_OK && stopped==1 && !port_initialized);
    puts("PASS OTA service retries after bounded stop timeout retains host/listener/queue, rejects restart, and retries the same stop");

    reset();start_ok();
    completion_entered=gate_create();
    completion_release=gate_create();
    caller_finished=gate_create();
    CHECK(completion_entered && completion_release);
    thrd_t caller;CHECK(thrd_create(&caller,caller_stop,NULL)==thrd_success);
    CHECK(gate_wait(completion_entered,10000));
    CHECK(!gate_wait(caller_finished,0));
    CHECK(ble_ota_host_running && deinitialized==0 && aborted==0 && tx_initialized);
    gate_signal(completion_release);
    CHECK(gate_wait(caller_finished,10000) && thread_stop_result==ESP_OK);
    CHECK(thrd_join(caller,NULL)==thrd_success);
    gate_destroy(caller_finished);gate_destroy(completion_entered);gate_destroy(completion_release);
    puts("PASS listener completion alone cannot release resources before its entire host event returns");

    reset();start_ok();self_checked=gate_create();CHECK(self_checked);
    struct ble_npl_event self_event={0};ble_npl_event_init(&self_event,stop_from_callback,NULL);
    ble_npl_eventq_put(&host_queue,&self_event);
    CHECK(gate_wait(self_checked,10000));
    CHECK(self_result==ESP_ERR_INVALID_STATE && stopped==0 && ble_ota_enabled && ble_ota_host_running);
    ble_npl_event_deinit(&self_event);gate_destroy(self_checked);
    CHECK(ble_ota_stop()==ESP_OK);
    puts("PASS a host callback cannot synchronously stop and wait for its own queue");

    reset();start_ok();stop_result=BLE_HS_EALREADY;
    CHECK(ble_ota_stop()==ESP_OK && stopped==1 && !port_initialized);
    reset();start_ok();stop_result=BLE_HS_EBUSY;
    CHECK(ble_ota_stop()==ESP_OK && stopped==1 && !port_initialized);
    reset();start_ok();inline_completion=true;completion_status=stop_result=9;
    CHECK(ble_ota_stop()==ESP_OK && stopped==1 && !port_initialized);
    puts("PASS already-stopped, in-progress and synchronous completed-error callbacks release ownership once");
    for(unsigned cycle=0;cycle<100;cycle++) {
        reset();start_ok();
        CHECK(ble_ota_stop()==ESP_OK && !port_initialized && !tx_initialized);
        CHECK(stopped==1 && host_freed==1 && controller_freed==1 && task_deleted==1);
    }
    puts("PASS 100 real host-thread start/stop cycles leave no queued stop or live resources");
    printf("BLE_START_STOP %lu checks PASS\n", (unsigned long)checks);
    return 0;
}
