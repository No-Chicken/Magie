#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <threads.h>
#include <time.h>


typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_TIMEOUT 0x107
#define BLE_HS_EALREADY 2
#define BLE_HS_EBUSY 15
#define BLE_NPL_TIME_FOREVER UINT32_MAX
#define BLE_HS_CONN_HANDLE_NONE 0xffff
#define BLE_ERR_REM_USER_CONN_TERM 0x13
#define BLE_HS_IO_DISPLAY_ONLY 0
#define BLE_SM_PAIR_KEY_DIST_ENC 1
#define BLE_SM_PAIR_KEY_DIST_ID 2
#define BLE_OTA_TARGET_COUNT 3
#define BLE_OTA_DEVICE_NAME "EEBadge"
#define NIMBLE_HS_STACK_SIZE 12288
#define NIMBLE_CORE 0
#define configMAX_PRIORITIES 25
#define pdPASS 1
#define CONFIG_BT_CONTROLLER_ENABLED 1
#define DRAM_ATTR
typedef uint8_t StackType_t;
typedef struct { unsigned reserved; } StaticTask_t;
typedef enum { eRunning, eSuspended } eTaskState;
#define MALLOC_CAP_INTERNAL 1
#define MALLOC_CAP_8BIT 2
#define MALLOC_CAP_SPIRAM 4
static size_t internal_free=64u*1024u,internal_largest=32u*1024u;
static size_t heap_caps_get_free_size(unsigned caps) { (void)caps;return internal_free; }
static size_t heap_caps_get_largest_free_block(unsigned caps) { (void)caps;return internal_largest; }
static void heap_caps_print_heap_info(unsigned caps) { (void)caps; }
#define ESP_LOGE(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
static unsigned checks;
static mtx_t checks_lock;
static void count_check(void) { mtx_lock(&checks_lock);checks++;mtx_unlock(&checks_lock); }
#define CHECK(expr) do { count_check(); if (!(expr)) { \
    fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#expr); exit(1); \
} } while(0)

