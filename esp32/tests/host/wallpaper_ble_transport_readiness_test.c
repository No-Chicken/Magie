#include "wallpaper_ble_transport_readiness.h"

#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>

typedef struct {
    atomic_uint attempts;
    atomic_uint aborts;
    atomic_uint inflight;
    atomic_uint max_inflight;
    atomic_bool entered;
    atomic_bool release;
    atomic_bool pause_commit_once;
    atomic_bool commit_entered;
    atomic_bool commit_release;
    unsigned failures_before_success;
    bool block;
} start_fixture_t;

typedef enum {
    DISPATCH_DIRECT,
    DISPATCH_HOST_SYNC,
    DISPATCH_OPEN,
} dispatch_kind_t;

typedef struct {
    wallpaper_ble_transport_readiness_t *readiness;
    start_fixture_t *fixture;
    uint32_t generation;
    dispatch_kind_t kind;
    bool recovery_blocked;
    atomic_bool done;
    wallpaper_ble_advertising_result_t result;
} dispatch_thread_t;

static bool start_advertising(void *ctx, uint32_t generation)
{
    start_fixture_t *fixture = ctx;
    assert(generation != 0U);
    const unsigned call = atomic_fetch_add_explicit(
        &fixture->attempts, 1U, memory_order_relaxed);
    const unsigned inflight = atomic_fetch_add_explicit(
        &fixture->inflight, 1U, memory_order_acq_rel) + 1U;
    unsigned maximum = atomic_load_explicit(
        &fixture->max_inflight, memory_order_acquire);
    while (maximum < inflight &&
           !atomic_compare_exchange_weak_explicit(
               &fixture->max_inflight, &maximum, inflight,
               memory_order_acq_rel, memory_order_acquire)) {
    }
    atomic_store_explicit(
        &fixture->entered, true, memory_order_release);
    while (fixture->block &&
           !atomic_load_explicit(
               &fixture->release, memory_order_acquire)) {
    }
    (void)atomic_fetch_sub_explicit(
        &fixture->inflight, 1U, memory_order_acq_rel);
    return call >= fixture->failures_before_success;
}

static void abort_advertising(void *ctx, uint32_t generation)
{
    start_fixture_t *fixture = ctx;
    assert(generation != 0U);
    (void)atomic_fetch_add_explicit(
        &fixture->aborts, 1U, memory_order_relaxed);
}

static void before_active_commit(void *ctx, uint32_t generation)
{
    start_fixture_t *fixture = ctx;
    assert(generation != 0U);
    if (atomic_exchange_explicit(
            &fixture->pause_commit_once, false,
            memory_order_acq_rel)) {
        atomic_store_explicit(
            &fixture->commit_entered, true,
            memory_order_release);
        while (!atomic_load_explicit(
                   &fixture->commit_release,
                   memory_order_acquire)) {
        }
    }
}

static wallpaper_ble_advertising_result_t dispatch(
    wallpaper_ble_transport_readiness_t *readiness,
    uint32_t generation, bool recovery_blocked,
    start_fixture_t *fixture)
{
    if (recovery_blocked) {
        assert(wallpaper_ble_transport_readiness_recovery_hold(
            readiness, generation, NULL));
    }
    return wallpaper_ble_transport_readiness_dispatch(
        readiness, generation, start_advertising,
        abort_advertising, before_active_commit, fixture);
}

static wallpaper_ble_advertising_result_t host_sync(
    wallpaper_ble_transport_readiness_t *readiness,
    uint32_t generation, bool recovery_blocked,
    start_fixture_t *fixture)
{
    if (recovery_blocked) {
        assert(wallpaper_ble_transport_readiness_recovery_hold(
            readiness, generation, NULL));
    }
    return wallpaper_ble_transport_readiness_host_sync(
        readiness, generation, start_advertising,
        abort_advertising, before_active_commit, fixture);
}

static wallpaper_ble_advertising_result_t open_request(
    wallpaper_ble_transport_readiness_t *readiness,
    uint32_t generation, bool recovery_blocked,
    start_fixture_t *fixture)
{
    if (recovery_blocked) {
        assert(wallpaper_ble_transport_readiness_recovery_hold(
            readiness, generation, NULL));
    }
    return wallpaper_ble_transport_readiness_open(
        readiness, generation, start_advertising,
        abort_advertising, before_active_commit, fixture);
}

