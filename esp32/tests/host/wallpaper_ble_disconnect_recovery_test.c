#include "wallpaper_ble_disconnect_recovery.h"
#include "wallpaper_ble_notify_guard.h"
#include "wallpaper_ble_transport_readiness.h"

#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>

enum {
    ACK_THREAD_COUNT = 8,
};

typedef enum {
    EVENT_ACKNOWLEDGE,
    EVENT_NOTIFICATION_FINISHED,
} event_kind_t;

typedef struct {
    wallpaper_ble_disconnect_recovery_t *recovery;
    uint32_t generation;
    event_kind_t event;
    atomic_bool *start;
    atomic_uint *accepted_count;
    atomic_uint *completion_count;
} concurrent_event_t;

typedef struct {
    atomic_uint attempts;
    unsigned failures_before_success;
} completion_attempt_t;

typedef struct {
    wallpaper_ble_disconnect_delivery_t *delivery;
    uint32_t generation;
    atomic_bool send_completed;
    atomic_bool allow_producer_mark;
    atomic_bool producer_marked;
} delivery_barrier_t;

typedef struct {
    atomic_uint starts;
    atomic_uint aborts;
} readiness_fixture_t;

typedef struct {
    wallpaper_ble_transport_readiness_t *readiness;
    uint32_t generation;
    bool expect_failed;
    atomic_uint attempts;
} lifecycle_completion_t;

typedef struct {
    wallpaper_ble_stop_quiescence_t *quiescence;
    uint32_t generation;
    atomic_bool entered;
    atomic_bool release;
    wallpaper_ble_stop_connect_entry_t entry;
    atomic_bool exited;
} stop_connect_barrier_t;

typedef struct {
    unsigned calls;
    unsigned failures_before_success;
} stop_advertising_attempt_t;

static bool stop_advertising_attempt(void *ctx)
{
    stop_advertising_attempt_t *attempt = ctx;
    const unsigned call = attempt->calls++;
    return call >= attempt->failures_before_success;
}

static bool complete_attempt(void *ctx, uint32_t generation)
{
    completion_attempt_t *attempt = ctx;
    assert(generation != 0U);
    const unsigned call = atomic_fetch_add_explicit(
        &attempt->attempts, 1U, memory_order_relaxed);
    return call >= attempt->failures_before_success;
}

static bool start_advertising(void *ctx, uint32_t generation)
{
    readiness_fixture_t *fixture = ctx;
    assert(generation != 0U);
    (void)atomic_fetch_add_explicit(
        &fixture->starts, 1U, memory_order_relaxed);
    return true;
}

static void abort_advertising(void *ctx, uint32_t generation)
{
    readiness_fixture_t *fixture = ctx;
    assert(generation != 0U);
    (void)atomic_fetch_add_explicit(
        &fixture->aborts, 1U, memory_order_relaxed);
}

static void before_active_commit(void *ctx, uint32_t generation)
{
    (void)ctx;
    assert(generation != 0U);
}

static bool complete_exact_lifecycle(void *ctx, uint32_t generation)
{
    lifecycle_completion_t *completion = ctx;
    (void)atomic_fetch_add_explicit(
        &completion->attempts, 1U, memory_order_relaxed);
    assert(generation == completion->generation);
    if (completion->expect_failed) {
        assert(wallpaper_ble_transport_readiness_status(
                   completion->readiness, generation) ==
               WALLPAPER_BLE_ADVERTISING_FAILED);
    }
    return true;
}

static void initialize_stop_recovery(
    wallpaper_ble_disconnect_recovery_t *recovery,
    wallpaper_ble_transport_readiness_t *readiness,
    uint32_t generation)
{
    wallpaper_ble_disconnect_recovery_init(recovery);
    wallpaper_ble_transport_readiness_init(readiness);
    assert(wallpaper_ble_transport_readiness_request(
               readiness, generation) ==
           WALLPAPER_BLE_ADVERTISING_DEFERRED);
    assert(wallpaper_ble_disconnect_recovery_hold(
        recovery, generation));
    assert(wallpaper_ble_transport_readiness_recovery_hold(
               readiness, generation, NULL) ==
           WALLPAPER_BLE_RECOVERY_HOLD_EXACT);
    assert(wallpaper_ble_transport_readiness_cancel(
        readiness, generation));
    assert(wallpaper_ble_transport_readiness_status(
               readiness, generation) ==
           WALLPAPER_BLE_ADVERTISING_FAILED);
}

static void *run_concurrent_event(void *arg)
{
    concurrent_event_t *event = arg;
    while (!atomic_load_explicit(event->start, memory_order_acquire)) {
    }
    const bool accepted =
        event->event == EVENT_ACKNOWLEDGE
            ? wallpaper_ble_disconnect_recovery_acknowledge(
                  event->recovery, event->generation)
            : wallpaper_ble_disconnect_recovery_notification_finished(
                  event->recovery, event->generation);
    if (accepted) {
        (void)atomic_fetch_add_explicit(
            event->accepted_count, 1U, memory_order_relaxed);
    }
    completion_attempt_t attempt = {
        .attempts = 0U,
        .failures_before_success = 0U,
    };
    if (wallpaper_ble_disconnect_recovery_complete(
            event->recovery, event->generation,
            complete_attempt, &attempt)) {
        (void)atomic_fetch_add_explicit(
            event->completion_count, 1U, memory_order_relaxed);
    }
    return NULL;
}

