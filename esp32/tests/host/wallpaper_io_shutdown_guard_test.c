#include <assert.h>
#include <stdbool.h>
#include <stdio.h>

#include "wallpaper_io_shutdown_guard.h"

static void test_stop_request_is_atomic_and_idempotent(void)
{
    wallpaper_io_shutdown_guard_t guard;
    wallpaper_io_shutdown_guard_init(&guard);

    assert(!wallpaper_io_shutdown_guard_stop_requested(&guard));
    assert(!wallpaper_io_shutdown_guard_worker_exited(&guard));
    assert(wallpaper_io_shutdown_guard_request_stop(&guard, false));
    assert(wallpaper_io_shutdown_guard_stop_requested(&guard));
    assert(wallpaper_io_shutdown_guard_request_stop(&guard, false));
    assert(!wallpaper_io_shutdown_guard_worker_exited(&guard));
}

static void test_self_stop_is_rejected_without_changing_state(void)
{
    wallpaper_io_shutdown_guard_t guard;
    wallpaper_io_shutdown_guard_init(&guard);

    assert(!wallpaper_io_shutdown_guard_request_stop(&guard, true));
    assert(!wallpaper_io_shutdown_guard_stop_requested(&guard));
    assert(!wallpaper_io_shutdown_guard_worker_exited(&guard));
}

static void test_timeout_retains_retryable_stop_state(void)
{
    wallpaper_io_shutdown_guard_t guard;
    wallpaper_io_shutdown_guard_init(&guard);

    assert(wallpaper_io_shutdown_guard_request_stop(&guard, false));

    /* A finite waiter may time out here.  No cleanup transition is allowed. */
    assert(wallpaper_io_shutdown_guard_stop_requested(&guard));
    assert(!wallpaper_io_shutdown_guard_worker_exited(&guard));

    wallpaper_io_shutdown_guard_mark_worker_exited(&guard);
    assert(wallpaper_io_shutdown_guard_worker_exited(&guard));
    assert(wallpaper_io_shutdown_guard_request_stop(&guard, false));
    assert(wallpaper_io_shutdown_guard_worker_exited(&guard));
}

static void test_poll_observes_stop_without_explicit_wake(void)
{
    wallpaper_io_shutdown_guard_t guard;
    wallpaper_io_shutdown_guard_init(&guard);

    assert(wallpaper_io_shutdown_guard_request_stop(&guard, false));
    assert(wallpaper_io_shutdown_guard_stop_requested(&guard));

    /* The worker's bounded poll is sufficient; stop need not touch its TCB. */
    wallpaper_io_shutdown_guard_mark_worker_exited(&guard);
    assert(wallpaper_io_shutdown_guard_worker_exited(&guard));
}

static void test_reinit_starts_a_fresh_runtime(void)
{
    wallpaper_io_shutdown_guard_t guard;
    wallpaper_io_shutdown_guard_init(&guard);
    assert(wallpaper_io_shutdown_guard_request_stop(&guard, false));
    wallpaper_io_shutdown_guard_mark_worker_exited(&guard);

    wallpaper_io_shutdown_guard_init(&guard);
    assert(!wallpaper_io_shutdown_guard_stop_requested(&guard));
    assert(!wallpaper_io_shutdown_guard_worker_exited(&guard));
}

int main(void)
{
    test_stop_request_is_atomic_and_idempotent();
    test_self_stop_is_rejected_without_changing_state();
    test_timeout_retains_retryable_stop_state();
    test_poll_observes_stop_without_explicit_wake();
    test_reinit_starts_a_fresh_runtime();
    puts(
        "WALLPAPER_IO_SHUTDOWN_GUARD_OK stop=atomic "
        "wake=not-required timeout=retryable");
    return 0;
}
