#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <threads.h>
#include <time.h>


#include "ble_ota_internal.h"
#include "host/ble_hs_stop.h"
#include "nimble/nimble_port.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_bt.h"
#include "svc_ota.h"
#include "svc_ota_transport.h"
#include "fake_ble_host.h"
size_t internal_free=64u*1024u,internal_largest=32u*1024u;
size_t heap_caps_get_free_size(unsigned caps) { (void)caps;return internal_free; }
size_t heap_caps_get_largest_free_block(unsigned caps) { (void)caps;return internal_largest; }
void heap_caps_print_heap_info(unsigned caps) { (void)caps; }
unsigned checks;
mtx_t checks_lock;
void count_check(void) { mtx_lock(&checks_lock);checks++;mtx_unlock(&checks_lock); }
#define CHECK(expr) do { count_check(); if (!(expr)) { \
    fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#expr); exit(1); \
} } while(0)

bool callbacks_running, port_initialized;
int aborted, stopped, deinitialized, stop_result, management_cleared, deinit_result;
int init_result, count_result, add_result, created, create_result, initialized;
int task_deleted, sdk_task_deinit, delayed;
bool host_allocated, controller_enabled, controller_allocated;
int disable_result, controller_deinit_result;
int host_freed, controller_disabled, controller_freed;
void (*pending_task)(void *);
thrd_t host_thread;
bool host_thread_live;
static _Thread_local bool host_context;
static _Thread_local unsigned task_identity;
unsigned host_identity;
bool dynamic_heap_exhausted;
bool task_suspended;
mtx_t task_state_lock;
bool task_is_suspended(void) { mtx_lock(&task_state_lock); bool value=task_suspended; mtx_unlock(&task_state_lock); return value; }
void set_task_suspended(bool value) { mtx_lock(&task_state_lock); task_suspended=value; mtx_unlock(&task_state_lock); }
struct test_gate { mtx_t lock;cnd_t changed;bool signaled; };
struct timespec after_ms(unsigned ms)
{
    struct timespec until;timespec_get(&until,TIME_UTC);
    until.tv_sec+=ms/1000;until.tv_nsec+=(long)(ms%1000)*1000000;
    if(until.tv_nsec>=1000000000) { until.tv_sec++;until.tv_nsec-=1000000000; }
    return until;
}
struct test_gate *gate_create(void)
{
    struct test_gate *g=calloc(1,sizeof(*g));CHECK(g);
    CHECK(mtx_init(&g->lock,mtx_plain)==thrd_success && cnd_init(&g->changed)==thrd_success);return g;
}
void gate_signal(struct test_gate *g)
{ mtx_lock(&g->lock);g->signaled=true;cnd_broadcast(&g->changed);mtx_unlock(&g->lock); }
bool gate_wait(struct test_gate *g,unsigned ms)
{
    struct timespec until=after_ms(ms);mtx_lock(&g->lock);
    while(!g->signaled) { if(!ms || cnd_timedwait(&g->changed,&g->lock,&until)==thrd_timedout)break; }
    bool ready=g->signaled;mtx_unlock(&g->lock);return ready;
}
void gate_destroy(struct test_gate *g) { cnd_destroy(&g->changed);mtx_destroy(&g->lock);free(g); }
bool hold_completion, completion_ready, inline_completion;
int completion_status;
struct test_gate *completion_entered, *completion_release;
struct test_gate *task_release;
struct test_gate *suspend_entered, *suspend_release;
bool owner_is_host(void) { return host_context; }
TaskHandle_t xTaskGetCurrentTaskHandle(void) { return host_context ? &host_identity : &task_identity; }
int64_t esp_timer_get_time(void)
{ struct timespec now;timespec_get(&now,TIME_UTC);return (int64_t)now.tv_sec*1000000+now.tv_nsec/1000; }
struct ble_npl_eventq host_queue;
mtx_t queue_lock;
cnd_t queue_condition;
struct ble_npl_event completion_event;
struct ble_hs_stop_listener *pending_listener;
struct ble_npl_eventq *nimble_port_get_dflt_eventq(void) { return &host_queue; }
void ble_npl_event_init(struct ble_npl_event *e,void (*fn)(struct ble_npl_event *),void *arg)
{ CHECK(!e->ready && !arg); e->fn=fn;e->ready=true;e->queued=false; }
void ble_npl_event_deinit(struct ble_npl_event *e)
{ CHECK(e->ready && !e->queued);e->ready=false; }
void ble_npl_eventq_put(struct ble_npl_eventq *q,struct ble_npl_event *e)
{
    CHECK(q==&host_queue && e->ready);
    mtx_lock(&queue_lock);
    if(!e->queued) { CHECK(q->count<16);q->items[q->count++]=e;e->queued=true; }
    cnd_signal(&queue_condition);mtx_unlock(&queue_lock);
}
struct ble_npl_event *ble_npl_eventq_get(struct ble_npl_eventq *q,uint32_t timeout)
{
    CHECK(owner_is_host() && q==&host_queue && timeout==1000);
    mtx_lock(&queue_lock);
    struct timespec deadline=after_ms(timeout);
    while(!q->count) {
        int rc=cnd_timedwait(&queue_condition,&queue_lock,&deadline);
        if(rc==thrd_timedout) { mtx_unlock(&queue_lock);return NULL; }
        CHECK(rc==thrd_success);
    }
    struct ble_npl_event *e=q->items[0];
    memmove(q->items,q->items+1,--q->count*sizeof(q->items[0]));e->queued=false;
    mtx_unlock(&queue_lock);return e;
}
void ble_npl_event_run(struct ble_npl_event *e) { CHECK(owner_is_host());e->fn(e); }
void complete_stop(struct ble_npl_event *e)
{
    (void)e;CHECK(owner_is_host() && pending_listener);
    callbacks_running=false;completion_ready=false;
    pending_listener->fn(completion_status,pending_listener->arg);pending_listener=NULL;
    if(completion_entered) {
        gate_signal(completion_entered);
        CHECK(gate_wait(completion_release,10000));
    }
}
int ble_hs_stop(struct ble_hs_stop_listener *listener,void (*fn)(int,void *),void *arg)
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
void join_task(void)
{
    if(host_thread_live) {
        CHECK(thrd_join(host_thread,NULL)==thrd_success);
        host_thread_live=false;pending_task=NULL;
    }
}
int thread_entry(void *arg)
{ (void)arg;host_context=true;pending_task(NULL);return 0; }