static void *run_dispatch(void *arg)
{
    dispatch_thread_t *thread = arg;
    if (thread->kind == DISPATCH_HOST_SYNC) {
        thread->result = host_sync(
            thread->readiness, thread->generation,
            thread->recovery_blocked, thread->fixture);
    } else if (thread->kind == DISPATCH_OPEN) {
        thread->result = open_request(
            thread->readiness, thread->generation,
            thread->recovery_blocked, thread->fixture);
    } else {
        thread->result = dispatch(
            thread->readiness, thread->generation,
            thread->recovery_blocked, thread->fixture);
    }
    atomic_store_explicit(
        &thread->done, true, memory_order_release);
    return NULL;
}

static void join_thread(pthread_t thread)
{
    assert(pthread_join(thread, NULL) == 0);
}

static void wait_entered(const start_fixture_t *fixture)
{
    while (!atomic_load_explicit(
               &fixture->entered, memory_order_acquire)) {
    }
}

static void test_ready_before_open_has_no_shadow_window(void)
{
    wallpaper_ble_transport_readiness_t readiness;
    wallpaper_ble_transport_readiness_init(&readiness);
    start_fixture_t fixture = {0};
    assert(host_sync(
               &readiness, 0U, false, &fixture) ==
           WALLPAPER_BLE_ADVERTISING_FAILED);
    assert(open_request(
               &readiness, 101U, false, &fixture) ==
           WALLPAPER_BLE_ADVERTISING_ACTIVE);
    assert(atomic_load_explicit(
               &fixture.attempts, memory_order_relaxed) == 1U);
}

static void test_sync_claimed_then_open_is_accepted(void)
{
    wallpaper_ble_transport_readiness_t readiness;
    wallpaper_ble_transport_readiness_init(&readiness);
    assert(wallpaper_ble_transport_readiness_request(
               &readiness, 102U) ==
           WALLPAPER_BLE_ADVERTISING_DEFERRED);
    start_fixture_t fixture = {
        .block = true,
    };
    dispatch_thread_t sync = {
        .readiness = &readiness,
        .fixture = &fixture,
        .generation = 102U,
        .kind = DISPATCH_HOST_SYNC,
    };
    pthread_t sync_thread;
    assert(pthread_create(
               &sync_thread, NULL, run_dispatch, &sync) == 0);
    wait_entered(&fixture);
    assert(open_request(
               &readiness, 102U, false, &fixture) ==
           WALLPAPER_BLE_ADVERTISING_DEFERRED);
    atomic_store_explicit(
        &fixture.release, true, memory_order_release);
    join_thread(sync_thread);
    assert(sync.result == WALLPAPER_BLE_ADVERTISING_ACTIVE);
    assert(wallpaper_ble_transport_readiness_status(
               &readiness, 102U) ==
           WALLPAPER_BLE_ADVERTISING_ACTIVE);
    assert(atomic_load_explicit(
               &fixture.max_inflight, memory_order_relaxed) == 1U);
}

static void test_open_claimed_then_concurrent_sync_is_accepted(void)
{
    wallpaper_ble_transport_readiness_t readiness;
    wallpaper_ble_transport_readiness_init(&readiness);
    start_fixture_t fixture = {0};
    assert(host_sync(
               &readiness, 0U, false, &fixture) ==
           WALLPAPER_BLE_ADVERTISING_FAILED);
    assert(wallpaper_ble_transport_readiness_request(
               &readiness, 103U) ==
           WALLPAPER_BLE_ADVERTISING_DEFERRED);
    fixture.block = true;
    dispatch_thread_t open = {
        .readiness = &readiness,
        .fixture = &fixture,
        .generation = 103U,
        .kind = DISPATCH_OPEN,
    };
    pthread_t open_thread;
    assert(pthread_create(
               &open_thread, NULL, run_dispatch, &open) == 0);
    wait_entered(&fixture);
    assert(host_sync(
               &readiness, 103U, false, &fixture) ==
           WALLPAPER_BLE_ADVERTISING_DEFERRED);
    atomic_store_explicit(
        &fixture.release, true, memory_order_release);
    join_thread(open_thread);
    assert(open.result == WALLPAPER_BLE_ADVERTISING_ACTIVE);
    assert(atomic_load_explicit(
               &fixture.attempts, memory_order_relaxed) == 1U);
    assert(atomic_load_explicit(
               &fixture.max_inflight, memory_order_relaxed) == 1U);
}

