#pragma once
#include "host_compat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <threads.h>
#include <stdatomic.h>
#include "freertos/FreeRTOS.h"
#include "esp_partition.h"
#include "svc_ota_transport.h"
#include "ble_ota.h"
#define CHECK(e) do { if (!(e)) {fprintf(stderr,"FAIL %d: %s\n",__LINE__,#e); exit(1);} } while (0)
extern _Thread_local unsigned snapshot_depth;
extern SemaphoreHandle_t snapshot_lock;
extern const esp_partition_t running,target;
extern int begin_count,write_count,end_count,boot_count,abort_count;
extern esp_err_t begin_error,write_error,end_error,boot_error,stop_error;
extern bool ble_enabled,ble_connected;
extern svc_transfer_channel_t preference;
extern uint8_t written[128];
extern unsigned written_length;
extern atomic_bool hold_write,write_entered,release_write;
extern atomic_llong test_clock;
int64_t esp_timer_get_time(void);

extern unsigned fake_ota_handle;
