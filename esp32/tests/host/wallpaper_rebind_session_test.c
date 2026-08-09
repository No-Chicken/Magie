#include "wallpaper_rebind_session.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static const wallpaper_rebind_candidate_t CANDIDATE_A = {
    .session_epoch = UINT64_C(11),
    .connection_incarnation = UINT64_C(101),
    .transport_generation = 1001U,
    .connection_handle = 17U,
    .peer = {.bytes = {1U, 2U, 3U}, .length = 3U},
};

static const wallpaper_rebind_candidate_t CANDIDATE_B = {
    .session_epoch = UINT64_C(12),
    .connection_incarnation = UINT64_C(102),
    .transport_generation = 1002U,
    .connection_handle = 18U,
    .peer = {.bytes = {4U, 5U, 6U}, .length = 3U},
};

static const wallpaper_rebind_request_t REQUEST_A = {
    .opcode = WALLPAPER_REBIND_OPCODE_REQUEST,
    .nonce = {1U, 1U, 1U, 1U, 1U, 1U, 1U, 1U,
              1U, 1U, 1U, 1U, 1U, 1U, 1U, 1U},
};

static const wallpaper_rebind_request_t REQUEST_B = {
    .opcode = WALLPAPER_REBIND_OPCODE_REQUEST,
    .nonce = {2U, 2U, 2U, 2U, 2U, 2U, 2U, 2U,
              2U, 2U, 2U, 2U, 2U, 2U, 2U, 2U},
};

static const wallpaper_rebind_request_t CANCEL_A = {
    .opcode = WALLPAPER_REBIND_OPCODE_CANCEL,
    .nonce = {1U, 1U, 1U, 1U, 1U, 1U, 1U, 1U,
              1U, 1U, 1U, 1U, 1U, 1U, 1U, 1U},
};

typedef struct {
    const wallpaper_rebind_candidate_t *candidate;
    const wallpaper_rebind_request_t *request;
} rebind_fixture_t;

static const rebind_fixture_t FIXTURES[] = {
    {.candidate = &CANDIDATE_A, .request = &REQUEST_A},
    {.candidate = &CANDIDATE_B, .request = &REQUEST_B},
};

static wallpaper_rebind_request_t cancel_b(void)
{
    wallpaper_rebind_request_t request = REQUEST_B;
    request.opcode = WALLPAPER_REBIND_OPCODE_CANCEL;
    return request;
}

static void arm(wallpaper_rebind_session_t *session,
                wallpaper_rebind_status_t *status, uint32_t passkey,
                uint64_t now_ms)
{
    assert(wallpaper_rebind_session_request(
               session, &CANDIDATE_A, &REQUEST_A, passkey, now_ms, status) ==
           WALLPAPER_REBIND_DECISION_ARM);
}

static void test_deadline_boundary(void)
{
    wallpaper_rebind_session_t session;
    wallpaper_rebind_status_t status;
    wallpaper_rebind_session_init(&session);

    arm(&session, &status, 4207U, 1000U);
    assert(status.remaining_seconds == 30U);
    assert(wallpaper_rebind_session_poll(&session, 30999U, &status) ==
           WALLPAPER_REBIND_DECISION_NO_CHANGE);
    assert(status.state == WALLPAPER_REBIND_STATE_ARMED);
    assert(status.remaining_seconds == 1U);
    assert(wallpaper_rebind_session_poll(&session, 31000U, &status) ==
           WALLPAPER_REBIND_DECISION_EXPIRE);
    assert(status.state == WALLPAPER_REBIND_STATE_EXPIRED);
    assert(status.remaining_seconds == 0U);
    assert(!session.active);
}

static void test_expired_events_do_not_rearm_or_cancel(void)
{
    wallpaper_rebind_session_t session;
    wallpaper_rebind_status_t status;
    wallpaper_owner_security_t security = {
        .encrypted = true,
        .authenticated = true,
        .bonded = true,
        .secure_connections = true,
    };

    wallpaper_rebind_session_init(&session);
    arm(&session, &status, 4207U, 1000U);
    assert(wallpaper_rebind_session_request(
               &session, FIXTURES[0].candidate, FIXTURES[0].request,
               4207U, 31000U, &status) == WALLPAPER_REBIND_DECISION_EXPIRE);
    assert(!session.active);

    wallpaper_rebind_session_init(&session);
    arm(&session, &status, 4207U, 1000U);
    assert(wallpaper_rebind_session_request(
               &session, FIXTURES[0].candidate, &CANCEL_A,
               0U, 31000U, &status) == WALLPAPER_REBIND_DECISION_EXPIRE);
    assert(!session.active);

    wallpaper_rebind_session_init(&session);
    arm(&session, &status, 4207U, 1000U);
    assert(wallpaper_rebind_session_security(
               &session, FIXTURES[0].candidate, security, 31000U, &status) ==
           WALLPAPER_REBIND_DECISION_EXPIRE);
    assert(!session.active);
}

