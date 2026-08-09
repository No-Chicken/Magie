#include "wallpaper_ble_disconnect_recovery.h"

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

static bool complete_attempt(void *ctx, uint32_t generation)
{
    completion_attempt_t *attempt = ctx;
    assert(generation != 0U);
    const unsigned call = atomic_fetch_add_explicit(
        &attempt->attempts, 1U, memory_order_relaxed);
    return call >= attempt->failures_before_success;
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

int main(void)
{
    test_ack_and_finish_have_one_completion_owner();
    test_duplicate_concurrent_ack_has_one_completion_owner();
    test_generation_rollover_rejects_old_completion();
    test_failed_completion_can_retry_once();
    puts(
        "WALLPAPER_BLE_DISCONNECT_RECOVERY_OK "
        "ack_finish=single-owner duplicate_ack=single-owner "
        "generation=fail-closed retry=verified");
    return 0;
}