static void test_deferred_not_ready_starts_on_sync(void)
{
    wallpaper_ble_transport_readiness_t readiness;
    wallpaper_ble_transport_readiness_init(&readiness);
    start_fixture_t fixture = {0};
    assert(open_request(
               &readiness, 104U, false, &fixture) ==
           WALLPAPER_BLE_ADVERTISING_DEFERRED);
    assert(atomic_load_explicit(
               &fixture.attempts, memory_order_relaxed) == 0U);
    assert(host_sync(
               &readiness, 104U, false, &fixture) ==
           WALLPAPER_BLE_ADVERTISING_ACTIVE);
    assert(atomic_load_explicit(
               &fixture.attempts, memory_order_relaxed) == 1U);
}

static void test_sync_while_recovery_held_starts_on_release_edge(void)
{
    wallpaper_ble_transport_readiness_t readiness;
    wallpaper_ble_transport_readiness_init(&readiness);
    start_fixture_t fixture = {0};
    assert(wallpaper_ble_transport_readiness_request(
               &readiness, 108U) ==
           WALLPAPER_BLE_ADVERTISING_DEFERRED);
    assert(host_sync(
               &readiness, 108U, true, &fixture) ==
           WALLPAPER_BLE_ADVERTISING_DEFERRED);
    assert(atomic_load_explicit(
               &fixture.attempts, memory_order_relaxed) == 0U);
    assert(wallpaper_ble_transport_readiness_recovery_release(
        &readiness, 108U));
    assert(dispatch(
               &readiness, 108U, false, &fixture) ==
           WALLPAPER_BLE_ADVERTISING_ACTIVE);
    assert(atomic_load_explicit(
               &fixture.attempts, memory_order_relaxed) == 1U);
}

static void test_ready_publication_and_recovery_release_do_not_lose_edge(void)
{
    wallpaper_ble_transport_readiness_t readiness;
    wallpaper_ble_transport_readiness_init(&readiness);
    start_fixture_t fixture = {0};
    assert(wallpaper_ble_transport_readiness_request(
               &readiness, 114U) ==
           WALLPAPER_BLE_ADVERTISING_DEFERRED);
    assert(wallpaper_ble_transport_readiness_recovery_hold(
        &readiness, 114U, NULL));
    assert(host_sync(
               &readiness, 114U, false, &fixture) ==
           WALLPAPER_BLE_ADVERTISING_DEFERRED);
    assert(atomic_load_explicit(
               &fixture.attempts, memory_order_relaxed) == 0U);
    assert(wallpaper_ble_transport_readiness_recovery_release(
        &readiness, 114U));
    assert(dispatch(
               &readiness, 114U, false, &fixture) ==
           WALLPAPER_BLE_ADVERTISING_ACTIVE);
    assert(atomic_load_explicit(
               &fixture.attempts, memory_order_relaxed) == 1U);
}

static void test_recovery_hold_wins_before_active_commit(void)
{
    wallpaper_ble_transport_readiness_t readiness;
    wallpaper_ble_transport_readiness_init(&readiness);
    start_fixture_t fixture = {
        .pause_commit_once = true,
    };
    assert(host_sync(
               &readiness, 0U, false, &fixture) ==
           WALLPAPER_BLE_ADVERTISING_FAILED);
    assert(wallpaper_ble_transport_readiness_request(
               &readiness, 115U) ==
           WALLPAPER_BLE_ADVERTISING_DEFERRED);
    dispatch_thread_t owner = {
        .readiness = &readiness,
        .fixture = &fixture,
        .generation = 115U,
        .kind = DISPATCH_DIRECT,
    };
    pthread_t owner_thread;
    assert(pthread_create(
               &owner_thread, NULL, run_dispatch, &owner) == 0);
    while (!atomic_load_explicit(
               &fixture.commit_entered, memory_order_acquire)) {
    }

    assert(wallpaper_ble_transport_readiness_recovery_hold(
        &readiness, 115U, NULL));
    atomic_store_explicit(
        &fixture.commit_release, true, memory_order_release);
    join_thread(owner_thread);
    assert(owner.result == WALLPAPER_BLE_ADVERTISING_DEFERRED);
    assert(wallpaper_ble_transport_readiness_status(
               &readiness, 115U) ==
           WALLPAPER_BLE_ADVERTISING_DEFERRED);
    assert(atomic_load_explicit(
               &fixture.attempts, memory_order_relaxed) == 1U);
    assert(atomic_load_explicit(
               &fixture.aborts, memory_order_relaxed) == 1U);

    assert(wallpaper_ble_transport_readiness_recovery_release(
        &readiness, 115U));
    assert(dispatch(
               &readiness, 115U, false, &fixture) ==
           WALLPAPER_BLE_ADVERTISING_ACTIVE);
    assert(atomic_load_explicit(
               &fixture.attempts, memory_order_relaxed) == 2U);
    assert(atomic_load_explicit(
               &fixture.max_inflight, memory_order_relaxed) == 1U);
}