esp_err_t sink_begin(void *ctx,uint32_t total) { (void)ctx;(void)total;return ESP_OK; }
esp_err_t sink_write(void *ctx,const void *data,size_t size) { (void)ctx;(void)data;(void)size;return ESP_OK; }
esp_err_t sink_finish(void *ctx) { (void)ctx;return ESP_OK; }
void sink_abort(void *ctx) { (void)ctx;CHECK(!callbacks_running);aborted++; }
void management_closed(void *ctx) { (void)ctx;CHECK(!callbacks_running);management_cleared++; }
bool tx_initialized;
int tx_init_result, tx_deinit_result;
int timer_identity;
esp_err_t esp_timer_create(const esp_timer_create_args_t *args,esp_timer_handle_t *out)
{ (void)args;CHECK(port_initialized && !tx_initialized);if(!tx_init_result){tx_initialized=true;*out=&timer_identity;}return tx_init_result; }
esp_err_t esp_timer_stop(esp_timer_handle_t t) { CHECK(t==&timer_identity);return ESP_OK; }
esp_err_t esp_timer_start_once(esp_timer_handle_t t,uint64_t delay) { (void)t;(void)delay;return ESP_OK; }
esp_err_t esp_timer_stop_blocking(esp_timer_handle_t t,uint32_t wait)
{ (void)t;CHECK(wait==UINT32_MAX && !ble_ota_host_running && !callbacks_running);join_task();return tx_deinit_result; }
esp_err_t esp_timer_delete(esp_timer_handle_t t) { CHECK(t==&timer_identity);tx_initialized=false;return ESP_OK; }
void ble_npl_eventq_remove(struct ble_npl_eventq *q,struct ble_npl_event *e)
{ CHECK(q==&host_queue && !e->queued); }
int ble_gatts_count_cfg(const struct ble_gatt_svc_def *p) { (void)p; return count_result; }
int ble_gatts_add_svcs(const struct ble_gatt_svc_def *p) { fake_ble_services=p; return add_result; }
int ble_gap_adv_stop(void) { return 0; }
int ble_gap_terminate(uint16_t conn, int reason)
{ (void)conn; (void)reason;fake_ble_terminations++; return 0; }
esp_err_t nimble_port_init(void)
{
    CHECK(!port_initialized && !pending_task);
    initialized++;
    if (!init_result) {
        port_initialized=host_allocated=controller_enabled=controller_allocated=true;
    }
    return init_result;
}
int create_test_task(void (*task)(void *), const char *name,
    unsigned stack, void *param, unsigned priority, void *handle, int core)
{
    (void)name; (void)handle;
    CHECK(port_initialized && !pending_task && !param);
    CHECK(stack==12288 && priority==21 && core==0);
    created++;
    if (create_result==pdPASS) {
        pending_task=task;callbacks_running=true;
        CHECK(thrd_create(&host_thread,thread_entry,NULL)==thrd_success);host_thread_live=true;
    }
    return create_result;
}