static void test_passkey_bounds_and_deadline_overflow(void)
{
    wallpaper_rebind_session_t session;
    wallpaper_rebind_status_t status;

    wallpaper_rebind_session_init(&session);
    arm(&session, &status, 0U, 100U);
    assert(session.passkey == 0U);
    wallpaper_rebind_session_finish(
        &session, WALLPAPER_REBIND_STATE_CANCELED,
        WALLPAPER_REBIND_ERROR_NONE, &status);

    wallpaper_rebind_session_init(&session);
    arm(&session, &status, 999999U, 100U);
    assert(session.passkey == 999999U);
    wallpaper_rebind_session_finish(
        &session, WALLPAPER_REBIND_STATE_CANCELED,
        WALLPAPER_REBIND_ERROR_NONE, &status);

    wallpaper_rebind_session_init(&session);
    assert(wallpaper_rebind_session_request(
               &session, &CANDIDATE_A, &REQUEST_A, 1000000U, 100U, &status) ==
           WALLPAPER_REBIND_DECISION_NO_CHANGE);
    assert(!session.active);
    assert(status.error == WALLPAPER_REBIND_ERROR_INTERNAL);
    assert(wallpaper_rebind_session_request(
               &session, &CANDIDATE_A, &REQUEST_A, 1U,
               UINT64_MAX - WALLPAPER_REBIND_WINDOW_MS + 1U, &status) ==
           WALLPAPER_REBIND_DECISION_NO_CHANGE);
    assert(!session.active);
    assert(status.error == WALLPAPER_REBIND_ERROR_INTERNAL);
}

static void test_retries_busy_and_cancel(void)
{
    wallpaper_rebind_session_t session;
    wallpaper_rebind_status_t status;
    const wallpaper_rebind_request_t cancel_request_b = cancel_b();
    wallpaper_rebind_session_init(&session);
    arm(&session, &status, 4207U, 1000U);
    const uint64_t deadline = session.deadline_ms;

    assert(wallpaper_rebind_session_request(
               &session, &CANDIDATE_A, &REQUEST_A, 7777U, 2000U, &status) ==
           WALLPAPER_REBIND_DECISION_NO_CHANGE);
    assert(session.deadline_ms == deadline);
    assert(session.passkey == 4207U);
    assert(status.state == WALLPAPER_REBIND_STATE_ARMED);
    assert(wallpaper_rebind_session_request(
               &session, &CANDIDATE_A, &REQUEST_B, 7777U, 2000U, &status) ==
           WALLPAPER_REBIND_DECISION_NO_CHANGE);
    assert(status.state == WALLPAPER_REBIND_STATE_BUSY);
    assert(status.error == WALLPAPER_REBIND_ERROR_BUSY);
    assert(session.deadline_ms == deadline);

    assert(wallpaper_rebind_session_request(
               &session, &CANDIDATE_B, &cancel_request_b, 0U, 2000U, &status) ==
           WALLPAPER_REBIND_DECISION_NO_CHANGE);
    assert(session.active);
    assert(status.state == WALLPAPER_REBIND_STATE_ARMED);
    assert(wallpaper_rebind_session_request(
               &session, &CANDIDATE_A, &CANCEL_A, 0U, 2000U, &status) ==
           WALLPAPER_REBIND_DECISION_CANCEL);
    assert(status.state == WALLPAPER_REBIND_STATE_CANCELED);
    assert(!session.active);
    assert(session.passkey == 0U);
}