static void *run_successful_delivery_producer(void *arg)
{
    delivery_barrier_t *barrier = arg;
    atomic_store_explicit(
        &barrier->send_completed, true, memory_order_release);
    while (!atomic_load_explicit(
        &barrier->allow_producer_mark, memory_order_acquire)) {
    }
    const bool marked =
        wallpaper_ble_disconnect_delivery_producer_complete(
            barrier->delivery, barrier->generation, true);
    atomic_store_explicit(
        &barrier->producer_marked, marked, memory_order_release);
    return NULL;
}

static void *run_stop_connect_callback(void *arg)
{
    stop_connect_barrier_t *barrier = arg;
    barrier->entry = wallpaper_ble_stop_quiescence_connect_enter(
        barrier->quiescence, barrier->generation);
    atomic_store_explicit(
        &barrier->entered, true, memory_order_release);
    while (!atomic_load_explicit(
        &barrier->release, memory_order_acquire)) {
    }
    const bool owns_entry =
        barrier->entry == WALLPAPER_BLE_STOP_CONNECT_RUNNING ||
        barrier->entry == WALLPAPER_BLE_STOP_CONNECT_STOPPING;
    const bool exited = owns_entry &&
        wallpaper_ble_stop_quiescence_connect_exit(
            barrier->quiescence, barrier->generation);
    atomic_store_explicit(
        &barrier->exited, exited, memory_order_release);
    return NULL;
}

static void join_thread(pthread_t thread)
{
    assert(pthread_join(thread, NULL) == 0);
}

static void test_ack_and_finish_have_one_completion_owner(void)
{
    wallpaper_ble_disconnect_recovery_t recovery;
    wallpaper_ble_disconnect_recovery_init(&recovery);
    assert(wallpaper_ble_disconnect_recovery_hold(&recovery, 101U));

    atomic_bool start = false;
    atomic_uint accepted_count = 0U;
    atomic_uint completion_count = 0U;
    concurrent_event_t events[2] = {
        {
            .recovery = &recovery,
            .generation = 101U,
            .event = EVENT_ACKNOWLEDGE,
            .start = &start,
            .accepted_count = &accepted_count,
            .completion_count = &completion_count,
        },
        {
            .recovery = &recovery,
            .generation = 101U,
            .event = EVENT_NOTIFICATION_FINISHED,
            .start = &start,
            .accepted_count = &accepted_count,
            .completion_count = &completion_count,
        },
    };
    pthread_t threads[2];
    assert(pthread_create(
               &threads[0], NULL, run_concurrent_event,
               &events[0]) == 0);
    assert(pthread_create(
               &threads[1], NULL, run_concurrent_event,
               &events[1]) == 0);
    atomic_store_explicit(&start, true, memory_order_release);
    join_thread(threads[0]);
    join_thread(threads[1]);

    assert(atomic_load_explicit(
               &accepted_count, memory_order_relaxed) == 2U);
    assert(atomic_load_explicit(
               &completion_count, memory_order_relaxed) == 1U);
    assert(!wallpaper_ble_disconnect_recovery_is_held(&recovery));
}

static void test_duplicate_concurrent_ack_has_one_completion_owner(void)
{
    wallpaper_ble_disconnect_recovery_t recovery;
    wallpaper_ble_disconnect_recovery_init(&recovery);
    assert(wallpaper_ble_disconnect_recovery_hold(&recovery, 202U));
    assert(wallpaper_ble_disconnect_recovery_notification_finished(
        &recovery, 202U));

    atomic_bool start = false;
    atomic_uint accepted_count = 0U;
    atomic_uint completion_count = 0U;
    concurrent_event_t events[ACK_THREAD_COUNT];
    pthread_t threads[ACK_THREAD_COUNT];
    for (size_t index = 0U; index < ACK_THREAD_COUNT; ++index) {
        events[index] = (concurrent_event_t){
            .recovery = &recovery,
            .generation = 202U,
            .event = EVENT_ACKNOWLEDGE,
            .start = &start,
            .accepted_count = &accepted_count,
            .completion_count = &completion_count,
        };
        assert(pthread_create(
                   &threads[index], NULL, run_concurrent_event,
                   &events[index]) == 0);
    }
    atomic_store_explicit(&start, true, memory_order_release);
    for (size_t index = 0U; index < ACK_THREAD_COUNT; ++index) {
        join_thread(threads[index]);
    }

    const unsigned accepted = atomic_load_explicit(
        &accepted_count, memory_order_relaxed);
    assert(accepted >= 1U && accepted <= ACK_THREAD_COUNT);
    assert(atomic_load_explicit(
               &completion_count, memory_order_relaxed) == 1U);
    assert(!wallpaper_ble_disconnect_recovery_is_held(&recovery));
}