static void test_recovery_hold_atomically_revokes_active(void)
{
    wallpaper_ble_transport_readiness_t readiness;
    wallpaper_ble_transport_readiness_init(&readiness);
    start_fixture_t fixture = {0};
    assert(host_sync(
               &readiness, 0U, false, &fixture) ==
           WALLPAPER_BLE_ADVERTISING_FAILED);
    assert(open_request(
               &readiness, 116U, false, &fixture) ==
           WALLPAPER_BLE_ADVERTISING_ACTIVE);
    bool was_active = false;
    assert(wallpaper_ble_transport_readiness_recovery_hold(
        &readiness, 116U, &was_active));
    assert(was_active);
    assert(wallpaper_ble_transport_readiness_status(
               &readiness, 116U) ==
           WALLPAPER_BLE_ADVERTISING_DEFERRED);
    assert(wallpaper_ble_transport_readiness_recovery_is_held(
        &readiness, 116U));
}

static void test_cancel_before_exact_hold_still_fences_generation(void)
{
    wallpaper_ble_transport_readiness_t readiness;
    wallpaper_ble_transport_readiness_init(&readiness);
    start_fixture_t fixture = {0};
    assert(host_sync(
               &readiness, 0U, false, &fixture) ==
           WALLPAPER_BLE_ADVERTISING_FAILED);
    assert(wallpaper_ble_transport_readiness_request(
               &readiness, 117U) ==
           WALLPAPER_BLE_ADVERTISING_DEFERRED);
    assert(wallpaper_ble_transport_readiness_cancel(
        &readiness, 117U));
    assert(wallpaper_ble_transport_readiness_recovery_hold(
               &readiness, 117U, NULL) ==
           WALLPAPER_BLE_RECOVERY_HOLD_EXACT);
    assert(wallpaper_ble_transport_readiness_recovery_is_held(
        &readiness, 117U));
    assert(wallpaper_ble_transport_readiness_request(
               &readiness, 118U) ==
           WALLPAPER_BLE_ADVERTISING_FAILED);
}

static void test_stale_hold_fail_closes_rollover_owner(void)
{
    wallpaper_ble_transport_readiness_t readiness;
    wallpaper_ble_transport_readiness_init(&readiness);
    start_fixture_t fixture = {
        .pause_commit_once = true,
    };
    assert(host_sync(
               &readiness, 0U, false, &fixture) ==
           WALLPAPER_BLE_ADVERTISING_FAILED);
    assert(wallpaper_ble_transport_readiness_request(
               &readiness, 118U) ==
           WALLPAPER_BLE_ADVERTISING_DEFERRED);
    assert(wallpaper_ble_transport_readiness_cancel(
        &readiness, 118U));
    assert(wallpaper_ble_transport_readiness_request(
               &readiness, 119U) ==
           WALLPAPER_BLE_ADVERTISING_DEFERRED);
    dispatch_thread_t rollover_owner = {
        .readiness = &readiness,
        .fixture = &fixture,
        .generation = 119U,
        .kind = DISPATCH_DIRECT,
    };
    pthread_t owner_thread;
    assert(pthread_create(
               &owner_thread, NULL, run_dispatch,
               &rollover_owner) == 0);
    while (!atomic_load_explicit(
               &fixture.commit_entered, memory_order_acquire)) {
    }

    assert(wallpaper_ble_transport_readiness_recovery_hold(
               &readiness, 118U, NULL) ==
           WALLPAPER_BLE_RECOVERY_HOLD_FAIL_CLOSED);
    atomic_store_explicit(
        &fixture.commit_release, true, memory_order_release);
    join_thread(owner_thread);
    assert(rollover_owner.result ==
           WALLPAPER_BLE_ADVERTISING_DEFERRED);
    assert(wallpaper_ble_transport_readiness_recovery_is_held(
        &readiness, 119U));
    assert(!wallpaper_ble_transport_readiness_recovery_release(
        &readiness, 118U));
    assert(atomic_load_explicit(
               &fixture.aborts, memory_order_relaxed) == 1U);
}