typedef struct {
    void (*begin)(void), (*write)(void), (*finish)(void), (*abort)(void);
} ble_ota_sink_t;
static ble_ota_sink_t s_sinks[BLE_OTA_TARGET_COUNT];
static bool s_sink_valid[BLE_OTA_TARGET_COUNT];
static bool s_enabled, s_host_synced, s_port_stopped, s_host_running;
static bool s_host_deinitialized, s_controller_disabled;
static bool s_recovering, s_recovery_cleared;
static mtx_t s_security_lock;
#define portENTER_CRITICAL(p) mtx_lock(p)
#define portEXIT_CRITICAL(p) mtx_unlock(p)
static int store_resets;
static void ble_pairing_store_reset(void) { store_resets++; }
static uint16_t s_conn_handle;
static bool callbacks_running, port_initialized, run_returned;
static int aborted, stopped, deinitialized, stop_result, management_cleared, deinit_result;
static int init_result, count_result, add_result, created, create_result, initialized;
static int task_deleted, sdk_task_deinit, delayed;
static bool host_allocated, controller_enabled, controller_allocated;
static int disable_result, controller_deinit_result;
static int host_freed, controller_disabled, controller_freed;
static void (*pending_task)(void *);
static thrd_t host_thread;
static bool host_thread_live;
static _Thread_local bool host_context;
static _Thread_local unsigned task_identity;
static unsigned host_identity;
static bool dynamic_heap_exhausted;
static bool task_suspended;
static mtx_t task_state_lock;
static bool task_is_suspended(void) { mtx_lock(&task_state_lock); bool value=task_suspended; mtx_unlock(&task_state_lock); return value; }
static void set_task_suspended(bool value) { mtx_lock(&task_state_lock); task_suspended=value; mtx_unlock(&task_state_lock); }
struct test_gate { mtx_t lock;cnd_t changed;bool signaled; };
static struct timespec after_ms(unsigned ms)
{
    struct timespec until;timespec_get(&until,TIME_UTC);
    until.tv_sec+=ms/1000;until.tv_nsec+=(long)(ms%1000)*1000000;
    if(until.tv_nsec>=1000000000) { until.tv_sec++;until.tv_nsec-=1000000000; }
    return until;
}
static struct test_gate *gate_create(void)
{
    struct test_gate *g=calloc(1,sizeof(*g));CHECK(g);
    CHECK(mtx_init(&g->lock,mtx_plain)==thrd_success && cnd_init(&g->changed)==thrd_success);return g;
}
static void gate_signal(struct test_gate *g)
{ mtx_lock(&g->lock);g->signaled=true;cnd_broadcast(&g->changed);mtx_unlock(&g->lock); }
static bool gate_wait(struct test_gate *g,unsigned ms)
{
    struct timespec until=after_ms(ms);mtx_lock(&g->lock);
    while(!g->signaled) { if(!ms || cnd_timedwait(&g->changed,&g->lock,&until)==thrd_timedout)break; }
    bool ready=g->signaled;mtx_unlock(&g->lock);return ready;
}
static void gate_destroy(struct test_gate *g) { cnd_destroy(&g->changed);mtx_destroy(&g->lock);free(g); }
static bool hold_completion, completion_ready, inline_completion;
static int completion_status;
static struct test_gate *completion_entered, *completion_release;
static struct test_gate *task_release;
static struct test_gate *suspend_entered, *suspend_release;
static bool owner_is_host(void) { return host_context; }
typedef void *TaskHandle_t;
static TaskHandle_t xTaskGetCurrentTaskHandle(void) { return host_context ? &host_identity : &task_identity; }
static int64_t esp_timer_get_time(void)
{ struct timespec now;timespec_get(&now,TIME_UTC);return (int64_t)now.tv_sec*1000000+now.tv_nsec/1000; }
struct ble_npl_event { void (*fn)(struct ble_npl_event *); bool ready,queued; };
struct ble_npl_eventq { struct ble_npl_event *items[16]; unsigned count; };
struct ble_hs_stop_listener { void (*fn)(int,void *); void *arg; };
static struct ble_npl_eventq host_queue;
static mtx_t queue_lock;
static cnd_t queue_condition;
static struct ble_npl_event completion_event;
static struct ble_hs_stop_listener *pending_listener;
static bool legacy_stop_done;
static struct ble_npl_eventq *nimble_port_get_dflt_eventq(void) { return &host_queue; }
static void ble_npl_event_init(struct ble_npl_event *e,void (*fn)(struct ble_npl_event *),void *arg)
{ CHECK(!e->ready && !arg); e->fn=fn;e->ready=true;e->queued=false; }
static void ble_npl_event_deinit(struct ble_npl_event *e)
{ CHECK(e->ready && !e->queued);e->ready=false; }
static void ble_npl_eventq_put(struct ble_npl_eventq *q,struct ble_npl_event *e)
{
    CHECK(q==&host_queue && e->ready);
    mtx_lock(&queue_lock);
    if(!e->queued) { CHECK(q->count<16);q->items[q->count++]=e;e->queued=true; }
    cnd_signal(&queue_condition);mtx_unlock(&queue_lock);
}
static struct ble_npl_event *ble_npl_eventq_get(struct ble_npl_eventq *q,uint32_t timeout)
{
    CHECK(owner_is_host() && q==&host_queue && timeout==BLE_NPL_TIME_FOREVER);
    mtx_lock(&queue_lock);
    struct timespec deadline=after_ms(10000);
    while(!q->count)CHECK(cnd_timedwait(&queue_condition,&queue_lock,&deadline)==thrd_success);
    struct ble_npl_event *e=q->items[0];
    memmove(q->items,q->items+1,--q->count*sizeof(q->items[0]));e->queued=false;
    mtx_unlock(&queue_lock);return e;
}
static void ble_npl_event_run(struct ble_npl_event *e) { CHECK(owner_is_host());e->fn(e); }
static void complete_stop(struct ble_npl_event *e)
{
    (void)e;CHECK(owner_is_host() && pending_listener);
    callbacks_running=false;completion_ready=false;
    pending_listener->fn(completion_status,pending_listener->arg);pending_listener=NULL;
    if(completion_entered) {
        gate_signal(completion_entered);
        CHECK(gate_wait(completion_release,10000));
    }
}
static int ble_hs_stop(struct ble_hs_stop_listener *listener,void (*fn)(int,void *),void *arg)
{
    /* Actual IDF ble_hs_stop removes/requeues a callout on this same queue.
     * A concurrent host consumer can empty it after its length snapshot. */
    CHECK(owner_is_host());
    stopped++;
    if(stop_result==BLE_HS_EALREADY) { callbacks_running=false;return stop_result; }
    if(stop_result && stop_result!=BLE_HS_EBUSY && !inline_completion)return stop_result;
    listener->fn=fn;listener->arg=arg;pending_listener=listener;
    completion_ready=true;
    if(inline_completion)complete_stop(&completion_event);
    else if(!hold_completion)ble_npl_eventq_put(&host_queue,&completion_event);
    return stop_result;
}
static void join_task(void)
{
    if(host_thread_live) {
        CHECK(thrd_join(host_thread,NULL)==thrd_success);
        host_thread_live=false;pending_task=NULL;
    }
}
static int thread_entry(void *arg)
{ (void)arg;host_context=true;pending_task(NULL);return 0; }

