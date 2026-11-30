#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tinyrt_transport.h"
unsigned checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x); exit(1); } } while(0)
#include "ble_ota_internal.h"
#include "nimble/nimble_port.h"
#include "esp_timer.h"
#include "fake_ble_host.h"
bool authorized=true,callback_allowed=true;
int requests, notifications, pool_used, mbufs;
unsigned reply_size=248;
int allocation_failures, notify_failure, attempts, fail_at_attempt;
bool timer_context;
uint16_t last_notify_conn;
tinyrt_mgmt_rx_t received;
int completed;
int64_t now;
uint16_t fake_ble_interval, fake_ble_latency;
int64_t esp_timer_get_time(void) { return now; }
int ble_gap_conn_find(uint16_t conn,struct ble_gap_conn_desc *out)
{
    if(conn!=ble_ota_conn_handle)return BLE_HS_ENOTCONN;
    memset(out,0,sizeof(*out));out->peer_id_addr=ble_ota_owner;
    out->conn_itvl=fake_ble_interval;out->conn_latency=fake_ble_latency;
    out->sec_state.encrypted=out->sec_state.authenticated=out->sec_state.bonded=authorized;
    out->sec_state.key_size=16;return 0;
}
struct os_mbuf *ble_hs_mbuf_from_flat(const void *p,uint16_t n)
{
    CHECK(!timer_context);
    if(allocation_failures) { allocation_failures--;return NULL; }
    if(pool_used==24) return NULL;
    struct os_mbuf *m=malloc(sizeof(*m)); CHECK(m && n<=20);
    memcpy(m->data,p,n);m->size=n;mbufs++;return m;
}
int ble_hs_mbuf_to_flat(struct os_mbuf *m,void *p,uint16_t cap,uint16_t *len)
{ if(m->size>cap)return 1; memcpy(p,m->data,m->size);*len=m->size;return 0; }
int ble_gatts_notify_custom(uint16_t conn,uint16_t value,struct os_mbuf *m)
{
#ifdef FAKE_BLE_ACC_SCENE
    if (value == 30) {
        CHECK(conn == ble_ota_conn_handle && m->size == 16 && m->data[0] == 0xa5);
        notifications++;mbufs--;free(m);return 0;
    }
#endif
#ifdef FAKE_BLE_THROUGHPUT_SCENE
    if (value == 0) {
        CHECK(!timer_context && conn==ble_ota_conn_handle && m->size==8);
        mbufs--;free(m);return 0;
    }
#endif
    CHECK(!timer_context && conn==ble_ota_conn_handle && value==21);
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
uint16_t request(void *ctx,uint8_t opcode,const uint8_t *in,uint16_t size,uint8_t *reply,uint16_t *out)
{
    (void)ctx;(void)in;CHECK(opcode==TINYRT_OP_APP_INFO && size==0 && *out>=reply_size);
    for(unsigned i=0;i<reply_size;i++)reply[i]=(uint8_t)i;
    *out=(uint16_t)reply_size;requests++;return 0;
}
struct ble_npl_eventq queue;
struct ble_npl_event *queued_event;
struct test_timer { esp_timer_create_args_t args;bool live,active,joined;int64_t due; };
struct test_timer timer;
int timer_create_result,timer_join_result,timer_delete_result,timer_start_result;
bool callback_in_flight;
int events_live,timers_live;
struct ble_npl_eventq *nimble_port_get_dflt_eventq(void) { return &queue; }
void ble_npl_event_init(struct ble_npl_event *e,void (*fn)(struct ble_npl_event *),void *arg)
{ CHECK(!e->ready && !arg);e->ready=true;e->queued=false;e->fn=fn;events_live++; }
void ble_npl_eventq_put(struct ble_npl_eventq *q,struct ble_npl_event *e)
{ CHECK(q==&queue && e->ready);e->queued=true;queued_event=e; }
void ble_npl_eventq_remove(struct ble_npl_eventq *q,struct ble_npl_event *e)
{ CHECK(q==&queue && !callback_in_flight && !timer.active);e->queued=false;queued_event=NULL; }
void ble_npl_event_deinit(struct ble_npl_event *e)
{ CHECK(e->ready && !e->queued && !timer.live);e->ready=false;events_live--; }
esp_err_t esp_timer_create(const esp_timer_create_args_t *a,esp_timer_handle_t *out)
{
    CHECK(!timer.live && events_live==1 && a->dispatch_method==ESP_TIMER_TASK);
    if(timer_create_result)return timer_create_result;
    timer=(struct test_timer){0};timer.args=*a;timer.live=true;*out=(esp_timer_handle_t)&timer;timers_live++;return 0;
}
esp_err_t esp_timer_stop(esp_timer_handle_t t)
{ CHECK(t==(esp_timer_handle_t)&timer && ((struct test_timer *)t)->live);((struct test_timer *)t)->active=false;return 0; }
esp_err_t esp_timer_start_once(esp_timer_handle_t t,uint64_t delay)
{
    CHECK(t==(esp_timer_handle_t)&timer && ((struct test_timer *)t)->live && !((struct test_timer *)t)->active && delay>0 && delay<=10000);
    if(timer_start_result)return timer_start_result;
    ((struct test_timer *)t)->active=true;((struct test_timer *)t)->joined=false;((struct test_timer *)t)->due=now+(int64_t)delay;return 0;
}
void fire_timer(void)
{
    CHECK(timer.live);timer.active=false;timer_context=true;
    timer.args.callback(timer.args.arg);timer_context=false;
}
esp_err_t esp_timer_stop_blocking(esp_timer_handle_t t,uint32_t ticks)
{
    CHECK(t==(esp_timer_handle_t)&timer && ((struct test_timer *)t)->live && ticks==UINT32_MAX && !timer_context);
    if(timer_join_result)return timer_join_result;
    ((struct test_timer *)t)->active=false;
    if(callback_in_flight) { fire_timer();callback_in_flight=false; }
    ((struct test_timer *)t)->joined=true;return 0;
}
esp_err_t esp_timer_delete(esp_timer_handle_t t)
{
    CHECK(t==(esp_timer_handle_t)&timer && ((struct test_timer *)t)->live && ((struct test_timer *)t)->joined && !callback_in_flight);
    if(timer_delete_result)return timer_delete_result;
    ((struct test_timer *)t)->live=false;timers_live--;return 0;
}