static void test_security_and_stale_callbacks_fail_closed(void)
{
    wallpaper_rebind_session_t session;
    wallpaper_rebind_status_t status;
    wallpaper_owner_security_t secure = {
        .encrypted = true,
        .authenticated = true,
        .bonded = true,
        .secure_connections = true,
    };
    wallpaper_owner_security_t encrypted_only = secure;
    wallpaper_owner_security_t bonded_without_sc = secure;
    wallpaper_rebind_candidate_t stale = CANDIDATE_A;
    wallpaper_rebind_session_init(&session);
    arm(&session, &status, 4207U, 1000U);

    encrypted_only.authenticated = false;
    assert(wallpaper_rebind_session_security(
               &session, &CANDIDATE_A, encrypted_only, 2000U, &status) ==
           WALLPAPER_REBIND_DECISION_REJECT_SECURITY);
    assert(session.active);
    bonded_without_sc.secure_connections = false;
    assert(wallpaper_rebind_session_security(
               &session, &CANDIDATE_A, bonded_without_sc, 2000U, &status) ==
           WALLPAPER_REBIND_DECISION_REJECT_SECURITY);
    assert(session.active);
    assert(wallpaper_rebind_session_security(
               &session, &CANDIDATE_A, secure, 2000U, &status) ==
           WALLPAPER_REBIND_DECISION_ACCEPT_SECURITY);
    assert(session.active);

    stale.session_epoch++;
    assert(!wallpaper_rebind_session_matches_active(&session, &stale, 2000U));
    stale = CANDIDATE_A;
    stale.transport_generation++;
    assert(!wallpaper_rebind_session_matches_active(&session, &stale, 2000U));
    stale = CANDIDATE_A;
    stale.connection_incarnation++;
    assert(!wallpaper_rebind_session_matches_active(&session, &stale, 2000U));
    stale = CANDIDATE_A;
    stale.connection_handle++;
    assert(!wallpaper_rebind_session_matches_active(&session, &stale, 2000U));
    stale = CANDIDATE_A;
    stale.peer.bytes[0]++;
    assert(!wallpaper_rebind_session_matches_active(&session, &stale, 2000U));
    assert(!wallpaper_rebind_session_matches_active(
        &session, &CANDIDATE_A, session.deadline_ms));
}

static void test_identity_resolution_updates_active_candidate_once(void)
{
    wallpaper_rebind_session_t session;
    wallpaper_rebind_status_t status;
    wallpaper_rebind_candidate_t resolved = CANDIDATE_A;
    resolved.peer = CANDIDATE_B.peer;
    wallpaper_rebind_session_init(&session);
    arm(&session, &status, 4207U, 1000U);
    const uint64_t deadline = session.deadline_ms;

    assert(wallpaper_rebind_session_resolve_identity(
        &session, &resolved, 2000U));
    assert(session.identity_resolved);
    assert(session.deadline_ms == deadline);
    assert(session.passkey == 4207U);
    assert(memcmp(session.nonce, REQUEST_A.nonce,
                  sizeof(session.nonce)) == 0);
    assert(!wallpaper_rebind_session_matches_active(
        &session, &CANDIDATE_A, 2000U));
    assert(wallpaper_rebind_session_matches_active(
        &session, &resolved, 2000U));

    assert(wallpaper_rebind_session_resolve_identity(
        &session, &resolved, 3000U));
    wallpaper_rebind_candidate_t second = resolved;
    ++second.peer.bytes[0];
    assert(!wallpaper_rebind_session_resolve_identity(
        &session, &second, 3000U));
    assert(wallpaper_rebind_session_matches_active(
        &session, &resolved, 3000U));
}

static void test_identity_resolution_rejects_stale_invalid_and_expired(void)
{
    wallpaper_rebind_session_t session;
    wallpaper_rebind_status_t status;
    wallpaper_rebind_candidate_t resolved = CANDIDATE_A;
    resolved.peer = CANDIDATE_B.peer;
    wallpaper_rebind_session_init(&session);
    arm(&session, &status, 4207U, 1000U);

    wallpaper_rebind_candidate_t stale = resolved;
    ++stale.session_epoch;
    assert(!wallpaper_rebind_session_resolve_identity(
        &session, &stale, 2000U));
    stale = resolved;
    ++stale.transport_generation;
    assert(!wallpaper_rebind_session_resolve_identity(
        &session, &stale, 2000U));
    stale = resolved;
    ++stale.connection_incarnation;
    assert(!wallpaper_rebind_session_resolve_identity(
        &session, &stale, 2000U));
    stale = resolved;
    ++stale.connection_handle;
    assert(!wallpaper_rebind_session_resolve_identity(
        &session, &stale, 2000U));
    stale = resolved;
    stale.peer.length = 0U;
    assert(!wallpaper_rebind_session_resolve_identity(
        &session, &stale, 2000U));
    assert(!wallpaper_rebind_session_resolve_identity(
        &session, &resolved, session.deadline_ms));
    assert(!session.identity_resolved);
    assert(wallpaper_rebind_session_matches_active(
        &session, &CANDIDATE_A, 2000U));
}

