#pragma once
#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>
#define BLE_NPL_TIME_FOREVER UINT32_MAX
#define NIMBLE_HS_STACK_SIZE 12288
#define NIMBLE_CORE 0
struct ble_npl_event {void (*fn)(struct ble_npl_event *);bool ready,queued;void *arg;};
struct ble_npl_eventq {struct ble_npl_event *items[16];unsigned count;};
struct ble_npl_eventq *nimble_port_get_dflt_eventq(void);
void ble_npl_event_init(struct ble_npl_event *,void (*)(struct ble_npl_event *),void *);
void ble_npl_event_deinit(struct ble_npl_event *);
void ble_npl_eventq_put(struct ble_npl_eventq *,struct ble_npl_event *);
void ble_npl_eventq_remove(struct ble_npl_eventq *,struct ble_npl_event *);
struct ble_npl_event *ble_npl_eventq_get(struct ble_npl_eventq *,uint32_t);
void ble_npl_event_run(struct ble_npl_event *);
esp_err_t nimble_port_init(void);
esp_err_t nimble_port_deinit(void);
esp_err_t esp_nimble_deinit(void);

static inline uint32_t ble_npl_time_ms_to_ticks32(uint32_t ms) { return ms; }
