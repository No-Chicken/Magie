#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#include "wallpaper_ble_fence.h"

static void test_handle_reuse_never_reuses_authorization(void)
{
    wallpaper_ble_fence_t fence;
    wallpaper_ble_fence_init(&fence);
    const uint32_t generation =
        wallpaper_ble_fence_begin_session(&fence, UINT64_C(41));
    wallpaper_ble_stamp_t first;
    assert(generation != 0U);
    assert(wallpaper_ble_fence_connect(&fence, generation, 7U, &first));
    assert(first.connection_incarnation != 0U);
    assert(wallpaper_ble_fence_authorize(&fence, first));

    wallpaper_ble_stamp_t reused;
    assert(wallpaper_ble_fence_connect(&fence, generation, 7U, &reused));
    assert(reused.connection_incarnation != first.connection_incarnation);
    assert(!wallpaper_ble_fence_is_authorized(&fence, reused));
    assert(!wallpaper_ble_fence_is_current(&fence, first));
    assert(!wallpaper_ble_fence_authorize(&fence, first));
    assert(!wallpaper_ble_fence_disconnect(&fence, first));
    assert(wallpaper_ble_fence_is_current(&fence, reused));
    assert(wallpaper_ble_fence_authorize(&fence, reused));
    assert(wallpaper_ble_fence_is_authorized(&fence, reused));
}

static void test_wrap_skips_zero(void)
{
    wallpaper_ble_fence_t fence;
    wallpaper_ble_fence_init(&fence);
    atomic_store(&fence.connection_incarnation_counter, UINT64_MAX);
    atomic_store(&fence.transport_generation, UINT32_MAX);
    const uint32_t generation =
        wallpaper_ble_fence_begin_session(&fence, 1U);
    wallpaper_ble_stamp_t stamp;
    assert(generation == 1U);
    assert(wallpaper_ble_fence_connect(&fence, generation, 0U, &stamp));
    assert(stamp.connection_incarnation == 1U);
}

static void test_packed_overflow_rejects_stale_generation(void)
{
    wallpaper_ble_fence_t fence;
    wallpaper_ble_fence_init(&fence);
    const uint32_t old_generation =
        wallpaper_ble_fence_begin_session(&fence, 1U);
    assert(wallpaper_ble_fence_record_overflow(&fence, old_generation));
    assert(wallpaper_ble_fence_take_overflow(&fence, old_generation));
    assert(!wallpaper_ble_fence_take_overflow(&fence, old_generation));

    const uint32_t current_generation =
        wallpaper_ble_fence_begin_session(&fence, 2U);
    assert(!wallpaper_ble_fence_record_overflow(&fence, old_generation));
    assert(wallpaper_ble_fence_record_overflow(&fence, current_generation));
    assert(!wallpaper_ble_fence_take_overflow(&fence, old_generation));
    assert(wallpaper_ble_fence_take_overflow(
        &fence, current_generation));
}

int main(void)
{
    test_handle_reuse_never_reuses_authorization();
    test_wrap_skips_zero();
    test_packed_overflow_rejects_stale_generation();
    puts("WALLPAPER_BLE_FENCE_OK handle_reuse=incarnation overflow=packed-cas");
    return 0;
}
