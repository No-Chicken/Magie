#pragma once
#include "ble_ota_internal.h"
#include "fake_ble_host.h"
#include "nimble/nimble_port.h"
#include "esp_timer.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern unsigned checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x); exit(1); } } while(0)
extern bool authorized,callback_allowed;
extern int requests,notifications,pool_used,mbufs;
extern unsigned reply_size;
extern int allocation_failures,notify_failure,attempts,fail_at_attempt;
extern bool timer_context,callback_in_flight;
extern uint16_t last_notify_conn;
extern tinyrt_mgmt_rx_t received;
extern int completed;
extern int64_t now;
extern struct ble_npl_event *queued_event;
struct test_timer { esp_timer_create_args_t args;bool live,active,joined;int64_t due; };
extern struct test_timer timer;
extern int timer_create_result,timer_join_result,timer_delete_result,timer_start_result;
extern int events_live,timers_live;
uint16_t request(void *,uint8_t,const uint8_t *,uint16_t,uint8_t *,uint16_t *);
void fire_timer(void);