static void test_reset_resync_serializes_old_and_new_owner(void)
{
    wallpaper_ble_transport_readiness_t readiness;
    wallpaper_ble_transport_readiness_init(&readiness);
    start_fixture_t fixture = {0};
    assert(host_sync(
               &readiness, 0U, false, &fixture) ==
           WALLPAPER_BLE_ADVERTISING_FAILED);
    assert(wallpaper_ble_transport_readiness_request(
               &readiness, 109U) ==
           WALLPAPER_BLE_ADVERTISING_DEFERRED);
    fixture.block = true;
    dispatch_thread_t old_owner = {
        .readiness = &readiness,
        .fixture = &fixture,
        .generation = 109U,
        .kind = DISPATCH_DIRECT,
    };
    pthread_t old_owner_thread;
    assert(pthread_create(
               &old_owner_thread, NULL, run_dispatch,
               &old_owner) == 0);
    wait_entered(&fixture);

    wallpaper_ble_transport_readiness_host_reset(&readiness);
    assert(host_sync(
               &readiness, 109U, false, &fixture) ==
           WALLPAPER_BLE_ADVERTISING_DEFERRED);
    atomic_store_explicit(
        &fixture.release, true, memory_order_release);
    join_thread(old_owner_thread);

    assert(old_owner.result == WALLPAPER_BLE_ADVERTISING_ACTIVE);
    assert(atomic_load_explicit(
               &fixture.attempts, memory_order_relaxed) == 2U);
    assert(atomic_load_explicit(
               &fixture.aborts, memory_order_relaxed) == 1U);
    assert(atomic_load_explicit(
               &fixture.max_inflight, memory_order_relaxed) == 1U);
}

static void test_persistent_failure_rolls_back_request(void)
{
    wallpaper_ble_transport_readiness_t readiness;
    wallpaper_ble_transport_readiness_init(&readiness);
    start_fixture_t fixture = {
        .failures_before_success = UINT32_MAX,
    };
    assert(host_sync(
               &readiness, 0U, false, &fixture) ==
           WALLPAPER_BLE_ADVERTISING_FAILED);
    assert(open_request(
               &readiness, 105U, false, &fixture) ==
           WALLPAPER_BLE_ADVERTISING_FAILED);
    assert(atomic_load_explicit(
               &fixture.attempts, memory_order_relaxed) == 2U);
    assert(wallpaper_ble_transport_readiness_status(
               &readiness, 105U) ==
           WALLPAPER_BLE_ADVERTISING_FAILED);
    assert(dispatch(
               &readiness, 105U, false, &fixture) ==
           WALLPAPER_BLE_ADVERTISING_FAILED);
    assert(atomic_load_explicit(
               &fixture.attempts, memory_order_relaxed) == 2U);
}

static void test_stop_and_rollover_fail_closed(void)
{
    wallpaper_ble_transport_readiness_t readiness;
    wallpaper_ble_transport_readiness_init(&readiness);
    start_fixture_t fixture = {0};
    assert(host_sync(
               &readiness, 0U, false, &fixture) ==
           WALLPAPER_BLE_ADVERTISING_FAILED);
    assert(wallpaper_ble_transport_readiness_request(
               &readiness, 106U) ==
           WALLPAPER_BLE_ADVERTISING_DEFERRED);
    assert(wallpaper_ble_transport_readiness_cancel(
        &readiness, 106U));
    assert(wallpaper_ble_transport_readiness_request(
               &readiness, 107U) ==
           WALLPAPER_BLE_ADVERTISING_DEFERRED);
    assert(dispatch(
               &readiness, 106U, false, &fixture) ==
           WALLPAPER_BLE_ADVERTISING_FAILED);
    assert(dispatch(
               &readiness, 107U, false, &fixture) ==
           WALLPAPER_BLE_ADVERTISING_ACTIVE);
    assert(atomic_load_explicit(
               &fixture.attempts, memory_order_relaxed) == 1U);
}

