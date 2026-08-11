#include "wallpaper_rebind_session.h"

#include <limits.h>
#include <string.h>

#define WALLPAPER_REBIND_MAX_PASSKEY 999999U
#define WALLPAPER_REBIND_MAX_REMAINING_SECONDS 30U

static bool identity_valid(const wallpaper_owner_identity_t *identity)
{
    return identity != NULL && identity->length > 0U &&
           identity->length <= WALLPAPER_OWNER_ID_MAX_BYTES;
}

static bool candidate_valid(const wallpaper_rebind_candidate_t *candidate)
{
    return candidate != NULL && identity_valid(&candidate->peer);
}

static bool candidates_equal(const wallpaper_rebind_candidate_t *left,
                             const wallpaper_rebind_candidate_t *right)
{
    return candidate_valid(left) && candidate_valid(right) &&
           left->session_epoch == right->session_epoch &&
           left->connection_incarnation == right->connection_incarnation &&
           left->transport_generation == right->transport_generation &&
           left->connection_handle == right->connection_handle &&
           left->peer.length == right->peer.length &&
           memcmp(left->peer.bytes, right->peer.bytes, left->peer.length) == 0;
}

static bool candidate_stamps_equal(
    const wallpaper_rebind_candidate_t *left,
    const wallpaper_rebind_candidate_t *right)
{
    return candidate_valid(left) && candidate_valid(right) &&
           left->session_epoch == right->session_epoch &&
           left->connection_incarnation == right->connection_incarnation &&
           left->transport_generation == right->transport_generation &&
           left->connection_handle == right->connection_handle;
}

static bool nonce_is_zero(const uint8_t nonce[WALLPAPER_REBIND_NONCE_BYTES])
{
    uint8_t combined = 0U;
    for (size_t index = 0U; index < WALLPAPER_REBIND_NONCE_BYTES; ++index) {
        combined |= nonce[index];
    }
    return combined == 0U;
}

static bool security_valid(wallpaper_owner_security_t security)
{
    return security.encrypted && security.authenticated && security.bonded &&
           security.secure_connections;
}

static void write_status(wallpaper_rebind_status_t *status,
                         wallpaper_rebind_state_t state,
                         wallpaper_rebind_error_t error,
                         uint16_t remaining_seconds,
                         const uint8_t nonce[WALLPAPER_REBIND_NONCE_BYTES])
{
    if (status == NULL) {
        return;
    }
    status->state = state;
    status->error = error;
    status->remaining_seconds = remaining_seconds;
    if (nonce == NULL) {
        memset(status->nonce, 0, sizeof(status->nonce));
        return;
    }
    memcpy(status->nonce, nonce, sizeof(status->nonce));
}

static void write_current_status(const wallpaper_rebind_session_t *session,
                                 uint64_t now_ms,
                                 wallpaper_rebind_status_t *status)
{
    if (session == NULL) {
        write_status(status, WALLPAPER_REBIND_STATE_IDLE,
                     WALLPAPER_REBIND_ERROR_INTERNAL, 0U, NULL);
        return;
    }
    write_status(status, session->state, WALLPAPER_REBIND_ERROR_NONE,
                 wallpaper_rebind_session_remaining_seconds(session, now_ms),
                 session->nonce);
}

static void clear_active_fields(wallpaper_rebind_session_t *session)
{
    memset(&session->candidate, 0, sizeof(session->candidate));
    memset(&session->identity_collision_candidate, 0,
           sizeof(session->identity_collision_candidate));
    memset(session->nonce, 0, sizeof(session->nonce));
    session->passkey = 0U;
    session->accepted_at_ms = 0U;
    session->deadline_ms = 0U;
    session->identity_resolved = false;
    session->identity_collision_pending = false;
    session->active = false;
}

static wallpaper_rebind_decision_t expire(wallpaper_rebind_session_t *session,
                                           wallpaper_rebind_status_t *status)
{
    wallpaper_rebind_session_finish(session, WALLPAPER_REBIND_STATE_EXPIRED,
                                    WALLPAPER_REBIND_ERROR_EXPIRED, status);
    return WALLPAPER_REBIND_DECISION_EXPIRE;
}

void wallpaper_rebind_session_init(wallpaper_rebind_session_t *session)
{
    if (session == NULL) {
        return;
    }
    memset(session, 0, sizeof(*session));
    session->state = WALLPAPER_REBIND_STATE_IDLE;
}

