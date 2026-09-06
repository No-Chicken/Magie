#ifndef EEBADGE_WALLPAPER_REBIND_SESSION_H
#define EEBADGE_WALLPAPER_REBIND_SESSION_H

#include <stdbool.h>
#include <stdint.h>

#include "wallpaper_owner_store.h"
#include "wallpaper_rebind_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint64_t session_epoch;
    uint64_t connection_incarnation;
    uint32_t transport_generation;
    uint16_t connection_handle;
    wallpaper_owner_identity_t peer;
} wallpaper_rebind_candidate_t;

typedef enum {
    WALLPAPER_REBIND_DECISION_NO_CHANGE = 0,
    WALLPAPER_REBIND_DECISION_ARM,
    WALLPAPER_REBIND_DECISION_CANCEL,
    WALLPAPER_REBIND_DECISION_EXPIRE,
    WALLPAPER_REBIND_DECISION_ACCEPT_SECURITY,
    WALLPAPER_REBIND_DECISION_REJECT_SECURITY,
} wallpaper_rebind_decision_t;

typedef struct {
    wallpaper_rebind_candidate_t candidate;
    uint8_t nonce[WALLPAPER_REBIND_NONCE_BYTES];
    uint32_t passkey;
    uint64_t accepted_at_ms;
    uint64_t deadline_ms;
    wallpaper_rebind_state_t state;
    wallpaper_rebind_candidate_t identity_collision_candidate;
    bool identity_resolved;
    bool identity_collision_pending;
    bool active;
} wallpaper_rebind_session_t;

void wallpaper_rebind_session_init(wallpaper_rebind_session_t *session);
wallpaper_rebind_decision_t wallpaper_rebind_session_request(
    wallpaper_rebind_session_t *session,
    const wallpaper_rebind_candidate_t *candidate,
    const wallpaper_rebind_request_t *request,
    uint32_t passkey, uint64_t now_ms,
    wallpaper_rebind_status_t *status);
wallpaper_rebind_decision_t wallpaper_rebind_session_security(
    wallpaper_rebind_session_t *session,
    const wallpaper_rebind_candidate_t *candidate,
    wallpaper_owner_security_t security, uint64_t now_ms,
    wallpaper_rebind_status_t *status);
bool wallpaper_rebind_session_matches_active(
    const wallpaper_rebind_session_t *session,
    const wallpaper_rebind_candidate_t *candidate,
    uint64_t now_ms);
bool wallpaper_rebind_session_resolve_identity(
    wallpaper_rebind_session_t *session,
    const wallpaper_rebind_candidate_t *resolved_candidate,
    uint64_t now_ms);
bool wallpaper_rebind_session_hold_identity_collision(
    wallpaper_rebind_session_t *session,
    const wallpaper_rebind_candidate_t *resolved_candidate,
    uint64_t now_ms);
bool wallpaper_rebind_session_matches_identity_collision(
    const wallpaper_rebind_session_t *session,
    const wallpaper_rebind_candidate_t *candidate);
wallpaper_rebind_decision_t wallpaper_rebind_session_poll(
    wallpaper_rebind_session_t *session, uint64_t now_ms,
    wallpaper_rebind_status_t *status);
wallpaper_rebind_decision_t wallpaper_rebind_session_disconnect(
    wallpaper_rebind_session_t *session,
    const wallpaper_rebind_candidate_t *candidate,
    wallpaper_rebind_status_t *status);
uint16_t wallpaper_rebind_session_remaining_seconds(
    const wallpaper_rebind_session_t *session, uint64_t now_ms);
void wallpaper_rebind_session_finish(
    wallpaper_rebind_session_t *session,
    wallpaper_rebind_state_t state,
    wallpaper_rebind_error_t error,
    wallpaper_rebind_status_t *status);

#ifdef __cplusplus
}
#endif

#endif
