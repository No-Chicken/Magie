#pragma once

#include <stdbool.h>
#include <stdatomic.h>
#include <stdint.h>

typedef struct {
    /*
     * The low bits are the active publisher count. The high bits encode
     * OPEN, CLOSING, DRAINING, or CLOSED so admission and disconnect are one
     * atomic decision.
     */
    _Atomic uint32_t notify_in_flight;
    _Atomic bool restart_pending;
} wallpaper_ble_notify_guard_t;

void wallpaper_ble_notify_guard_init(
    wallpaper_ble_notify_guard_t *guard);
bool wallpaper_ble_notify_guard_open(
    wallpaper_ble_notify_guard_t *guard);
bool wallpaper_ble_notify_guard_acquire(
    wallpaper_ble_notify_guard_t *guard);
bool wallpaper_ble_notify_guard_disconnect_begin(
    wallpaper_ble_notify_guard_t *guard);
bool wallpaper_ble_notify_guard_disconnect_finish(
    wallpaper_ble_notify_guard_t *guard);
bool wallpaper_ble_notify_guard_release(
    wallpaper_ble_notify_guard_t *guard);
void wallpaper_ble_notify_guard_close(
    wallpaper_ble_notify_guard_t *guard);
uint32_t wallpaper_ble_notify_guard_in_flight(
    const wallpaper_ble_notify_guard_t *guard);