static void test_generation_rollover_rejects_old_completion(void)
{
    wallpaper_ble_disconnect_recovery_t recovery;
    wallpaper_ble_disconnect_recovery_init(&recovery);
    assert(wallpaper_ble_disconnect_recovery_hold(&recovery, 303U));
    assert(wallpaper_ble_disconnect_recovery_acknowledge(
        &recovery, 303U));
    assert(wallpaper_ble_disconnect_recovery_notification_finished(
        &recovery, 303U));
    completion_attempt_t attempt = {
        .attempts = 0U,
        .failures_before_success = 0U,
    };
    assert(wallpaper_ble_disconnect_recovery_complete(
        &recovery, 303U, complete_attempt, &attempt));

    assert(wallpaper_ble_disconnect_recovery_hold(&recovery, 304U));
    assert(!wallpaper_ble_disconnect_recovery_acknowledge(
        &recovery, 303U));
    assert(!wallpaper_ble_disconnect_recovery_notification_finished(
        &recovery, 303U));
    assert(!wallpaper_ble_disconnect_recovery_complete(
        &recovery, 303U, complete_attempt, &attempt));
    assert(wallpaper_ble_disconnect_recovery_is_held(&recovery));
    assert(wallpaper_ble_disconnect_recovery_generation(
               &recovery) == 304U);
}

static void test_failed_completion_can_retry_once(void)
{
    wallpaper_ble_disconnect_recovery_t recovery;
    wallpaper_ble_disconnect_recovery_init(&recovery);
    assert(wallpaper_ble_disconnect_recovery_hold(&recovery, 405U));
    assert(wallpaper_ble_disconnect_recovery_acknowledge(
        &recovery, 405U));
    assert(wallpaper_ble_disconnect_recovery_notification_finished(
        &recovery, 405U));
    completion_attempt_t attempt = {
        .attempts = 0U,
        .failures_before_success = 1U,
    };
    assert(!wallpaper_ble_disconnect_recovery_complete(
        &recovery, 405U, complete_attempt, &attempt));
    assert(wallpaper_ble_disconnect_recovery_is_held(&recovery));
    assert(wallpaper_ble_disconnect_recovery_acknowledge(
        &recovery, 405U));
    assert(wallpaper_ble_disconnect_recovery_complete(
        &recovery, 405U, complete_attempt, &attempt));
    assert(atomic_load_explicit(
               &attempt.attempts, memory_order_relaxed) == 2U);
    assert(!wallpaper_ble_disconnect_recovery_is_held(&recovery));
}

static void test_stop_cancel_ack_before_finish_releases_recovery(void)
{
    wallpaper_ble_disconnect_recovery_t recovery;
    wallpaper_ble_transport_readiness_t readiness;
    initialize_stop_recovery(&recovery, &readiness, 406U);
    lifecycle_completion_t completion = {
        .readiness = &readiness,
        .generation = 406U,
        .expect_failed = true,
    };

    assert(wallpaper_ble_disconnect_recovery_acknowledge(
        &recovery, 406U));
    assert(!wallpaper_ble_disconnect_recovery_complete(
        &recovery, 406U, complete_exact_lifecycle, &completion));
    assert(wallpaper_ble_disconnect_recovery_notification_finished(
        &recovery, 406U));
    assert(wallpaper_ble_disconnect_recovery_complete(
        &recovery, 406U, complete_exact_lifecycle, &completion));
    assert(wallpaper_ble_transport_readiness_recovery_release(
        &readiness, 406U));
    assert(!wallpaper_ble_disconnect_recovery_is_held(&recovery));
    assert(!wallpaper_ble_transport_readiness_recovery_is_held(
        &readiness, 406U));
    assert(atomic_load_explicit(
               &completion.attempts, memory_order_relaxed) == 1U);
}

static void test_stop_cancel_finish_before_ack_releases_recovery(void)
{
    wallpaper_ble_disconnect_recovery_t recovery;
    wallpaper_ble_transport_readiness_t readiness;
    initialize_stop_recovery(&recovery, &readiness, 407U);
    lifecycle_completion_t completion = {
        .readiness = &readiness,
        .generation = 407U,
        .expect_failed = true,
    };

    assert(wallpaper_ble_disconnect_recovery_notification_finished(
        &recovery, 407U));
    assert(!wallpaper_ble_disconnect_recovery_complete(
        &recovery, 407U, complete_exact_lifecycle, &completion));
    assert(wallpaper_ble_disconnect_recovery_acknowledge(
        &recovery, 407U));
    assert(wallpaper_ble_disconnect_recovery_complete(
        &recovery, 407U, complete_exact_lifecycle, &completion));
    assert(wallpaper_ble_transport_readiness_recovery_release(
        &readiness, 407U));
    assert(!wallpaper_ble_disconnect_recovery_is_held(&recovery));
    assert(!wallpaper_ble_transport_readiness_recovery_is_held(
        &readiness, 407U));
    assert(atomic_load_explicit(
               &completion.attempts, memory_order_relaxed) == 1U);
}

