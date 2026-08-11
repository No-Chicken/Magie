#include <assert.h>
#include <pthread.h>
#include <stdio.h>

#include "wallpaper_ble_notify_guard.h"

typedef struct {
    wallpaper_ble_notify_guard_t *guard;
    _Atomic bool start;
    bool result;
} idle_seal_race_t;

typedef struct {
    int stop_results[2];
    int deinit_results[2];
    size_t stop_count;
    size_t deinit_count;
    bool callback_tombstone_live;
    bool queue_live;
    bool mutex_live;
} host_deinit_fake_t;

static int fake_host_stop(void *ctx)
{
    host_deinit_fake_t *fake = ctx;
    return fake->stop_results[fake->stop_count++];
}

static int fake_host_deinit(void *ctx)
{
    host_deinit_fake_t *fake = ctx;
    return fake->deinit_results[fake->deinit_count++];
}

static int attempt_host_deinit_cleanup(
    bool *host_stopped, host_deinit_fake_t *fake)
{
    const int result = wallpaper_ble_host_deinit_attempt(
        host_stopped, fake_host_stop, fake_host_deinit, fake);
    if (result == 0) {
        fake->callback_tombstone_live = false;
        fake->queue_live = false;
        fake->mutex_live = false;
    }
    return result;
}

static void *run_idle_seal(void *arg)
{
    idle_seal_race_t *race = arg;
    while (!atomic_load_explicit(
        &race->start, memory_order_acquire)) {
    }
    race->result = wallpaper_ble_notify_guard_try_seal_idle(
        race->guard);
    return NULL;
}

static void *run_publish_acquire(void *arg)
{
    idle_seal_race_t *race = arg;
    while (!atomic_load_explicit(
        &race->start, memory_order_acquire)) {
    }
    race->result = wallpaper_ble_notify_guard_acquire(
        race->guard);
    return NULL;
}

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

static void test_idle_seal_rejects_an_existing_publisher(void)
{
    wallpaper_ble_notify_guard_t guard;
    wallpaper_ble_notify_guard_init(&guard);
    assert(wallpaper_ble_notify_guard_open(&guard));
    assert(wallpaper_ble_notify_guard_acquire(&guard));

    idle_seal_race_t seal = {.guard = &guard};
    pthread_t thread;
    assert(pthread_create(&thread, NULL, run_idle_seal, &seal) == 0);
    atomic_store_explicit(&seal.start, true, memory_order_release);
    assert(pthread_join(thread, NULL) == 0);
    assert(!seal.result);
    assert(!wallpaper_ble_notify_guard_release(&guard));
    assert(wallpaper_ble_notify_guard_try_seal_idle(&guard));
}

static void test_idle_seal_is_exclusive_with_new_publishers(void)
{
    for (size_t iteration = 0U; iteration < 256U; ++iteration) {
        wallpaper_ble_notify_guard_t guard;
        wallpaper_ble_notify_guard_init(&guard);
        assert(wallpaper_ble_notify_guard_open(&guard));
        idle_seal_race_t seal = {.guard = &guard};
        idle_seal_race_t publish = {.guard = &guard};
        pthread_t seal_thread;
        pthread_t publish_thread;
        assert(pthread_create(
                   &seal_thread, NULL, run_idle_seal, &seal) == 0);
        assert(pthread_create(
                   &publish_thread, NULL, run_publish_acquire,
                   &publish) == 0);
        atomic_store_explicit(
            &seal.start, true, memory_order_release);
        atomic_store_explicit(
            &publish.start, true, memory_order_release);
        assert(pthread_join(seal_thread, NULL) == 0);
        assert(pthread_join(publish_thread, NULL) == 0);
        assert(seal.result != publish.result);
        if (publish.result) {
            assert(!wallpaper_ble_notify_guard_try_seal_idle(&guard));
            assert(!wallpaper_ble_notify_guard_release(&guard));
            assert(wallpaper_ble_notify_guard_try_seal_idle(&guard));
        } else {
            assert(!wallpaper_ble_notify_guard_acquire(&guard));
        }
    }
}

static void test_idle_seal_is_idempotent_and_reopen_starts_new_session(void)
{
    wallpaper_ble_notify_guard_t guard;
    wallpaper_ble_notify_guard_init(&guard);
    assert(wallpaper_ble_notify_guard_open(&guard));
    assert(wallpaper_ble_notify_guard_try_seal_idle(&guard));
    assert(wallpaper_ble_notify_guard_try_seal_idle(&guard));
    assert(!wallpaper_ble_notify_guard_acquire(&guard));

    assert(wallpaper_ble_notify_guard_open(&guard));
    assert(wallpaper_ble_notify_guard_acquire(&guard));
    assert(!wallpaper_ble_notify_guard_try_seal_idle(&guard));
    assert(!wallpaper_ble_notify_guard_release(&guard));
}

static void test_host_stop_failure_retains_resources_and_retries_stop(void)
{
    bool host_stopped = false;
    host_deinit_fake_t fake = {
        .stop_results = {-7, 0},
        .deinit_results = {0, 0},
        .callback_tombstone_live = true,
        .queue_live = true,
        .mutex_live = true,
    };
    assert(attempt_host_deinit_cleanup(&host_stopped, &fake) == -7);
    assert(!host_stopped);
    assert(fake.stop_count == 1U);
    assert(fake.deinit_count == 0U);
    assert(fake.callback_tombstone_live);
    assert(fake.queue_live);
    assert(fake.mutex_live);

    assert(attempt_host_deinit_cleanup(&host_stopped, &fake) == 0);
    assert(host_stopped);
    assert(fake.stop_count == 2U);
    assert(fake.deinit_count == 1U);
    assert(!fake.callback_tombstone_live);
    assert(!fake.queue_live);
    assert(!fake.mutex_live);
}

static void test_host_deinit_failure_retries_without_stopping_twice(void)
{
    bool host_stopped = false;
    host_deinit_fake_t fake = {
        .stop_results = {0, 0},
        .deinit_results = {-9, 0},
        .callback_tombstone_live = true,
        .queue_live = true,
        .mutex_live = true,
    };
    assert(attempt_host_deinit_cleanup(&host_stopped, &fake) == -9);
    assert(host_stopped);
    assert(fake.stop_count == 1U);
    assert(fake.deinit_count == 1U);
    assert(fake.callback_tombstone_live);
    assert(fake.queue_live);
    assert(fake.mutex_live);

    assert(attempt_host_deinit_cleanup(&host_stopped, &fake) == 0);
    assert(fake.stop_count == 1U);
    assert(fake.deinit_count == 2U);
    assert(!fake.callback_tombstone_live);
    assert(!fake.queue_live);
    assert(!fake.mutex_live);
}

int main(void)
{
    test_publish_before_disconnect_defers_restart();
    test_disconnect_before_publish_restarts_then_reopens();
    test_only_last_concurrent_release_restarts();
    test_close_suppresses_pending_restart();
    test_close_waits_for_failed_publish_release();
    test_idle_seal_rejects_an_existing_publisher();
    test_idle_seal_is_exclusive_with_new_publishers();
    test_idle_seal_is_idempotent_and_reopen_starts_new_session();
    test_host_stop_failure_retains_resources_and_retries_stop();
    test_host_deinit_failure_retries_without_stopping_twice();
    puts("WALLPAPER_BLE_NOTIFY_GUARD_OK orderings=2 concurrent=2 close=suppress idle-seal=exclusive host-deinit=retryable");
    return 0;
}
