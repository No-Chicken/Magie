#include <assert.h>
#include <stdbool.h>
#include <stdio.h>

#include "wallpaper_io_reset_guard.h"

static void test_timeout_before_worker_cancels_and_repeats(void)
{
    wallpaper_io_reset_guard_t guard;
    wallpaper_io_reset_guard_init(&guard);

    assert(wallpaper_io_reset_guard_request(&guard));
    assert(wallpaper_io_reset_guard_state(&guard) ==
           WALLPAPER_IO_RESET_QUEUED);
    assert(wallpaper_io_reset_guard_cancel_queued(&guard));
    assert(wallpaper_io_reset_guard_state(&guard) ==
           WALLPAPER_IO_RESET_IDLE);

    assert(wallpaper_io_reset_guard_request(&guard));
    assert(wallpaper_io_reset_guard_worker_begin(&guard));
    assert(wallpaper_io_reset_guard_worker_complete(&guard, true));
    bool result = false;
    assert(wallpaper_io_reset_guard_take_completed(&guard, &result));
    assert(result);
    assert(wallpaper_io_reset_guard_state(&guard) ==
           WALLPAPER_IO_RESET_IDLE);
}

static void test_timeout_during_worker_waits_for_completion(void)
{
    wallpaper_io_reset_guard_t guard;
    wallpaper_io_reset_guard_init(&guard);

    assert(wallpaper_io_reset_guard_request(&guard));
    assert(wallpaper_io_reset_guard_worker_begin(&guard));
    assert(!wallpaper_io_reset_guard_cancel_queued(&guard));
    assert(!wallpaper_io_reset_guard_request(&guard));

    assert(wallpaper_io_reset_guard_worker_complete(&guard, false));
    bool result = true;
    assert(wallpaper_io_reset_guard_take_completed(&guard, &result));
    assert(!result);

    assert(wallpaper_io_reset_guard_request(&guard));
    assert(wallpaper_io_reset_guard_cancel_queued(&guard));
}

static void test_stop_observes_each_safe_disposition(void)
{
    wallpaper_io_reset_guard_t guard;
    wallpaper_io_reset_guard_init(&guard);
    assert(wallpaper_io_reset_guard_stop_disposition(&guard) ==
           WALLPAPER_IO_RESET_STOP_NONE);

    assert(wallpaper_io_reset_guard_request(&guard));
    assert(wallpaper_io_reset_guard_stop_disposition(&guard) ==
           WALLPAPER_IO_RESET_STOP_CANCEL_QUEUED);

    assert(wallpaper_io_reset_guard_worker_begin(&guard));
    assert(wallpaper_io_reset_guard_stop_disposition(&guard) ==
           WALLPAPER_IO_RESET_STOP_WAIT_RUNNING);

    assert(wallpaper_io_reset_guard_worker_complete(&guard, true));
    assert(wallpaper_io_reset_guard_stop_disposition(&guard) ==
           WALLPAPER_IO_RESET_STOP_CONSUME_COMPLETED);
}

int main(void)
{
    test_timeout_before_worker_cancels_and_repeats();
    test_timeout_during_worker_waits_for_completion();
    test_stop_observes_each_safe_disposition();
    puts("WALLPAPER_IO_RESET_GUARD_OK timeout=finite stop=safe repeat=1");
    return 0;
}