static void test_normal_recovery_release_resumes_advertising(void)
{
    wallpaper_ble_disconnect_recovery_t recovery;
    wallpaper_ble_disconnect_recovery_init(&recovery);
    wallpaper_ble_transport_readiness_t readiness;
    wallpaper_ble_transport_readiness_init(&readiness);
    readiness_fixture_t fixture = {0};
    assert(wallpaper_ble_transport_readiness_host_sync(
               &readiness, 0U, start_advertising,
               abort_advertising, before_active_commit, &fixture) ==
           WALLPAPER_BLE_ADVERTISING_FAILED);
    assert(wallpaper_ble_transport_readiness_open(
               &readiness, 408U, start_advertising,
               abort_advertising, before_active_commit, &fixture) ==
           WALLPAPER_BLE_ADVERTISING_ACTIVE);
    assert(wallpaper_ble_disconnect_recovery_hold(
        &recovery, 408U));
    bool advertising_was_active = false;
    assert(wallpaper_ble_transport_readiness_recovery_hold(
               &readiness, 408U, &advertising_was_active) ==
           WALLPAPER_BLE_RECOVERY_HOLD_EXACT);
    assert(advertising_was_active);
    assert(wallpaper_ble_disconnect_recovery_acknowledge(
        &recovery, 408U));
    assert(wallpaper_ble_disconnect_recovery_notification_finished(
        &recovery, 408U));
    lifecycle_completion_t completion = {
        .readiness = &readiness,
        .generation = 408U,
    };
    assert(wallpaper_ble_disconnect_recovery_complete(
        &recovery, 408U, complete_exact_lifecycle, &completion));
    assert(wallpaper_ble_transport_readiness_recovery_release(
        &readiness, 408U));
    assert(wallpaper_ble_transport_readiness_dispatch(
               &readiness, 408U, start_advertising,
               abort_advertising, before_active_commit, &fixture) ==
           WALLPAPER_BLE_ADVERTISING_ACTIVE);
    assert(atomic_load_explicit(
               &fixture.starts, memory_order_relaxed) == 2U);
}

static void test_combined_recovery_rejects_old_generation(void)
{
    wallpaper_ble_disconnect_recovery_t recovery;
    wallpaper_ble_transport_readiness_t readiness;
    initialize_stop_recovery(&recovery, &readiness, 409U);
    lifecycle_completion_t completion = {
        .readiness = &readiness,
        .generation = 408U,
        .expect_failed = true,
    };
    assert(!wallpaper_ble_disconnect_recovery_acknowledge(
        &recovery, 408U));
    assert(!wallpaper_ble_disconnect_recovery_notification_finished(
        &recovery, 408U));
    assert(!wallpaper_ble_disconnect_recovery_complete(
        &recovery, 408U, complete_exact_lifecycle, &completion));
    assert(!wallpaper_ble_transport_readiness_recovery_release(
        &readiness, 408U));
    assert(wallpaper_ble_disconnect_recovery_is_held(&recovery));
    assert(wallpaper_ble_transport_readiness_recovery_is_held(
        &readiness, 409U));
}

static void test_delivery_consumer_wins_successful_send_barrier(void)
{
    wallpaper_ble_disconnect_delivery_t delivery;
    wallpaper_ble_disconnect_delivery_init(&delivery);
    assert(wallpaper_ble_disconnect_delivery_begin(
        &delivery, 501U));
    assert(wallpaper_ble_disconnect_delivery_state(
               &delivery, 501U) ==
           WALLPAPER_BLE_DISCONNECT_DELIVERY_ENQUEUE_IN_PROGRESS);

    delivery_barrier_t barrier = {
        .delivery = &delivery,
        .generation = 501U,
        .send_completed = false,
        .allow_producer_mark = false,
        .producer_marked = false,
    };
    pthread_t producer;
    assert(pthread_create(
               &producer, NULL, run_successful_delivery_producer,
               &barrier) == 0);
    while (!atomic_load_explicit(
        &barrier.send_completed, memory_order_acquire)) {
    }

    assert(wallpaper_ble_disconnect_delivery_consume_queued(
        &delivery, 501U));
    assert(wallpaper_ble_disconnect_delivery_state(
               &delivery, 501U) ==
           WALLPAPER_BLE_DISCONNECT_DELIVERY_DELIVERED);
    atomic_store_explicit(
        &barrier.allow_producer_mark, true, memory_order_release);
    join_thread(producer);

    assert(atomic_load_explicit(
        &barrier.producer_marked, memory_order_acquire));
    assert(wallpaper_ble_disconnect_delivery_state(
               &delivery, 501U) ==
           WALLPAPER_BLE_DISCONNECT_DELIVERY_DELIVERED);
    assert(!wallpaper_ble_disconnect_delivery_take_pending(
        &delivery, 501U));
}