uint16_t wallpaper_rebind_session_remaining_seconds(
    const wallpaper_rebind_session_t *session, uint64_t now_ms)
{
    if (session == NULL || !session->active || now_ms >= session->deadline_ms) {
        return 0U;
    }

    uint64_t remaining_ms = session->deadline_ms - now_ms;
    uint64_t remaining_seconds = (remaining_ms + 999U) / 1000U;
    if (remaining_seconds > WALLPAPER_REBIND_MAX_REMAINING_SECONDS) {
        return WALLPAPER_REBIND_MAX_REMAINING_SECONDS;
    }
    return (uint16_t)remaining_seconds;
}

bool wallpaper_rebind_session_matches_active(
    const wallpaper_rebind_session_t *session,
    const wallpaper_rebind_candidate_t *candidate,
    uint64_t now_ms)
{
    return session != NULL && session->active && now_ms < session->deadline_ms &&
           candidates_equal(&session->candidate, candidate);
}

bool wallpaper_rebind_session_resolve_identity(
    wallpaper_rebind_session_t *session,
    const wallpaper_rebind_candidate_t *resolved_candidate,
    uint64_t now_ms)
{
    if (session == NULL || !session->active ||
        session->identity_collision_pending ||
        now_ms >= session->deadline_ms ||
        !candidate_stamps_equal(
            &session->candidate, resolved_candidate)) {
        return false;
    }
    if (session->identity_resolved) {
        return candidates_equal(
            &session->candidate, resolved_candidate);
    }
    session->candidate = *resolved_candidate;
    session->identity_resolved = true;
    return true;
}

bool wallpaper_rebind_session_hold_identity_collision(
    wallpaper_rebind_session_t *session,
    const wallpaper_rebind_candidate_t *resolved_candidate,
    uint64_t now_ms)
{
    if (session == NULL || !session->active || session->identity_resolved ||
        now_ms >= session->deadline_ms ||
        !candidate_stamps_equal(&session->candidate, resolved_candidate)) {
        return false;
    }
    if (session->identity_collision_pending) {
        return candidates_equal(
            &session->identity_collision_candidate, resolved_candidate);
    }
    session->identity_collision_candidate = *resolved_candidate;
    session->identity_collision_pending = true;
    return true;
}

bool wallpaper_rebind_session_matches_identity_collision(
    const wallpaper_rebind_session_t *session,
    const wallpaper_rebind_candidate_t *candidate)
{
    return session != NULL && session->active &&
           session->identity_collision_pending &&
           candidates_equal(&session->identity_collision_candidate, candidate);
}

void wallpaper_rebind_session_finish(
    wallpaper_rebind_session_t *session,
    wallpaper_rebind_state_t state,
    wallpaper_rebind_error_t error,
    wallpaper_rebind_status_t *status)
{
    uint8_t nonce[WALLPAPER_REBIND_NONCE_BYTES] = {0};
    if (session == NULL) {
        write_status(status, WALLPAPER_REBIND_STATE_ERROR,
                     WALLPAPER_REBIND_ERROR_INTERNAL, 0U, nonce);
        return;
    }
    memcpy(nonce, session->nonce, sizeof(nonce));
    session->state = state;
    clear_active_fields(session);
    write_status(status, state, error, 0U, nonce);
}

wallpaper_rebind_decision_t wallpaper_rebind_session_poll(
    wallpaper_rebind_session_t *session, uint64_t now_ms,
    wallpaper_rebind_status_t *status)
{
    if (session == NULL) {
        write_current_status(NULL, now_ms, status);
        return WALLPAPER_REBIND_DECISION_NO_CHANGE;
    }
    if (session->active && now_ms >= session->deadline_ms) {
        return expire(session, status);
    }
    write_current_status(session, now_ms, status);
    return WALLPAPER_REBIND_DECISION_NO_CHANGE;
}