static void test_identity_collision_is_held_without_migrating_active_candidate(void)
{
    wallpaper_rebind_session_t session;
    wallpaper_rebind_status_t status;
    wallpaper_rebind_candidate_t resolved = CANDIDATE_A;
    resolved.peer = CANDIDATE_B.peer;
    wallpaper_rebind_session_init(&session);
    arm(&session, &status, 4207U, 1000U);
    const uint64_t deadline = session.deadline_ms;

    assert(wallpaper_rebind_session_hold_identity_collision(
        &session, &resolved, 2000U));
    assert(session.identity_collision_pending);
    assert(session.deadline_ms == deadline);
    assert(session.passkey == 4207U);
    assert(wallpaper_rebind_session_matches_active(
        &session, &CANDIDATE_A, 2000U));
    assert(!wallpaper_rebind_session_matches_active(
        &session, &resolved, 2000U));
    assert(wallpaper_rebind_session_matches_identity_collision(
        &session, &resolved));

    assert(wallpaper_rebind_session_hold_identity_collision(
        &session, &resolved, 3000U));
    wallpaper_rebind_candidate_t second = resolved;
    ++second.peer.bytes[0];
    assert(!wallpaper_rebind_session_hold_identity_collision(
        &session, &second, 3000U));
    wallpaper_rebind_candidate_t stale = resolved;
    ++stale.connection_incarnation;
    assert(!wallpaper_rebind_session_hold_identity_collision(
        &session, &stale, 3000U));
    assert(!wallpaper_rebind_session_matches_identity_collision(
        &session, &second));

    wallpaper_rebind_session_finish(
        &session, WALLPAPER_REBIND_STATE_ERROR,
        WALLPAPER_REBIND_ERROR_SECURITY_FAILED, &status);
    assert(!session.identity_collision_pending);
    assert(!wallpaper_rebind_session_matches_identity_collision(
        &session, &resolved));

    wallpaper_rebind_session_init(&session);
    arm(&session, &status, 4207U, 1000U);
    assert(!wallpaper_rebind_session_hold_identity_collision(
        &session, &resolved, session.deadline_ms));
    assert(!session.identity_collision_pending);
}

static void test_disconnect_and_terminal_clearing(void)
{
    wallpaper_rebind_session_t session;
    wallpaper_rebind_status_t status;
    wallpaper_rebind_session_init(&session);
    arm(&session, &status, 4207U, 1000U);
    assert(wallpaper_rebind_session_disconnect(
               &session, &CANDIDATE_B, &status) ==
           WALLPAPER_REBIND_DECISION_NO_CHANGE);
    assert(session.active);
    assert(wallpaper_rebind_session_disconnect(
               &session, &CANDIDATE_A, &status) ==
           WALLPAPER_REBIND_DECISION_CANCEL);
    assert(status.state == WALLPAPER_REBIND_STATE_CANCELED);
    assert(!session.active);

    wallpaper_rebind_session_init(&session);
    arm(&session, &status, 4207U, 1000U);
    wallpaper_rebind_candidate_t resolved = CANDIDATE_A;
    resolved.peer = CANDIDATE_B.peer;
    assert(wallpaper_rebind_session_resolve_identity(
        &session, &resolved, 2000U));
    wallpaper_rebind_session_finish(
        &session, WALLPAPER_REBIND_STATE_SUCCEEDED,
        WALLPAPER_REBIND_ERROR_NONE, &status);
    assert(status.state == WALLPAPER_REBIND_STATE_SUCCEEDED);
    assert(!session.active);
    assert(!session.identity_resolved);
    assert(session.passkey == 0U);
    assert(!wallpaper_rebind_session_matches_active(
        &session, &CANDIDATE_A, 2000U));
}

int main(void)
{
    test_deadline_boundary();
    test_expired_events_do_not_rearm_or_cancel();
    test_passkey_bounds_and_deadline_overflow();
    test_retries_busy_and_cancel();
    test_security_and_stale_callbacks_fail_closed();
    test_identity_resolution_updates_active_candidate_once();
    test_identity_resolution_rejects_stale_invalid_and_expired();
    test_identity_collision_is_held_without_migrating_active_candidate();
    test_disconnect_and_terminal_clearing();
    puts("WALLPAPER_REBIND_SESSION_TESTS_OK");
    return 0;
}