static void test_delivery_failed_send_synthesizes_exactly_once(void)
{
    wallpaper_ble_disconnect_delivery_t delivery;
    wallpaper_ble_disconnect_delivery_init(&delivery);
    assert(wallpaper_ble_disconnect_delivery_begin(
        &delivery, 502U));
    assert(wallpaper_ble_disconnect_delivery_producer_complete(
        &delivery, 502U, false));
    assert(wallpaper_ble_disconnect_delivery_state(
               &delivery, 502U) ==
           WALLPAPER_BLE_DISCONNECT_DELIVERY_PENDING);
    assert(wallpaper_ble_disconnect_delivery_take_pending(
        &delivery, 502U));
    assert(!wallpaper_ble_disconnect_delivery_take_pending(
        &delivery, 502U));
    assert(!wallpaper_ble_disconnect_delivery_consume_queued(
        &delivery, 502U));
    assert(wallpaper_ble_disconnect_delivery_state(
               &delivery, 502U) ==
           WALLPAPER_BLE_DISCONNECT_DELIVERY_DELIVERED);
}

static void test_delivery_clear_is_generation_bound(void)
{
    wallpaper_ble_disconnect_delivery_t delivery;
    wallpaper_ble_disconnect_delivery_init(&delivery);
    assert(wallpaper_ble_disconnect_delivery_begin(
        &delivery, 503U));
    assert(!wallpaper_ble_disconnect_delivery_clear(
        &delivery, 502U));
    assert(wallpaper_ble_disconnect_delivery_state(
               &delivery, 503U) ==
           WALLPAPER_BLE_DISCONNECT_DELIVERY_ENQUEUE_IN_PROGRESS);
    assert(wallpaper_ble_disconnect_delivery_clear(
        &delivery, 503U));
    assert(wallpaper_ble_disconnect_delivery_state(
               &delivery, 503U) ==
           WALLPAPER_BLE_DISCONNECT_DELIVERY_EMPTY);
    assert(wallpaper_ble_disconnect_delivery_begin(
        &delivery, 504U));
    assert(!wallpaper_ble_disconnect_delivery_clear(
        &delivery, 503U));
    assert(wallpaper_ble_disconnect_delivery_state(
               &delivery, 504U) ==
           WALLPAPER_BLE_DISCONNECT_DELIVERY_ENQUEUE_IN_PROGRESS);
}

static void test_stop_waits_for_callback_entered_before_begin(void)
{
    wallpaper_ble_stop_quiescence_t quiescence;
    wallpaper_ble_stop_quiescence_init(&quiescence);
    assert(wallpaper_ble_stop_quiescence_begin(
        &quiescence, 601U));
    stop_connect_barrier_t barrier = {
        .quiescence = &quiescence,
        .generation = 601U,
    };
    pthread_t callback;
    assert(pthread_create(
               &callback, NULL, run_stop_connect_callback,
               &barrier) == 0);
    while (!atomic_load_explicit(
        &barrier.entered, memory_order_acquire)) {
    }
    assert(barrier.entry ==
           WALLPAPER_BLE_STOP_CONNECT_RUNNING);

    assert(wallpaper_ble_stop_quiescence_request(
        &quiescence, 601U));
    assert(wallpaper_ble_stop_quiescence_advertising_stopped(
        &quiescence, 601U));
    assert(!wallpaper_ble_stop_quiescence_try_seal(
        &quiescence, 601U, true));
    atomic_store_explicit(
        &barrier.release, true, memory_order_release);
    join_thread(callback);
    assert(atomic_load_explicit(
        &barrier.exited, memory_order_acquire));
    assert(wallpaper_ble_stop_quiescence_try_seal(
        &quiescence, 601U, true));
    assert(wallpaper_ble_stop_quiescence_connect_enter(
               &quiescence, 601U) ==
           WALLPAPER_BLE_STOP_CONNECT_SEALED);
    assert(wallpaper_ble_stop_quiescence_finish(
        &quiescence, 601U));
    assert(wallpaper_ble_stop_quiescence_connect_enter(
               &quiescence, 601U) ==
           WALLPAPER_BLE_STOP_CONNECT_SEALED);
}

static void test_stop_waits_for_callback_entered_after_begin(void)
{
    wallpaper_ble_stop_quiescence_t quiescence;
    wallpaper_ble_stop_quiescence_init(&quiescence);
    assert(wallpaper_ble_stop_quiescence_begin(
        &quiescence, 602U));
    assert(wallpaper_ble_stop_quiescence_request(
        &quiescence, 602U));
    assert(wallpaper_ble_stop_quiescence_advertising_stopped(
        &quiescence, 602U));
    assert(wallpaper_ble_stop_quiescence_connect_enter(
               &quiescence, 602U) ==
           WALLPAPER_BLE_STOP_CONNECT_STOPPING);
    assert(!wallpaper_ble_stop_quiescence_try_seal(
        &quiescence, 602U, true));
    assert(wallpaper_ble_stop_quiescence_connect_exit(
        &quiescence, 602U));
    assert(!wallpaper_ble_stop_quiescence_try_seal(
        &quiescence, 602U, false));
    assert(wallpaper_ble_stop_quiescence_try_seal(
        &quiescence, 602U, true));
}

