#pragma once
#include "ble_ota_internal.h"
#include "host/ble_hs_stop.h"
#include "nimble/nimble_port.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "svc_ota.h"
#include <threads.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern unsigned checks;
extern mtx_t checks_lock,task_state_lock,queue_lock;
extern cnd_t queue_condition;
void count_check(void);
#define CHECK(expr) do { count_check(); if (!(expr)) { fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#expr);exit(1); } } while(0)
struct test_gate;
struct test_gate *gate_create(void);
void gate_signal(struct test_gate *);
bool gate_wait(struct test_gate *,unsigned);
void gate_destroy(struct test_gate *);
extern struct test_gate *suspend_entered,*suspend_release,*completion_entered,*completion_release;
extern bool callbacks_running,port_initialized,tx_initialized,dynamic_heap_exhausted;
extern bool hold_completion,completion_ready,inline_completion;
extern int completion_status;
extern size_t internal_free,internal_largest;
extern int aborted,stopped,deinitialized,stop_result,management_cleared,deinit_result;
extern int init_result,count_result,add_result,created,create_result,initialized;
extern int task_deleted,sdk_task_deinit,delayed;
extern int disable_result,controller_deinit_result,host_freed,controller_disabled,controller_freed;
extern int tx_init_result,tx_deinit_result;
extern void (*pending_task)(void *);
extern struct ble_npl_eventq host_queue;
extern struct ble_npl_event completion_event;
extern const ble_ota_sink_t sink;
extern const ble_ota_sink_t *const sinks[BLE_OTA_TARGET_COUNT];
bool task_is_suspended(void);
void reset(void);
void start_ok(void);
