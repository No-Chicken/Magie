#ifndef EEBADGE_WALLPAPER_REBIND_SERVICE_H
#define EEBADGE_WALLPAPER_REBIND_SERVICE_H

#include <stdbool.h>
#include <stdint.h>

#include "wallpaper_rebind_journal.h"
#include "wallpaper_rebind_session.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    WALLPAPER_REBIND_AUTHORIZE_RUNTIME_CONNECTION = 0,
    WALLPAPER_REBIND_AUTHORIZE_BOOT_FORWARD = 1,
} wallpaper_rebind_authorize_context_t;

typedef struct {
    bool (*snapshot_owner_bond)(
        void *ctx, wallpaper_owner_identity_t owner,
        wallpaper_rebind_journal_record_t *snapshot);
    bool (*delete_identity_bond)(
        void *ctx, wallpaper_owner_identity_t identity);
    bool (*restore_snapshot)(
        void *ctx, const wallpaper_rebind_journal_record_t *snapshot);
    bool (*candidate_bond_exists)(
        void *ctx, wallpaper_owner_identity_t identity);
    bool (*authorize_candidate)(
        void *ctx, wallpaper_owner_identity_t identity,
        wallpaper_rebind_authorize_context_t context);
    bool (*deauthorize_candidate)(
        void *ctx, const wallpaper_rebind_candidate_t *candidate);
    bool (*candidate_is_current)(
        void *ctx, const wallpaper_rebind_candidate_t *candidate);
    bool (*arm_passkey)(
        void *ctx, const wallpaper_rebind_candidate_t *candidate,
        const uint8_t nonce[WALLPAPER_REBIND_NONCE_BYTES],
        uint32_t passkey, uint64_t deadline_ms);
    bool (*migrate_candidate_identity)(
        void *ctx,
        const wallpaper_rebind_candidate_t *current_candidate,
        const wallpaper_rebind_candidate_t *resolved_candidate);
    void (*clear_passkey)(void *ctx);
    bool (*abort_staging)(void *ctx);
    bool (*reconcile_owner_bonds)(
        void *ctx, bool owner_present,
        wallpaper_owner_identity_t owner);
    void (*disconnect_candidate)(
        void *ctx, const wallpaper_rebind_candidate_t *candidate);
    void *ctx;
} wallpaper_rebind_ports_t;

typedef struct {
    wallpaper_rebind_status_t status;
    wallpaper_rebind_candidate_t candidate;
    bool status_ready;
    bool ui_ready;
    bool candidate_ready;
    bool disconnect_after_notify;
    bool disconnect_recovery_ready;
    bool authorize_candidate;
    uint64_t status_token;
    char passkey_text[7];
} wallpaper_rebind_result_t;

typedef struct {
    wallpaper_rebind_session_t session;
    wallpaper_owner_store_t *owners;
    eebadge_kv_store_t journal_kv;
    wallpaper_rebind_ports_t ports;
    wallpaper_owner_identity_t previous_owner;
    wallpaper_rebind_journal_record_t snapshot;
    bool previous_owner_present;
    bool snapshot_live;
    bool same_identity;

    wallpaper_rebind_candidate_t transaction_candidate;
    uint8_t transaction_nonce[WALLPAPER_REBIND_NONCE_BYTES];
    wallpaper_rebind_candidate_t pending_candidate;
    wallpaper_rebind_status_t pending_status;
    wallpaper_rebind_candidate_t deferred_candidate;
    wallpaper_rebind_status_t deferred_status;
    uint64_t next_status_token;
    uint64_t pending_status_token;
    uint8_t pending_publication;
    char pending_passkey_text[7];
    bool passkey_live;
    bool old_bond_deleted;
    bool candidate_authorized;
    bool pending_authorize_candidate;
    bool deferred_authorize_candidate;
    bool deferred_terminal;
    wallpaper_rebind_state_t identity_collision_terminal_state;
    wallpaper_rebind_error_t identity_collision_terminal_error;
    bool identity_collision_terminal_recorded;
    bool identity_collision_disconnect_requested;
    bool journal_faulted;
    bool initialized;
} wallpaper_rebind_service_t;

bool wallpaper_rebind_service_init(
    wallpaper_rebind_service_t *service,
    wallpaper_owner_store_t *owners,
    const eebadge_kv_store_t *journal_kv,
    const wallpaper_rebind_ports_t *ports);
wallpaper_rebind_result_t wallpaper_rebind_service_request(
    wallpaper_rebind_service_t *service,
    const wallpaper_rebind_candidate_t *candidate,
    const wallpaper_rebind_request_t *request,
    uint32_t passkey, uint64_t now_ms);
wallpaper_rebind_result_t wallpaper_rebind_service_identity_resolved(
    wallpaper_rebind_service_t *service,
    const wallpaper_rebind_candidate_t *resolved_candidate,
    uint64_t now_ms);
wallpaper_rebind_result_t wallpaper_rebind_service_secured(
    wallpaper_rebind_service_t *service,
    const wallpaper_rebind_candidate_t *candidate,
    wallpaper_owner_security_t security, uint64_t now_ms);
wallpaper_rebind_result_t wallpaper_rebind_service_pairing(
    wallpaper_rebind_service_t *service,
    const wallpaper_rebind_candidate_t *candidate,
    uint64_t now_ms);
wallpaper_rebind_result_t wallpaper_rebind_service_status_completed(
    wallpaper_rebind_service_t *service,
    uint64_t status_token, bool published);
wallpaper_rebind_result_t wallpaper_rebind_service_poll(
    wallpaper_rebind_service_t *service, uint64_t now_ms);
wallpaper_rebind_result_t wallpaper_rebind_service_disconnect(
    wallpaper_rebind_service_t *service,
    const wallpaper_rebind_candidate_t *candidate,
    uint64_t now_ms);
wallpaper_rebind_result_t wallpaper_rebind_service_close(
    wallpaper_rebind_service_t *service);
bool wallpaper_rebind_service_reconcile_boot(
    wallpaper_rebind_service_t *service);
bool wallpaper_rebind_service_factory_reset(
    wallpaper_rebind_service_t *service);

#ifdef __cplusplus
}
#endif

#endif