static void test_stop_terminate_failure_blocks_until_late_disconnect(void)
{
    wallpaper_ble_stop_quiescence_t quiescence;
    wallpaper_ble_stop_quiescence_init(&quiescence);
    assert(wallpaper_ble_stop_quiescence_begin(
        &quiescence, 603U));
    assert(wallpaper_ble_stop_quiescence_request(
        &quiescence, 603U));
    assert(wallpaper_ble_stop_quiescence_advertising_stopped(
        &quiescence, 603U));
    assert(wallpaper_ble_stop_quiescence_connect_enter(
               &quiescence, 603U) ==
           WALLPAPER_BLE_STOP_CONNECT_STOPPING);
    assert(!wallpaper_ble_stop_quiescence_try_seal(
        &quiescence, 603U, true));
    assert(!wallpaper_ble_stop_quiescence_try_seal(
        &quiescence, 603U, true));
    assert(wallpaper_ble_stop_quiescence_connect_exit(
        &quiescence, 603U));
    assert(wallpaper_ble_stop_quiescence_try_seal(
        &quiescence, 603U, true));
}

static void test_stop_seal_wins_not_yet_entered_callback(void)
{
    wallpaper_ble_stop_quiescence_t quiescence;
    wallpaper_ble_stop_quiescence_init(&quiescence);
    assert(wallpaper_ble_stop_quiescence_begin(
        &quiescence, 604U));
    assert(wallpaper_ble_stop_quiescence_request(
        &quiescence, 604U));
    assert(wallpaper_ble_stop_quiescence_advertising_stopped(
        &quiescence, 604U));
    assert(!wallpaper_ble_stop_quiescence_finish(
        &quiescence, 604U));
    assert(wallpaper_ble_stop_quiescence_try_seal(
        &quiescence, 604U, true));

    stop_connect_barrier_t barrier = {
        .quiescence = &quiescence,
        .generation = 604U,
    };
    pthread_t callback;
    assert(pthread_create(
               &callback, NULL, run_stop_connect_callback,
               &barrier) == 0);
    while (!atomic_load_explicit(
        &barrier.entered, memory_order_acquire)) {
    }
    assert(barrier.entry == WALLPAPER_BLE_STOP_CONNECT_SEALED);
    atomic_store_explicit(
        &barrier.release, true, memory_order_release);
    join_thread(callback);
    assert(!atomic_load_explicit(
        &barrier.exited, memory_order_acquire));
    assert(wallpaper_ble_stop_quiescence_finish(
        &quiescence, 604U));
    assert(wallpaper_ble_stop_quiescence_finish(
        &quiescence, 604U));
}

static void test_late_connect_reopens_seal_until_final_close(void)
{
    wallpaper_ble_stop_quiescence_t quiescence;
    wallpaper_ble_stop_quiescence_init(&quiescence);
    assert(wallpaper_ble_stop_quiescence_begin(
        &quiescence, 607U));
    assert(wallpaper_ble_stop_quiescence_request(
        &quiescence, 607U));
    assert(wallpaper_ble_stop_quiescence_advertising_stopped(
        &quiescence, 607U));
    assert(wallpaper_ble_stop_quiescence_try_seal(
        &quiescence, 607U, true));

    assert(wallpaper_ble_stop_quiescence_connect_enter_reopen_seal(
               &quiescence, 607U) ==
           WALLPAPER_BLE_STOP_CONNECT_STOPPING);
    assert(!wallpaper_ble_stop_quiescence_finish(
        &quiescence, 607U));
    assert(wallpaper_ble_stop_quiescence_connect_exit(
        &quiescence, 607U));
    assert(wallpaper_ble_stop_quiescence_try_seal(
        &quiescence, 607U, true));
    assert(wallpaper_ble_stop_quiescence_finish(
        &quiescence, 607U));
    assert(wallpaper_ble_stop_quiescence_connect_enter_reopen_seal(
               &quiescence, 607U) ==
           WALLPAPER_BLE_STOP_CONNECT_SEALED);
}