static void no_op(void) { }
static void on_sync(void) { }
static void on_reset(int reason) { (void)reason; }
static int no_bond_eviction(void *event, void *arg) { (void)event; (void)arg; return 0; }
static struct {
    void (*reset_cb)(int);
    void (*sync_cb)(void);
    int (*store_status_cb)(void *, void *);
    int sm_io_cap, sm_bonding, sm_mitm, sm_sc, sm_sc_only, sm_sec_lvl;
    int sm_our_key_dist, sm_their_key_dist;
} ble_hs_cfg;
static const int s_gatt_svcs[1];
static void ble_store_config_init(void) { }
static bool tx_initialized;
static int tx_init_result, tx_deinit_result;
static esp_err_t management_tx_init(void)
{ CHECK(port_initialized && !tx_initialized);if(!tx_init_result)tx_initialized=true;return tx_init_result; }
static esp_err_t management_tx_deinit(void)
{ CHECK(!s_host_running && !callbacks_running);join_task();if(!tx_deinit_result)tx_initialized=false;return tx_deinit_result; }
static int ble_gatts_count_cfg(const void *p) { (void)p; return count_result; }
static int ble_gatts_add_svcs(const void *p) { (void)p; return add_result; }
static int ble_svc_gap_device_name_set(const char *name) { (void)name; return 0; }
static void management_tx_reset(void) { CHECK(owner_is_host()); }
static void management_disconnect(void) { CHECK(!callbacks_running); management_cleared++; }
static void xfer_abort(void)
{
    /* 调用者任务不能在接收回调可能引用缓冲时释放它。 */
    CHECK(!callbacks_running);
    aborted++;
}
static int ble_gap_adv_stop(void) { return 0; }
static int ble_gap_terminate(uint16_t conn, int reason)
{ (void)conn; (void)reason; return 0; }
static esp_err_t nimble_port_init(void)
{
    CHECK(!port_initialized && !pending_task);
    initialized++;
    if (!init_result) {
        port_initialized=host_allocated=controller_enabled=controller_allocated=true;
    }
    return init_result;
}
static int create_test_task(void (*task)(void *), const char *name,
    unsigned stack, void *param, unsigned priority, void *handle, int core)
{
    (void)name; (void)handle;
    CHECK(port_initialized && !pending_task && !param);
    CHECK(stack==12288 && priority==21 && core==0);
    created++;
    if (create_result==pdPASS) {
        pending_task=task;callbacks_running=true;run_returned=false;
        CHECK(thrd_create(&host_thread,thread_entry,NULL)==thrd_success);host_thread_live=true;
    }
    return create_result;
}
static int xTaskCreatePinnedToCore(void (*task)(void *), const char *name,
    unsigned stack, void *param, unsigned priority, void *handle, int core)
{
    if (dynamic_heap_exhausted) { created++; return 0; }
    return create_test_task(task,name,stack,param,priority,handle,core);
}
static TaskHandle_t xTaskCreateStaticPinnedToCore(void (*task)(void *), const char *name,
    unsigned stack, void *param, unsigned priority, StackType_t *buffer, StaticTask_t *tcb, int core)
{
    CHECK(buffer && tcb && !task_is_suspended());
    return create_test_task(task,name,stack,param,priority,NULL,core)==pdPASS ? &host_identity : NULL;
}
static eTaskState eTaskGetState(TaskHandle_t task)
{ CHECK(task==&host_identity); return task_is_suspended() ? eSuspended : eRunning; }
static void vTaskSuspend(TaskHandle_t task)
{
    CHECK(task==NULL && owner_is_host() && !s_host_running && !callbacks_running);
    if (suspend_entered) {
        gate_signal(suspend_entered);
        CHECK(gate_wait(suspend_release,10000));
    }
    set_task_suspended(true);
    CHECK(gate_wait(task_release,10000));
    thrd_exit(0);
}
static void nimble_port_run(void)
{
    while(!legacy_stop_done)ble_npl_event_run(ble_npl_eventq_get(&host_queue,BLE_NPL_TIME_FOREVER));
    run_returned=true;
}
static void vTaskDelete(void *task)
{
    CHECK(!s_host_running && !callbacks_running);
    task_deleted++;
    if (!task) thrd_exit(0);
    CHECK(task==&host_identity && task_is_suspended());
    gate_signal(task_release); join_task();
    set_task_suspended(false);
}
static void vTaskDelay(unsigned ticks)
{ CHECK(ticks>0);delayed++;struct timespec delay={0,1000000};thrd_sleep(&delay,NULL); }
static void legacy_complete(int status,void *arg)
{ (void)status;(void)arg;legacy_stop_done=true; }
static int nimble_port_stop(void)
{
    static struct ble_hs_stop_listener listener;
    CHECK(port_initialized && pending_task);
    /* Keep the installed SDK's cross-thread call chain in the RED fixture. */
    return ble_hs_stop(&listener,legacy_complete,NULL);
}
static esp_err_t esp_nimble_deinit(void)
{
    CHECK(port_initialized && !callbacks_running && !pending_task);
    CHECK(!s_host_running && host_allocated && !tx_initialized);
    deinitialized++;
    if (!deinit_result) { host_allocated=false; host_freed++; }
    return deinit_result;
}
static esp_err_t esp_bt_controller_disable(void)
{
    CHECK(!host_allocated && controller_allocated && controller_enabled);
    if (!disable_result) { controller_enabled=false; controller_disabled++; }
    return disable_result;
}
static esp_err_t esp_bt_controller_deinit(void)
{
    CHECK(!host_allocated && !controller_enabled && controller_allocated);
    if (!controller_deinit_result) {
        controller_allocated=port_initialized=false;
        controller_freed++;
    }
    return controller_deinit_result;
}
/* Mirror IDF's partial cleanup: failure after host deinit does not undo it. */
static esp_err_t nimble_port_deinit(void)
{
    esp_err_t err=esp_nimble_deinit();
    if (err) return err;
    err=esp_bt_controller_disable();
    return err ? err : esp_bt_controller_deinit();
}