static void test_inflight_stop_fences_rollover_until_owner_exits(void)
{
    wallpaper_ble_transport_readiness_t readiness;
    wallpaper_ble_transport_readiness_init(&readiness);
    start_fixture_t fixture = {0};
    assert(host_sync(
               &readiness, 0U, false, &fixture) ==
           WALLPAPER_BLE_ADVERTISING_FAILED);
    assert(wallpaper_ble_transport_readiness_request(
               &readiness, 110U) ==
           WALLPAPER_BLE_ADVERTISING_DEFERRED);
    fixture.block = true;
    dispatch_thread_t old_owner = {
        .readiness = &readiness,
        .fixture = &fixture,
        .generation = 110U,
        .kind = DISPATCH_DIRECT,
    };
    pthread_t old_owner_thread;
    assert(pthread_create(
               &old_owner_thread, NULL, run_dispatch,
               &old_owner) == 0);
    wait_entered(&fixture);
    assert(wallpaper_ble_transport_readiness_cancel(
        &readiness, 110U));
    assert(wallpaper_ble_transport_readiness_request(
               &readiness, 111U) ==
           WALLPAPER_BLE_ADVERTISING_FAILED);
    atomic_store_explicit(
        &fixture.release, true, memory_order_release);
    join_thread(old_owner_thread);
    assert(old_owner.result == WALLPAPER_BLE_ADVERTISING_FAILED);
    assert(atomic_load_explicit(
               &fixture.aborts, memory_order_relaxed) == 1U);

    fixture.block = false;
    assert(wallpaper_ble_transport_readiness_request(
               &readiness, 111U) ==
           WALLPAPER_BLE_ADVERTISING_DEFERRED);
    assert(dispatch(
               &readiness, 111U, false, &fixture) ==
           WALLPAPER_BLE_ADVERTISING_ACTIVE);
    assert(atomic_load_explicit(
               &fixture.max_inflight, memory_order_relaxed) == 1U);
}

static void test_stop_releases_owner_when_start_itself_fails(void)
{
    wallpaper_ble_transport_readiness_t readiness;
    wallpaper_ble_transport_readiness_init(&readiness);
    start_fixture_t fixture = {
        .failures_before_success = UINT32_MAX,
    };
    assert(host_sync(
               &readiness, 0U, false, &fixture) ==
           WALLPAPER_BLE_ADVERTISING_FAILED);
    assert(wallpaper_ble_transport_readiness_request(
               &readiness, 112U) ==
           WALLPAPER_BLE_ADVERTISING_DEFERRED);
    fixture.block = true;
    dispatch_thread_t old_owner = {
        .readiness = &readiness,
        .fixture = &fixture,
        .generation = 112U,
        .kind = DISPATCH_DIRECT,
    };
    pthread_t old_owner_thread;
    assert(pthread_create(
               &old_owner_thread, NULL, run_dispatch,
               &old_owner) == 0);
    wait_entered(&fixture);
    assert(wallpaper_ble_transport_readiness_cancel(
        &readiness, 112U));
    atomic_store_explicit(
        &fixture.release, true, memory_order_release);
    join_thread(old_owner_thread);
    assert(old_owner.result == WALLPAPER_BLE_ADVERTISING_FAILED);
    assert(atomic_load_explicit(
               &fixture.aborts, memory_order_relaxed) == 0U);

    fixture.block = false;
    fixture.failures_before_success = 1U;
    assert(wallpaper_ble_transport_readiness_request(
               &readiness, 113U) ==
           WALLPAPER_BLE_ADVERTISING_DEFERRED);
    assert(dispatch(
               &readiness, 113U, false, &fixture) ==
           WALLPAPER_BLE_ADVERTISING_ACTIVE);
}

int main(void)
{
    test_ready_before_open_has_no_shadow_window();
    test_sync_claimed_then_open_is_accepted();
    test_open_claimed_then_concurrent_sync_is_accepted();
    test_deferred_not_ready_starts_on_sync();
    test_sync_while_recovery_held_starts_on_release_edge();
    test_ready_publication_and_recovery_release_do_not_lose_edge();
    test_recovery_hold_wins_before_active_commit();
    test_recovery_hold_atomically_revokes_active();
    test_cancel_before_exact_hold_still_fences_generation();
    test_stale_hold_fail_closes_rollover_owner();
    test_reset_resync_serializes_old_and_new_owner();
    test_persistent_failure_rolls_back_request();
    test_stop_and_rollover_fail_closed();
    test_inflight_stop_fences_rollover_until_owner_exits();
    test_stop_releases_owner_when_start_itself_fails();
    puts(
        "WALLPAPER_BLE_TRANSPORT_READINESS_OK "
        "shadow=removed claimed=accepted active=accepted "
        "deferred=sync-start persistent=rolled-back "
        "start=single-owner recovery-hold=atomic "
        "rollover=fail-closed");
    return 0;
}