TaskHandle_t xTaskCreateStaticPinnedToCore(void (*task)(void *), const char *name,
    unsigned stack, void *param, unsigned priority, StackType_t *buffer, StaticTask_t *tcb, int core)
{
    CHECK(buffer && tcb && !task_is_suspended());
    return create_test_task(task,name,stack,param,priority,NULL,core)==pdPASS ? &host_identity : NULL;
}
eTaskState eTaskGetState(TaskHandle_t task)
{ CHECK(task==&host_identity); return task_is_suspended() ? eSuspended : eRunning; }
void vTaskSuspend(TaskHandle_t task)
{
    CHECK(task==NULL && owner_is_host() && !ble_ota_host_running && !callbacks_running);
    if (suspend_entered) {
        gate_signal(suspend_entered);
        CHECK(gate_wait(suspend_release,10000));
    }
    set_task_suspended(true);
    CHECK(gate_wait(task_release,10000));
    thrd_exit(0);
}

void vTaskDelete(void *task)
{
    CHECK(!ble_ota_host_running && !callbacks_running);
    task_deleted++;
    if (!task) thrd_exit(0);
    CHECK(task==&host_identity && task_is_suspended());
    gate_signal(task_release); join_task();
    set_task_suspended(false);
}
void vTaskDelay(unsigned ticks)
{ CHECK(ticks>0);delayed++;struct timespec delay={0,1000000};thrd_sleep(&delay,NULL); }


esp_err_t esp_nimble_deinit(void)
{
    CHECK(port_initialized && !callbacks_running && !pending_task);
    CHECK(!ble_ota_host_running && host_allocated && !tx_initialized);
    deinitialized++;
    if (!deinit_result) { host_allocated=false; host_freed++; }
    return deinit_result;
}
esp_err_t esp_bt_controller_disable(void)
{
    CHECK(!host_allocated && controller_allocated && controller_enabled);
    if (!disable_result) { controller_enabled=false; controller_disabled++; }
    return disable_result;
}
esp_err_t esp_bt_controller_deinit(void)
{
    CHECK(!host_allocated && !controller_enabled && controller_allocated);
    if (!controller_deinit_result) {
        controller_allocated=port_initialized=false;
        controller_freed++;
    }
    return controller_deinit_result;
}


esp_err_t svc_ota_usb_stop(void) { return ESP_OK; }
esp_err_t svc_ota_usb_start(bool firmware) {(void)firmware; return ESP_OK; }
const ble_ota_sink_t sink={sink_begin,sink_write,sink_finish,sink_abort,NULL,NULL};
const ble_ota_sink_t *const sinks[BLE_OTA_TARGET_COUNT]={&sink,NULL,NULL};
void reset(void)
{
    join_task();
    if (task_release) gate_destroy(task_release);
    task_release=gate_create();
    dynamic_heap_exhausted=false;internal_free=64u*1024u;internal_largest=32u*1024u;
    suspend_entered=suspend_release=NULL;
    set_task_suspended(false);
    CHECK(!port_initialized && !pending_task);
    CHECK(!tx_initialized && host_queue.count==0);
    completion_event=(struct ble_npl_event){complete_stop,true,false,NULL};
    pending_listener=NULL;hold_completion=completion_ready=inline_completion=false;
    completion_status=0;completion_entered=completion_release=NULL;
    ble_ota_enabled=ble_ota_host_synced=ble_ota_port_stopped=ble_ota_host_running=false;
    ble_ota_host_deinitialized=ble_ota_controller_disabled=false;
    ble_ota_recovering=ble_ota_recovery_cleared=false;
    ble_ota_conn_handle=BLE_HS_CONN_HANDLE_NONE;
    aborted=stopped=deinitialized=stop_result=management_cleared=deinit_result=0;
    initialized=created=init_result=count_result=add_result=0;
    task_deleted=sdk_task_deinit=delayed=0;
    host_freed=controller_disabled=controller_freed=0;
    disable_result=controller_deinit_result=0;
    tx_init_result=tx_deinit_result=0;
    create_result=pdPASS;
    callbacks_running=false;
}
void start_ok(void)
{
    CHECK(ble_ota_start(sinks)==ESP_OK);
    CHECK(ble_ota_enabled && port_initialized && callbacks_running && created==1);
    ble_ota_host_synced=true;
    ble_ota_conn_handle=1;ble_ota_xfer_active=true;ble_ota_sink=&ble_ota_sinks[0];
    ble_ota_management=(ble_ota_management_t){.disconnected=management_closed};
}
