#include <assert.h>
#include <stdio.h>

#include "wallpaper_ble_notify_guard.h"

static void test_publish_before_disconnect_defers_restart(void)
{
    wallpaper_ble_notify_guard_t guard;
    wallpaper_ble_notify_guard_init(&guard);
    assert(wallpaper_ble_notify_guard_open(&guard));
    assert(wallpaper_ble_notify_guard_acquire(&guard));

    assert(wallpaper_ble_notify_guard_disconnect_begin(&guard));
    assert(!wallpaper_ble_notify_guard_acquire(&guard));
    assert(!wallpaper_ble_notify_guard_disconnect_finish(&guard));
    assert(wallpaper_ble_notify_guard_in_flight(&guard) == 1U);
    assert(wallpaper_ble_notify_guard_release(&guard));
    assert(wallpaper_ble_notify_guard_in_flight(&guard) == 0U);
}

static void test_disconnect_before_publish_restarts_then_reopens(void)
{
    wallpaper_ble_notify_guard_t guard;
    wallpaper_ble_notify_guard_init(&guard);
    assert(wallpaper_ble_notify_guard_open(&guard));

    assert(wallpaper_ble_notify_guard_disconnect_begin(&guard));
    assert(!wallpaper_ble_notify_guard_acquire(&guard));
    assert(wallpaper_ble_notify_guard_disconnect_finish(&guard));
    assert(wallpaper_ble_notify_guard_open(&guard));
    assert(wallpaper_ble_notify_guard_acquire(&guard));
    assert(!wallpaper_ble_notify_guard_release(&guard));
}

static void test_only_last_concurrent_release_restarts(void)
{
    wallpaper_ble_notify_guard_t guard;
    wallpaper_ble_notify_guard_init(&guard);
    assert(wallpaper_ble_notify_guard_open(&guard));
    assert(wallpaper_ble_notify_guard_acquire(&guard));
    assert(wallpaper_ble_notify_guard_acquire(&guard));

    assert(wallpaper_ble_notify_guard_disconnect_begin(&guard));
    assert(!wallpaper_ble_notify_guard_disconnect_finish(&guard));
    assert(!wallpaper_ble_notify_guard_release(&guard));
    assert(wallpaper_ble_notify_guard_in_flight(&guard) == 1U);
    assert(wallpaper_ble_notify_guard_release(&guard));
}

static void test_close_suppresses_pending_restart(void)
{
    wallpaper_ble_notify_guard_t guard;
    wallpaper_ble_notify_guard_init(&guard);
    assert(wallpaper_ble_notify_guard_open(&guard));
    assert(wallpaper_ble_notify_guard_acquire(&guard));

    assert(wallpaper_ble_notify_guard_disconnect_begin(&guard));
    wallpaper_ble_notify_guard_close(&guard);
    assert(!wallpaper_ble_notify_guard_disconnect_finish(&guard));
    assert(!wallpaper_ble_notify_guard_release(&guard));
    assert(wallpaper_ble_notify_guard_open(&guard));
}

static void test_close_waits_for_failed_publish_release(void)
{
    wallpaper_ble_notify_guard_t guard;
    wallpaper_ble_notify_guard_init(&guard);
    assert(wallpaper_ble_notify_guard_open(&guard));
    assert(wallpaper_ble_notify_guard_acquire(&guard));
    wallpaper_ble_notify_guard_close(&guard);

    assert(!wallpaper_ble_notify_guard_open(&guard));
    assert(!wallpaper_ble_notify_guard_release(&guard));
    assert(wallpaper_ble_notify_guard_open(&guard));
}

int main(void)
{
    test_publish_before_disconnect_defers_restart();
    test_disconnect_before_publish_restarts_then_reopens();
    test_only_last_concurrent_release_restarts();
    test_close_suppresses_pending_restart();
    test_close_waits_for_failed_publish_release();
    puts("WALLPAPER_BLE_NOTIFY_GUARD_OK orderings=2 concurrent=2 close=suppress");
    return 0;
}
