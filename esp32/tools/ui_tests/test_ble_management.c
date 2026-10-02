#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tinyrt_transport.h"
static unsigned checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x); exit(1); } } while(0)
#define BLE_HS_ENOMEM 6
#define BLE_HS_EAGAIN 1
#define BLE_HS_EBUSY 15
#define BLE_HS_ENOTCONN 7
#define BLE_HS_CONN_HANDLE_NONE 0xffff
#define BLE_ATT_ERR_UNLIKELY 14
#define BLE_ATT_ERR_INSUFFICIENT_AUTHEN 5
#define BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN 13
#define BLE_ATT_ERR_INSUFFICIENT_RES 17
#define BLE_GATT_ACCESS_OP_WRITE_CHR 1
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_TIMEOUT 0x107
#define ESP_FAIL -1
#define ESP_TIMER_TASK 0
#define portMAX_DELAY UINT32_MAX
static int s_security_lock;
#define portENTER_CRITICAL(p) ((void)(p))
#define portEXIT_CRITICAL(p) ((void)(p))
static struct { bool connected, authenticated, passkey_visible; } s_security;
static uint16_t s_conn_handle=3,s_mgmt_val_handle=21;
static bool s_xfer_active, authorized=true, s_enabled=true, callback_allowed=true;
static int requests, notifications, pool_used, mbufs;
static unsigned reply_size=248;
static int allocation_failures, notify_failure, attempts, fail_at_attempt;
static bool timer_context;
static uint16_t last_notify_conn;
static tinyrt_mgmt_rx_t received;
static int completed;
static int64_t now;
static tinyrt_mgmt_rx_t s_mgmt_rx;
static int64_t s_mgmt_started_us;
struct os_mbuf { uint8_t data[20]; uint16_t size; };
struct ble_gatt_access_ctxt { uint8_t op; struct os_mbuf *om; };
static int64_t esp_timer_get_time(void) { return now; }
static bool authenticated(uint16_t conn) { return authorized && conn==s_conn_handle; }
static bool callback_enter(void) { return callback_allowed; }
static void callback_leave(void) { }
static bool ble_management_allowed(bool active,uint8_t op) { (void)op; return !active; }
static struct os_mbuf *ble_hs_mbuf_from_flat(const void *p,uint16_t n)
{
    CHECK(!timer_context);
    if(allocation_failures) { allocation_failures--;return NULL; }
    if(pool_used==24) return NULL;
    struct os_mbuf *m=malloc(sizeof(*m)); CHECK(m && n<=20);
    memcpy(m->data,p,n);m->size=n;mbufs++;return m;
}
static int ble_hs_mbuf_to_flat(struct os_mbuf *m,void *p,uint16_t cap,uint16_t *len)
{ if(m->size>cap)return 1; memcpy(p,m->data,m->size);*len=m->size;return 0; }
static int ble_gatts_notify_custom(uint16_t conn,uint16_t value,struct os_mbuf *m)
{
    CHECK(!timer_context && conn==s_conn_handle && value==21);
    attempts++;last_notify_conn=conn;
    int rc=notify_failure;notify_failure=0;
    if(attempts==fail_at_attempt)rc=BLE_HS_ENOMEM;
    if(!rc) {
        int fed=tinyrt_mgmt_feed(&received,m->data,m->size);
        CHECK(fed>=0);if(fed==0)completed++;
        notifications++;pool_used++;
    }
    mbufs--;free(m);return rc;
}
static uint16_t request(void *ctx,uint8_t opcode,const uint8_t *in,uint16_t size,uint8_t *reply,uint16_t *out)
{
    (void)ctx;(void)in;CHECK(opcode==TINYRT_OP_APP_INFO && size==0 && *out>=reply_size);
    for(unsigned i=0;i<reply_size;i++)reply[i]=(uint8_t)i;
    *out=(uint16_t)reply_size;requests++;return 0;
}
static struct {
    void *ctx;
    uint16_t (*request)(void *,uint8_t,const uint8_t *,uint16_t,uint8_t *,uint16_t *);
    void (*disconnected)(void *);
} s_management={NULL,request,NULL};
struct ble_npl_event { void (*fn)(struct ble_npl_event *);bool ready,queued; };
struct ble_npl_eventq { int unused; };
static struct ble_npl_eventq queue;
static struct ble_npl_event *queued_event;
typedef struct { void (*callback)(void *);void *arg;int dispatch_method;const char *name; } esp_timer_create_args_t;
struct test_timer { esp_timer_create_args_t args;bool live,active,joined;int64_t due; };
typedef struct test_timer *esp_timer_handle_t;
static struct test_timer timer;
static int timer_create_result,timer_join_result,timer_delete_result,timer_start_result;
static bool callback_in_flight;
static int events_live,timers_live;
static struct ble_npl_eventq *nimble_port_get_dflt_eventq(void) { return &queue; }
static void ble_npl_event_init(struct ble_npl_event *e,void (*fn)(struct ble_npl_event *),void *arg)
{ CHECK(!e->ready && !arg);e->ready=true;e->queued=false;e->fn=fn;events_live++; }
static void ble_npl_eventq_put(struct ble_npl_eventq *q,struct ble_npl_event *e)
{ CHECK(q==&queue && e->ready);e->queued=true;queued_event=e; }
static void ble_npl_eventq_remove(struct ble_npl_eventq *q,struct ble_npl_event *e)
{ CHECK(q==&queue && !callback_in_flight && !timer.active);e->queued=false;queued_event=NULL; }
static void ble_npl_event_deinit(struct ble_npl_event *e)
{ CHECK(e->ready && !e->queued && !timer.live);e->ready=false;events_live--; }
static esp_err_t esp_timer_create(const esp_timer_create_args_t *a,esp_timer_handle_t *out)
{
    CHECK(!timer.live && events_live==1 && a->dispatch_method==ESP_TIMER_TASK);
    if(timer_create_result)return timer_create_result;
    timer=(struct test_timer){0};timer.args=*a;timer.live=true;*out=&timer;timers_live++;return 0;
}
static esp_err_t esp_timer_stop(esp_timer_handle_t t)
{ CHECK(t==&timer && t->live);t->active=false;return 0; }
static esp_err_t esp_timer_start_once(esp_timer_handle_t t,uint64_t delay)
{
    CHECK(t==&timer && t->live && !t->active && delay>0 && delay<=10000);
    if(timer_start_result)return timer_start_result;
    t->active=true;t->joined=false;t->due=now+(int64_t)delay;return 0;
}
static void fire_timer(void)
{
    CHECK(timer.live);timer.active=false;timer_context=true;
    timer.args.callback(timer.args.arg);timer_context=false;
}
static esp_err_t esp_timer_stop_blocking(esp_timer_handle_t t,uint32_t ticks)
{
    CHECK(t==&timer && t->live && ticks==UINT32_MAX && !timer_context);
    if(timer_join_result)return timer_join_result;
    t->active=false;
    if(callback_in_flight) { fire_timer();callback_in_flight=false; }
    t->joined=true;return 0;
}
static esp_err_t esp_timer_delete(esp_timer_handle_t t)
{
    CHECK(t==&timer && t->live && t->joined && !callback_in_flight);
    if(timer_delete_result)return timer_delete_result;
    t->live=false;timers_live--;return 0;
}
static void management_tx_reset(void);
#include "ble_management_under_test.h"
static int send_request(void)
{
    struct os_mbuf m={{0xa7,1,TINYRT_OP_APP_INFO,0,1,0,0,0,0,0},10};
    struct ble_gatt_access_ctxt ctx={BLE_GATT_ACCESS_OP_WRITE_CHR,&m};
    return management_access_inner(s_conn_handle,21,&ctx,NULL);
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
    now=0;reply_size=248;authorized=s_enabled=callback_allowed=true;
    allocation_failures=notify_failure=fail_at_attempt=0;
    timer_create_result=timer_join_result=timer_delete_result=timer_start_result=0;
    s_conn_handle=3;callback_in_flight=false;
    tinyrt_mgmt_reset(&received);tinyrt_mgmt_reset(&s_mgmt_rx);
    CHECK(management_tx_init()==ESP_OK);
}
static void finish_case(void)
{
    CHECK(management_tx_deinit()==ESP_OK);
    CHECK(!timer.live && !queued_event && !s_mgmt_tx.active && events_live==0 && timers_live==0);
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
        for(unsigned i=0;s_mgmt_tx.active;i++) { CHECK(i<30);tick(); }
        CHECK(completed==1 && received.total==size+2 && received.payload[0]==0 && received.payload[1]==0);
        for(unsigned i=0;i<size;i++)CHECK(received.payload[i+2]==(uint8_t)i);
        CHECK(notifications==(int)((size+11)/10) && attempts==notifications);
        finish_case();
    }
    puts("PASS 250/256-byte replies drain in batches, authenticate before busy, and cannot be overwritten");
    begin_case();CHECK(send_request()==0);allocation_failures=1;tick();
    CHECK(s_mgmt_tx.offset==0 && notifications==0 && timer.active);
    for(int i=0;i<3;i++) {
        notify_failure=i==0?BLE_HS_ENOMEM:i==1?BLE_HS_EAGAIN:BLE_HS_EBUSY;
        tick();CHECK(s_mgmt_tx.offset==0 && notifications==0 && mbufs==0);
    }
    while(s_mgmt_tx.active)tick();
    CHECK(completed==1 && received.total==250);finish_case();
    begin_case();CHECK(send_request()==0);fail_at_attempt=2;tick();
    CHECK(s_mgmt_tx.offset==10 && notifications==1 && timer.active);
    while(s_mgmt_tx.active)tick();
    CHECK(completed==1 && received.total==250 && notifications==25);
    for(unsigned i=0;i<248;i++)CHECK(received.payload[i+2]==(uint8_t)i);
    finish_case();
    puts("PASS allocation and consumed-mbuf transient failures retry the same fragment");
    begin_case();CHECK(send_request()==0);allocation_failures=1000;
    int64_t deadline=s_mgmt_tx.deadline_us;
    for(unsigned i=0;s_mgmt_tx.active;i++) {
        CHECK(i<501);CHECK(s_mgmt_tx.deadline_us==deadline);
        if(i%50==0)CHECK(send_request()==BLE_ATT_ERR_INSUFFICIENT_RES && requests==1);
        tick();
    }
    CHECK(now==5000000 && !timer.active && notifications==0);
    allocation_failures=0;CHECK(send_request()==0 && requests==2);finish_case();
    puts("PASS retry deadline is absolute and releases the pending request");
    begin_case();CHECK(send_request()==0);tick();CHECK(notifications==2);
    fire_timer(); /* Already queued before disconnect. */
    management_disconnect();s_conn_handle=7;tinyrt_mgmt_reset(&received);
    CHECK(!s_mgmt_tx.active && send_request()==0);
    int old_count=notifications;run_event();CHECK(notifications==old_count);
    while(s_mgmt_tx.active)tick();
    CHECK(last_notify_conn==7 && completed==1 && received.total==250);finish_case();
    puts("PASS disconnect drops the old reply and a stale event cannot send into a new session");
    begin_case();CHECK(send_request()==0);authorized=false;tick();
    CHECK(!s_mgmt_tx.active && notifications==0);finish_case();
    begin_case();CHECK(send_request()==0);notify_failure=BLE_HS_ENOTCONN;tick();
    CHECK(!s_mgmt_tx.active && notifications==0 && mbufs==0);finish_case();
    begin_case();CHECK(send_request()==0);callback_allowed=false;tick();
    CHECK(!s_mgmt_tx.active && notifications==0);finish_case();
    begin_case();timer_start_result=ESP_FAIL;
    CHECK(send_request()==BLE_ATT_ERR_INSUFFICIENT_RES && !s_mgmt_tx.active);finish_case();
    begin_case();CHECK(send_request()==0);callback_in_flight=true;timer_join_result=ESP_ERR_TIMEOUT;
    CHECK(management_tx_deinit()==ESP_ERR_TIMEOUT && events_live==1 && timers_live==1);
    timer_join_result=0;timer_delete_result=ESP_FAIL;
    CHECK(management_tx_deinit()==ESP_FAIL && events_live==1 && timers_live==1 && !callback_in_flight);
    timer_delete_result=0;finish_case();
    CHECK(notifications==0);
    puts("PASS timer join precedes queued event cleanup; failures retain retryable ownership");
    timer_create_result=ESP_ERR_NO_MEM;
    CHECK(management_tx_init()==ESP_ERR_NO_MEM && events_live==0 && timers_live==0);
    CHECK(management_tx_deinit()==ESP_OK);
    printf("BLE_MANAGEMENT %u checks PASS\n",checks);return 0;
}
