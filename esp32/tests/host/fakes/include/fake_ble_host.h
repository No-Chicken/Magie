#pragma once
#include "host/ble_hs.h"
extern const struct ble_gatt_svc_def *fake_ble_services;
extern uint16_t fake_att_mtu;
extern ble_gap_event_fn *fake_ble_gap_callback;
extern void *fake_ble_gap_arg;
void fake_ble_host_reset(void);
int fake_ble_gatt_write(unsigned,uint16_t,const uint8_t *,uint16_t);

extern int fake_ble_conn_find_calls,fake_ble_terminations;
extern bool fake_ble_stored_bond;
extern int fake_ble_store_error,fake_ble_store_reads;
int fake_ble_gatt_access(unsigned,uint16_t,struct ble_gatt_access_ctxt *);
