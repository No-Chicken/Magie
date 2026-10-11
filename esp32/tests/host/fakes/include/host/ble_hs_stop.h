#pragma once
struct ble_hs_stop_listener { void (*fn)(int,void *);void *arg; };
int ble_hs_stop(struct ble_hs_stop_listener *,void (*)(int,void *),void *);