static void test_stop_quiescence_is_generation_bound(void)
{
    wallpaper_ble_stop_quiescence_t quiescence;
    wallpaper_ble_stop_quiescence_init(&quiescence);
    assert(wallpaper_ble_stop_quiescence_begin(
        &quiescence, 605U));
    assert(!wallpaper_ble_stop_quiescence_request(
        &quiescence, 604U));
    assert(!wallpaper_ble_stop_quiescence_advertising_stopped(
        &quiescence, 604U));
    assert(wallpaper_ble_stop_quiescence_connect_enter(
               &quiescence, 604U) ==
           WALLPAPER_BLE_STOP_CONNECT_STALE);
    assert(!wallpaper_ble_stop_quiescence_connect_exit(
        &quiescence, 604U));
    assert(!wallpaper_ble_stop_quiescence_finish(
        &quiescence, 604U));
    assert(wallpaper_ble_stop_quiescence_request(
        &quiescence, 605U));
    assert(wallpaper_ble_stop_quiescence_advertising_stopped(
        &quiescence, 605U));
    assert(!wallpaper_ble_stop_quiescence_try_seal(
        &quiescence, 604U, true));
    assert(wallpaper_ble_stop_quiescence_try_seal(
        &quiescence, 605U, true));
    assert(!wallpaper_ble_stop_quiescence_finish(
        &quiescence, 604U));
    assert(wallpaper_ble_stop_quiescence_finish(
        &quiescence, 605U));
    assert(wallpaper_ble_stop_quiescence_begin(
        &quiescence, 606U));
    assert(wallpaper_ble_stop_quiescence_connect_enter(
               &quiescence, 605U) ==
           WALLPAPER_BLE_STOP_CONNECT_STALE);
    assert(wallpaper_ble_stop_quiescence_connect_enter(
               &quiescence, 606U) ==
           WALLPAPER_BLE_STOP_CONNECT_RUNNING);
    assert(wallpaper_ble_stop_quiescence_connect_exit(
        &quiescence, 606U));
}

static void test_partial_rollback_stop_phase_is_idempotent(void)
{
    wallpaper_ble_stop_quiescence_t quiescence;
    wallpaper_ble_stop_quiescence_init(&quiescence);
    assert(wallpaper_ble_stop_quiescence_begin(
        &quiescence, 701U));
    assert(wallpaper_ble_stop_quiescence_request(
        &quiescence, 701U));
    assert(!wallpaper_ble_stop_quiescence_advertising_is_stopped(
        &quiescence, 701U));

    /* The physical stop failed. A retry resumes the same generation. */
    assert(wallpaper_ble_stop_quiescence_request(
        &quiescence, 701U));
    assert(wallpaper_ble_stop_quiescence_advertising_stopped(
        &quiescence, 701U));
    assert(wallpaper_ble_stop_quiescence_advertising_is_stopped(
        &quiescence, 701U));
    assert(wallpaper_ble_stop_quiescence_request(
        &quiescence, 701U));
    assert(wallpaper_ble_stop_quiescence_try_seal(
        &quiescence, 701U, true));
    assert(wallpaper_ble_stop_quiescence_request(
        &quiescence, 701U));
    assert(wallpaper_ble_stop_quiescence_advertising_is_stopped(
        &quiescence, 701U));
}

static void test_physical_advertising_stop_is_once_per_completed_generation(void)
{
    wallpaper_ble_stop_quiescence_t quiescence;
    wallpaper_ble_stop_quiescence_init(&quiescence);
    assert(wallpaper_ble_stop_quiescence_begin(
        &quiescence, 704U));
    assert(wallpaper_ble_stop_quiescence_request(
        &quiescence, 704U));
    stop_advertising_attempt_t attempt = {0};
    assert(wallpaper_ble_stop_quiescence_ensure_advertising_stopped(
        &quiescence, 704U, stop_advertising_attempt, &attempt));
    assert(attempt.calls == 1U);

    /* begin/status retries and final close must not stop the radio twice. */
    assert(wallpaper_ble_stop_quiescence_request(
        &quiescence, 704U));
    assert(wallpaper_ble_stop_quiescence_ensure_advertising_stopped(
        &quiescence, 704U, stop_advertising_attempt, &attempt));
    assert(wallpaper_ble_stop_quiescence_try_seal(
        &quiescence, 704U, true));
    assert(wallpaper_ble_stop_quiescence_finish(
        &quiescence, 704U));
    assert(attempt.calls == 1U);
}

static void test_failed_physical_stop_retries_without_marking_stopped(void)
{
    wallpaper_ble_stop_quiescence_t quiescence;
    wallpaper_ble_stop_quiescence_init(&quiescence);
    assert(wallpaper_ble_stop_quiescence_begin(
        &quiescence, 705U));
    assert(wallpaper_ble_stop_quiescence_request(
        &quiescence, 705U));
    stop_advertising_attempt_t attempt = {
        .failures_before_success = 1U,
    };
    assert(!wallpaper_ble_stop_quiescence_ensure_advertising_stopped(
        &quiescence, 705U, stop_advertising_attempt, &attempt));
    assert(!wallpaper_ble_stop_quiescence_advertising_is_stopped(
        &quiescence, 705U));
    assert(wallpaper_ble_stop_quiescence_ensure_advertising_stopped(
        &quiescence, 705U, stop_advertising_attempt, &attempt));
    assert(wallpaper_ble_stop_quiescence_advertising_is_stopped(
        &quiescence, 705U));
    assert(attempt.calls == 2U);
}