enum { SVC_OTA_STATE_IDLE, SVC_OTA_STATE_SUCCESS, SVC_OTA_STATE_FAILED };
static int s_state,s_err;
static unsigned s_received,s_total;
static mtx_t ota_lock;
static mtx_t *s_lock=&ota_lock;
enum { SVC_TRANSFER_BLE=0, SVC_TRANSFER_USB=2 };
static int s_transport;
static bool s_accepting,s_active,s_connected;
static mtx_t operation_lock,lifecycle_lock;
static mtx_t *s_operation=&operation_lock,*s_lifecycle=&lifecycle_lock;
static void handle_discard(void) {}
static esp_err_t svc_ota_usb_stop(void) { return ESP_OK; }
#define portMAX_DELAY UINT32_MAX
static bool svc_apps_owns_ble(void) { return false; }
static bool ensure_ready(void) { return true; }
static int xSemaphoreTake(mtx_t *lock,uint32_t wait) { (void)wait;return mtx_lock(lock)==thrd_success; }
static void xSemaphoreGive(mtx_t *lock) { mtx_unlock(lock); }
#include "ble_stop_under_test.h"

static const ble_ota_sink_t sink={no_op,no_op,no_op,no_op};
static const ble_ota_sink_t *const sinks[BLE_OTA_TARGET_COUNT]={&sink,NULL,NULL};
static void reset(void)
{
    join_task();
    if (task_release) gate_destroy(task_release);
    task_release=gate_create();
    dynamic_heap_exhausted=false;internal_free=64u*1024u;internal_largest=32u*1024u;
    suspend_entered=suspend_release=NULL;
    set_task_suspended(false);
    CHECK(!port_initialized && !pending_task);
    CHECK(!tx_initialized && host_queue.count==0);
    completion_event=(struct ble_npl_event){complete_stop,true,false};
    pending_listener=NULL;hold_completion=completion_ready=legacy_stop_done=inline_completion=false;
    completion_status=0;completion_entered=completion_release=NULL;
    s_enabled=s_host_synced=s_port_stopped=s_host_running=false;
    s_host_deinitialized=s_controller_disabled=false;
    s_recovering=s_recovery_cleared=false;
    s_conn_handle=BLE_HS_CONN_HANDLE_NONE;
    aborted=stopped=deinitialized=stop_result=management_cleared=deinit_result=0;
    initialized=created=init_result=count_result=add_result=0;
    task_deleted=sdk_task_deinit=delayed=store_resets=0;
    host_freed=controller_disabled=controller_freed=0;
    disable_result=controller_deinit_result=0;
    tx_init_result=tx_deinit_result=0;
    create_result=pdPASS;
    callbacks_running=run_returned=false;
}
static void start_ok(void)
{
    CHECK(ble_ota_start(sinks)==ESP_OK);
    CHECK(s_enabled && port_initialized && callbacks_running && created==1);
    s_host_synced=true;
    s_conn_handle=1;
}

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
    if(mtx_init(&task_state_lock,mtx_plain)!=thrd_success || mtx_init(&checks_lock,mtx_plain)!=thrd_success || mtx_init(&s_security_lock,mtx_plain)!=thrd_success ||
       mtx_init(&queue_lock,mtx_plain)!=thrd_success || mtx_init(&ota_lock,mtx_plain)!=thrd_success ||
       mtx_init(&operation_lock,mtx_plain)!=thrd_success || mtx_init(&lifecycle_lock,mtx_plain)!=thrd_success ||
       cnd_init(&queue_condition)!=thrd_success)return 2;
    reset();internal_free=37955;internal_largest=24576;
    CHECK(ble_ota_start(sinks)==ESP_ERR_NO_MEM && initialized==0 && !s_enabled && !s_port_stopped && !s_host_task_handle);
    CHECK(ble_ota_stop()==ESP_OK && initialized==0 && !port_initialized);
    internal_free=44u*1024u-1;internal_largest=11776;
    CHECK(ble_ota_start(sinks)==ESP_ERR_NO_MEM && initialized==0 && !s_enabled);
    internal_free=44u*1024u;internal_largest=11776;
    CHECK(ble_ota_start(sinks)==ESP_OK && initialized==1 && s_enabled);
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
    CHECK(!s_host_running && !task_is_suspended());
    CHECK(!gate_wait(caller_finished,100) && task_deleted==0 && host_freed==0);
    gate_signal(suspend_release);
    CHECK(thrd_join(suspend_caller,NULL)==thrd_success && thread_stop_result==ESP_OK);
    CHECK(task_deleted==1 && host_freed==1 && !s_host_task_handle);
    gate_destroy(suspend_entered); gate_destroy(suspend_release); gate_destroy(caller_finished);
    suspend_entered=suspend_release=caller_finished=NULL;
    puts("PASS stop waits for actual suspension after the host exit flag before deleting static buffers");

    reset(); create_result=0;
    CHECK(ble_ota_start(sinks)==ESP_ERR_NO_MEM);
    CHECK(!s_enabled && !s_port_stopped && !port_initialized && !pending_task);
    CHECK(initialized==1 && created==1 && deinitialized==1 && stopped==0);
    CHECK(ble_ota_stop()==ESP_OK && deinitialized==1);
    create_result=pdPASS;
    CHECK(ble_ota_start(sinks)==ESP_OK && s_enabled && initialized==2 && created==2);
    CHECK(ble_ota_stop()==ESP_OK && !port_initialized);
    puts("PASS task allocation failure returns NO_MEM, releases port, and permits retry");

    reset(); create_result=0; deinit_result=ESP_FAIL;
    CHECK(ble_ota_start(sinks)==ESP_ERR_NO_MEM && !s_enabled && s_port_stopped);
    CHECK(port_initialized && stopped==0 && deinitialized==1);
    CHECK(ble_ota_stop()==ESP_FAIL && !s_enabled && s_port_stopped);
    CHECK(stopped==0 && deinitialized==2);
    CHECK(ble_ota_start(sinks)==ESP_FAIL && !s_enabled);
    CHECK(initialized==1 && created==1 && stopped==0 && deinitialized==3);
    deinit_result=ESP_OK; create_result=pdPASS;
    CHECK(ble_ota_start(sinks)==ESP_OK && s_enabled);
    CHECK(initialized==2 && created==2 && deinitialized==4);
    CHECK(ble_ota_stop()==ESP_OK && !port_initialized);
    puts("PASS failed rollback remains owned, disabled, and retryable without a phantom host stop");

    for (int stage=0; stage<3; stage++) {
        reset(); create_result=0;
        if (stage==0) deinit_result=ESP_FAIL;
        if (stage==1) disable_result=ESP_FAIL;
        if (stage==2) controller_deinit_result=ESP_FAIL;
        CHECK(ble_ota_start(sinks)==ESP_ERR_NO_MEM && !s_enabled && s_port_stopped);
        CHECK(ble_ota_start(sinks)==ESP_FAIL && !s_enabled && s_port_stopped);
        CHECK(initialized==1 && created==1 && stopped==0);
        CHECK(host_freed==(stage>0) && controller_disabled==(stage>1) && controller_freed==0);
        deinit_result=disable_result=controller_deinit_result=ESP_OK;
        CHECK(ble_ota_stop()==ESP_OK && !s_enabled && !s_port_stopped);
        CHECK(!s_host_deinitialized && !s_controller_disabled);
        CHECK(host_freed==1 && controller_disabled==1 && controller_freed==1);
        create_result=pdPASS;
        CHECK(ble_ota_start(sinks)==ESP_OK && s_enabled);
        CHECK(ble_ota_stop()==ESP_OK && !port_initialized);
        CHECK(host_freed==2 && controller_disabled==2 && controller_freed==2);
    }
    puts("PASS partial host/controller rollback resumes exactly once at every failed stage");
    reset();tx_init_result=ESP_ERR_NO_MEM;
    CHECK(ble_ota_start(sinks)==ESP_ERR_NO_MEM && !port_initialized && created==0);
    CHECK(host_freed==1 && controller_freed==1 && !tx_initialized);
    tx_init_result=0;start_ok();tx_deinit_result=ESP_FAIL;
    CHECK(ble_ota_stop()==ESP_FAIL && s_port_stopped && tx_initialized);
    CHECK(host_freed==1 && controller_freed==1);
    tx_deinit_result=0;
    CHECK(ble_ota_stop()==ESP_OK && !tx_initialized && stopped==1);

    for (int stage=0; stage<3; stage++) {
        reset();
        if (stage==0) init_result=ESP_FAIL;
        if (stage==1) count_result=1;
        if (stage==2) add_result=1;
        CHECK(ble_ota_start(sinks)==ESP_FAIL && !s_enabled && !port_initialized);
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
    CHECK(!s_enabled && !s_host_synced && s_conn_handle==BLE_HS_CONN_HANDLE_NONE);
    CHECK(ble_ota_stop()==ESP_OK);
    CHECK(stopped==1 && aborted==1 && deinitialized==1 && management_cleared==1);
    puts("PASS stop waits for callbacks and host return before deinit; repeated stop is idle");

    reset(); start_ok(); stop_result=1;
    CHECK(ble_ota_stop()==ESP_FAIL);
    CHECK(aborted==0 && deinitialized==0 && management_cleared==0 && callbacks_running);
    CHECK(s_enabled && pending_task);
    stop_result=0;
    CHECK(ble_ota_stop()==ESP_OK && stopped==2 && deinitialized==1);
    puts("PASS failed host stop retains live transfer resources and remains retryable");

    reset(); start_ok(); deinit_result=ESP_FAIL;
    CHECK(ble_ota_stop()==ESP_FAIL && s_enabled && stopped==1);
    deinit_result=ESP_OK;
    CHECK(ble_ota_stop()==ESP_OK && !s_enabled && stopped==1 && deinitialized==2);
    reset();start_ok();hold_completion=true;
    int64_t timeout_start=esp_timer_get_time();
    CHECK(svc_ota_disable()==ESP_ERR_TIMEOUT);
    CHECK(esp_timer_get_time()-timeout_start>=5000000 && esp_timer_get_time()-timeout_start<6500000);
    CHECK(stopped==1 && completion_ready && s_host_running && tx_initialized && port_initialized);
    CHECK(aborted==0 && deinitialized==0 && !s_enabled);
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
    CHECK(s_host_running && deinitialized==0 && aborted==0 && tx_initialized);
    gate_signal(completion_release);
    CHECK(gate_wait(caller_finished,10000) && thread_stop_result==ESP_OK);
    CHECK(thrd_join(caller,NULL)==thrd_success);
    gate_destroy(caller_finished);gate_destroy(completion_entered);gate_destroy(completion_release);
    puts("PASS listener completion alone cannot release resources before its entire host event returns");

    reset();start_ok();self_checked=gate_create();CHECK(self_checked);
    struct ble_npl_event self_event={0};ble_npl_event_init(&self_event,stop_from_callback,NULL);
    ble_npl_eventq_put(&host_queue,&self_event);
    CHECK(gate_wait(self_checked,10000));
    CHECK(self_result==ESP_ERR_INVALID_STATE && stopped==0 && s_enabled && s_host_running);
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