wallpaper_rebind_decision_t wallpaper_rebind_session_request(
    wallpaper_rebind_session_t *session,
    const wallpaper_rebind_candidate_t *candidate,
    const wallpaper_rebind_request_t *request,
    uint32_t passkey, uint64_t now_ms,
    wallpaper_rebind_status_t *status)
{
    if (session == NULL) {
        write_current_status(NULL, now_ms, status);
        return WALLPAPER_REBIND_DECISION_NO_CHANGE;
    }
    if (session->active && now_ms >= session->deadline_ms) {
        return expire(session, status);
    }
    if (candidate == NULL || request == NULL || !candidate_valid(candidate)) {
        write_status(status, session->state, WALLPAPER_REBIND_ERROR_INTERNAL,
                     wallpaper_rebind_session_remaining_seconds(session, now_ms),
                     session->nonce);
        return WALLPAPER_REBIND_DECISION_NO_CHANGE;
    }
    if (request->opcode == WALLPAPER_REBIND_OPCODE_CANCEL) {
        if (wallpaper_rebind_session_matches_active(session, candidate, now_ms) &&
            memcmp(session->nonce, request->nonce, sizeof(session->nonce)) == 0) {
            wallpaper_rebind_session_finish(
                session, WALLPAPER_REBIND_STATE_CANCELED,
                WALLPAPER_REBIND_ERROR_NONE, status);
            return WALLPAPER_REBIND_DECISION_CANCEL;
        }
        write_current_status(session, now_ms, status);
        return WALLPAPER_REBIND_DECISION_NO_CHANGE;
    }
    if (request->opcode != WALLPAPER_REBIND_OPCODE_REQUEST ||
        nonce_is_zero(request->nonce)) {
        write_status(status, session->state,
                     request->opcode == WALLPAPER_REBIND_OPCODE_REQUEST
                         ? WALLPAPER_REBIND_ERROR_INVALID_NONCE
                         : WALLPAPER_REBIND_ERROR_BAD_FORMAT,
                     wallpaper_rebind_session_remaining_seconds(session, now_ms),
                     request->nonce);
        return WALLPAPER_REBIND_DECISION_NO_CHANGE;
    }
    if (session->active) {
        if (candidates_equal(&session->candidate, candidate) &&
            memcmp(session->nonce, request->nonce, sizeof(session->nonce)) == 0) {
            write_current_status(session, now_ms, status);
            return WALLPAPER_REBIND_DECISION_NO_CHANGE;
        }
        write_status(status, WALLPAPER_REBIND_STATE_BUSY,
                     WALLPAPER_REBIND_ERROR_BUSY,
                     wallpaper_rebind_session_remaining_seconds(session, now_ms),
                     request->nonce);
        return WALLPAPER_REBIND_DECISION_NO_CHANGE;
    }
    if (passkey > WALLPAPER_REBIND_MAX_PASSKEY ||
        now_ms > UINT64_MAX - WALLPAPER_REBIND_WINDOW_MS) {
        write_status(status, session->state, WALLPAPER_REBIND_ERROR_INTERNAL,
                     0U, request->nonce);
        return WALLPAPER_REBIND_DECISION_NO_CHANGE;
    }

    session->candidate = *candidate;
    memcpy(session->nonce, request->nonce, sizeof(session->nonce));
    session->passkey = passkey;
    session->accepted_at_ms = now_ms;
    session->deadline_ms = now_ms + WALLPAPER_REBIND_WINDOW_MS;
    session->state = WALLPAPER_REBIND_STATE_ARMED;
    session->identity_resolved = false;
    session->identity_collision_pending = false;
    memset(&session->identity_collision_candidate, 0,
           sizeof(session->identity_collision_candidate));
    session->active = true;
    write_current_status(session, now_ms, status);
    return WALLPAPER_REBIND_DECISION_ARM;
}

wallpaper_rebind_decision_t wallpaper_rebind_session_security(
    wallpaper_rebind_session_t *session,
    const wallpaper_rebind_candidate_t *candidate,
    wallpaper_owner_security_t security, uint64_t now_ms,
    wallpaper_rebind_status_t *status)
{
    if (session == NULL) {
        write_current_status(NULL, now_ms, status);
        return WALLPAPER_REBIND_DECISION_REJECT_SECURITY;
    }
    if (session->active && now_ms >= session->deadline_ms) {
        return expire(session, status);
    }
    if (!wallpaper_rebind_session_matches_active(session, candidate, now_ms)) {
        write_current_status(session, now_ms, status);
        return WALLPAPER_REBIND_DECISION_REJECT_SECURITY;
    }
    if (!security_valid(security)) {
        write_status(status, WALLPAPER_REBIND_STATE_ERROR,
                     WALLPAPER_REBIND_ERROR_SECURITY_FAILED,
                     wallpaper_rebind_session_remaining_seconds(session, now_ms),
                     session->nonce);
        return WALLPAPER_REBIND_DECISION_REJECT_SECURITY;
    }
    write_current_status(session, now_ms, status);
    return WALLPAPER_REBIND_DECISION_ACCEPT_SECURITY;
}

wallpaper_rebind_decision_t wallpaper_rebind_session_disconnect(
    wallpaper_rebind_session_t *session,
    const wallpaper_rebind_candidate_t *candidate,
    wallpaper_rebind_status_t *status)
{
    if (session == NULL || candidate == NULL ||
        !candidates_equal(&session->candidate, candidate) || !session->active) {
        if (session == NULL) {
            write_current_status(NULL, 0U, status);
        } else {
            write_current_status(session, 0U, status);
        }
        return WALLPAPER_REBIND_DECISION_NO_CHANGE;
    }
    wallpaper_rebind_session_finish(session, WALLPAPER_REBIND_STATE_CANCELED,
                                    WALLPAPER_REBIND_ERROR_NONE, status);
    return WALLPAPER_REBIND_DECISION_CANCEL;
}