static void test_start_preflight_prioritizes_retained_ownership(void)
{
    assert(wallpaper_ble_transport_start_preflight(
               false, 9U, true, 0U, true, 1000000U) ==
           WALLPAPER_BLE_START_PREFLIGHT_REJECTED);
    assert(wallpaper_ble_transport_start_preflight(
               true, 9U, false, 0U, true, 1000000U) ==
           WALLPAPER_BLE_START_PREFLIGHT_RETAINED);
    assert(wallpaper_ble_transport_start_preflight(
               true, 0U, true, 0U, true, 1000000U) ==
           WALLPAPER_BLE_START_PREFLIGHT_RETAINED);
    assert(wallpaper_ble_transport_start_preflight(
               true, 0U, false, 0U, false, 0U) ==
           WALLPAPER_BLE_START_PREFLIGHT_REJECTED);
    assert(wallpaper_ble_transport_start_preflight(
               true, 0U, false, 17U, true, 1000000U) ==
           WALLPAPER_BLE_START_PREFLIGHT_REJECTED);
    assert(wallpaper_ble_transport_start_preflight(
               true, 0U, false, 17U, true, 999999U) ==
           WALLPAPER_BLE_START_PREFLIGHT_READY);
}

static void test_sealed_rollback_waits_for_notify_publisher(void)
{
    wallpaper_ble_stop_quiescence_t quiescence;
    wallpaper_ble_notify_guard_t guard;
    wallpaper_ble_stop_quiescence_init(&quiescence);
    wallpaper_ble_notify_guard_init(&guard);
    assert(wallpaper_ble_stop_quiescence_begin(
        &quiescence, 702U));
    assert(wallpaper_ble_stop_quiescence_request(
        &quiescence, 702U));
    assert(wallpaper_ble_stop_quiescence_advertising_stopped(
        &quiescence, 702U));
    assert(wallpaper_ble_stop_quiescence_try_seal(
        &quiescence, 702U, true));
    assert(wallpaper_ble_notify_guard_open(&guard));
    assert(wallpaper_ble_notify_guard_acquire(&guard));
    assert(!wallpaper_ble_notify_guard_try_seal_idle(&guard));

    assert(wallpaper_ble_stop_quiescence_request(
        &quiescence, 702U));
    assert(!wallpaper_ble_notify_guard_release(&guard));
    assert(wallpaper_ble_notify_guard_try_seal_idle(&guard));
    assert(wallpaper_ble_stop_quiescence_finish(
        &quiescence, 702U));
}

static void test_rollback_result_requires_closed_and_session_zero(void)
{
    wallpaper_ble_stop_quiescence_t quiescence;
    wallpaper_ble_stop_quiescence_init(&quiescence);
    assert(wallpaper_ble_stop_quiescence_begin(
        &quiescence, 703U));
    assert(wallpaper_ble_stop_quiescence_request(
        &quiescence, 703U));
    assert(wallpaper_ble_stop_quiescence_advertising_stopped(
        &quiescence, 703U));
    uint64_t active_session_epoch = 99U;
    wallpaper_ble_advertising_result_t result =
        WALLPAPER_BLE_ADVERTISING_DEFERRED;
    assert(!wallpaper_ble_stop_quiescence_try_seal(
        &quiescence, 703U, false));
    assert(result == WALLPAPER_BLE_ADVERTISING_DEFERRED);
    assert(active_session_epoch == 99U);

    assert(wallpaper_ble_stop_quiescence_try_seal(
        &quiescence, 703U, true));
    assert(wallpaper_ble_stop_quiescence_finish(
        &quiescence, 703U));
    active_session_epoch = 0U;
    result = WALLPAPER_BLE_ADVERTISING_FAILED;
    assert(result == WALLPAPER_BLE_ADVERTISING_FAILED);
    assert(active_session_epoch == 0U);
}

int main(void)
{
    test_ack_and_finish_have_one_completion_owner();
    test_duplicate_concurrent_ack_has_one_completion_owner();
    test_generation_rollover_rejects_old_completion();
    test_failed_completion_can_retry_once();
    test_stop_cancel_ack_before_finish_releases_recovery();
    test_stop_cancel_finish_before_ack_releases_recovery();
    test_normal_recovery_release_resumes_advertising();
    test_combined_recovery_rejects_old_generation();
    test_delivery_consumer_wins_successful_send_barrier();
    test_delivery_failed_send_synthesizes_exactly_once();
    test_delivery_clear_is_generation_bound();
    test_stop_waits_for_callback_entered_before_begin();
    test_stop_waits_for_callback_entered_after_begin();
    test_stop_terminate_failure_blocks_until_late_disconnect();
    test_stop_seal_wins_not_yet_entered_callback();
    test_late_connect_reopens_seal_until_final_close();
    test_stop_quiescence_is_generation_bound();
    test_partial_rollback_stop_phase_is_idempotent();
    test_physical_advertising_stop_is_once_per_completed_generation();
    test_failed_physical_stop_retries_without_marking_stopped();
    test_start_preflight_prioritizes_retained_ownership();
    test_sealed_rollback_waits_for_notify_publisher();
    test_rollback_result_requires_closed_and_session_zero();
    puts(
        "WALLPAPER_BLE_DISCONNECT_RECOVERY_OK "
        "ack_finish=single-owner duplicate_ack=single-owner "
        "generation=fail-closed retry=verified lifecycle=readiness-independent "
        "delivery=barrier-exactly-once stop=callback-linearized");
    return 0;
}
