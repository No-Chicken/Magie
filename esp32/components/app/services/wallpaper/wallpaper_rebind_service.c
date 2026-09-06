#include "wallpaper_rebind_service.h"

#include <stddef.h>
#include <string.h>

enum {
    PUBLICATION_NONE = 0,
    PUBLICATION_REGULAR,
    PUBLICATION_ARMED,
    PUBLICATION_TERMINAL,
};

static wallpaper_rebind_result_t empty_result(void)
{
    wallpaper_rebind_result_t result;
    memset(&result, 0, sizeof(result));
    return result;
}

static bool identity_equal(wallpaper_owner_identity_t left,
                           wallpaper_owner_identity_t right)
{
    return left.length > 0U && left.length == right.length &&
           left.length <= WALLPAPER_OWNER_ID_MAX_BYTES &&
           memcmp(left.bytes, right.bytes, left.length) == 0;
}

static bool candidate_equal(
    const wallpaper_rebind_candidate_t *left,
    const wallpaper_rebind_candidate_t *right)
{
    return left != NULL && right != NULL &&
           left->session_epoch == right->session_epoch &&
           left->connection_incarnation == right->connection_incarnation &&
           left->transport_generation == right->transport_generation &&
           left->connection_handle == right->connection_handle &&
           identity_equal(left->peer, right->peer);
}

static bool ports_ready(const wallpaper_rebind_ports_t *ports)
{
    return ports != NULL && ports->snapshot_owner_bond != NULL &&
           ports->delete_identity_bond != NULL &&
           ports->restore_snapshot != NULL &&
           ports->candidate_bond_exists != NULL &&
           ports->authorize_candidate != NULL &&
           ports->deauthorize_candidate != NULL &&
           ports->candidate_is_current != NULL &&
           ports->arm_passkey != NULL &&
           ports->migrate_candidate_identity != NULL &&
           ports->clear_passkey != NULL &&
           ports->abort_staging != NULL &&
           ports->reconcile_owner_bonds != NULL &&
           ports->disconnect_candidate != NULL;
}

static bool journal_kv_ready(const eebadge_kv_store_t *kv)
{
    return kv != NULL && kv->get != NULL && kv->set != NULL &&
           kv->erase != NULL && kv->commit != NULL &&
           kv->discard_pending != NULL && kv->probe != NULL;
}

static bool service_ready(const wallpaper_rebind_service_t *service)
{
    return service != NULL && service->initialized;
}

static bool journal_fault(wallpaper_rebind_service_t *service)
{
    if (service != NULL) {
        (void)service->journal_kv.discard_pending(
            service->journal_kv.ctx);
        service->journal_faulted = true;
    }
    return false;
}

static bool journal_open(
    wallpaper_rebind_service_t *service,
    wallpaper_rebind_journal_record_t *record, bool *present)
{
    if (service->journal_faulted) {
        return false;
    }
    if (!wallpaper_rebind_journal_open(
            &service->journal_kv, record, present)) {
        return journal_fault(service);
    }
    return true;
}

static bool journal_next_generation(
    wallpaper_rebind_service_t *service, uint32_t *generation)
{
    if (service->journal_faulted) {
        return false;
    }
    if (!wallpaper_rebind_journal_next_generation(
            &service->journal_kv, generation)) {
        return journal_fault(service);
    }
    return true;
}

static bool journal_write(
    wallpaper_rebind_service_t *service,
    const wallpaper_rebind_journal_record_t *record)
{
    if (service->journal_faulted) {
        return false;
    }
    if (!wallpaper_rebind_journal_write_verified(
            &service->journal_kv, record)) {
        return journal_fault(service);
    }
    return true;
}

static bool journal_mark_owner_committed(
    wallpaper_rebind_service_t *service)
{
    if (service->journal_faulted) {
        return false;
    }
    if (!wallpaper_rebind_journal_mark_owner_committed_verified(
            &service->journal_kv)) {
        return journal_fault(service);
    }
    return true;
}

static bool journal_confirms_active_prepared(
    const wallpaper_rebind_service_t *service)
{
    wallpaper_rebind_journal_record_t durable = {0};
    bool present = false;
    if (service == NULL || !service->snapshot_live ||
        !wallpaper_rebind_journal_open(
            &service->journal_kv, &durable, &present) ||
        !present || durable.owner_committed ||
        durable.generation != service->snapshot.generation ||
        durable.previous_owner_present !=
            service->previous_owner_present ||
        durable.same_identity != service->same_identity ||
        !identity_equal(
            durable.candidate_owner,
            service->transaction_candidate.peer)) {
        return false;
    }
    return !service->previous_owner_present ||
        identity_equal(durable.owner, service->previous_owner);
}

static bool journal_clear(wallpaper_rebind_service_t *service)
{
    if (service->journal_faulted) {
        return false;
    }
    if (!wallpaper_rebind_journal_clear(&service->journal_kv)) {
        return journal_fault(service);
    }
    return true;
}

static bool journal_factory_reset(wallpaper_rebind_service_t *service)
{
    if (service->journal_faulted) {
        return false;
    }
    if (!wallpaper_rebind_journal_factory_reset(
            &service->journal_kv)) {
        return journal_fault(service);
    }
    return true;
}

static void format_passkey(uint32_t passkey, char output[7])
{
    output[6] = '\0';
    for (int index = 5; index >= 0; --index) {
        output[index] = (char)('0' + (passkey % 10U));
        passkey /= 10U;
    }
}

static uint64_t allocate_status_token(wallpaper_rebind_service_t *service)
{
    ++service->next_status_token;
    if (service->next_status_token == 0U) {
        ++service->next_status_token;
    }
    return service->next_status_token;
}

static void attach_candidate(
    wallpaper_rebind_result_t *result,
    const wallpaper_rebind_candidate_t *candidate)
{
    if (result != NULL && candidate_equal(candidate, candidate)) {
        result->candidate = *candidate;
        result->candidate_ready = true;
    }
}

static wallpaper_rebind_result_t publish_status(
    wallpaper_rebind_service_t *service,
    const wallpaper_rebind_status_t *status,
    const wallpaper_rebind_candidate_t *candidate,
    uint8_t publication,
    bool authorize_candidate)
{
    wallpaper_rebind_result_t result = empty_result();
    if (!service_ready(service) || status == NULL ||
        !candidate_equal(candidate, candidate)) {
        return result;
    }
    result.status = *status;
    result.status_ready = true;
    result.authorize_candidate = authorize_candidate;
    attach_candidate(&result, candidate);
    if (publication != PUBLICATION_REGULAR &&
        service->pending_publication != PUBLICATION_NONE) {
        if (publication == PUBLICATION_TERMINAL &&
            !service->deferred_terminal) {
            service->deferred_status = *status;
            service->deferred_candidate = *candidate;
            service->deferred_authorize_candidate = authorize_candidate;
            service->deferred_terminal = true;
        }
        return empty_result();
    }
    result.status_token = allocate_status_token(service);
    if (publication == PUBLICATION_REGULAR) {
        return result;
    }
    service->pending_status = *status;
    service->pending_candidate = *candidate;
    service->pending_authorize_candidate = authorize_candidate;
    service->pending_status_token = result.status_token;
    service->pending_publication = publication;
    memset(service->pending_passkey_text, 0,
           sizeof(service->pending_passkey_text));
    if (publication == PUBLICATION_ARMED) {
        format_passkey(
            service->session.passkey, service->pending_passkey_text);
    }
    return result;
}

static void clear_deferred_terminal(
    wallpaper_rebind_service_t *service)
{
    memset(&service->deferred_status, 0,
           sizeof(service->deferred_status));
    memset(&service->deferred_candidate, 0,
           sizeof(service->deferred_candidate));
    service->deferred_authorize_candidate = false;
    service->deferred_terminal = false;
}

static wallpaper_rebind_result_t promote_deferred_terminal(
    wallpaper_rebind_service_t *service)
{
    wallpaper_rebind_result_t result = empty_result();
    if (!service->deferred_terminal) {
        return result;
    }
    result.status = service->deferred_status;
    result.status_ready = true;
    result.authorize_candidate =
        service->deferred_authorize_candidate;
    attach_candidate(&result, &service->deferred_candidate);
    result.status_token = allocate_status_token(service);
    service->pending_status = service->deferred_status;
    service->pending_candidate = service->deferred_candidate;
    service->pending_authorize_candidate =
        service->deferred_authorize_candidate;
    service->pending_status_token = result.status_token;
    service->pending_publication = PUBLICATION_TERMINAL;
    memset(service->pending_passkey_text, 0,
           sizeof(service->pending_passkey_text));
    clear_deferred_terminal(service);
    return result;
}

static wallpaper_rebind_result_t ui_result(
    const wallpaper_rebind_status_t *status,
    const char passkey_text[7],
    const wallpaper_rebind_candidate_t *candidate)
{
    wallpaper_rebind_result_t result = empty_result();
    result.ui_ready = true;
    if (status != NULL) {
        result.status = *status;
    }
    if (passkey_text != NULL) {
        memcpy(result.passkey_text, passkey_text,
               sizeof(result.passkey_text));
    }
    attach_candidate(&result, candidate);
    return result;
}

static void reset_transaction(wallpaper_rebind_service_t *service)
{
    memset(&service->previous_owner, 0, sizeof(service->previous_owner));
    memset(&service->snapshot, 0, sizeof(service->snapshot));
    memset(&service->transaction_candidate, 0,
           sizeof(service->transaction_candidate));
    memset(service->transaction_nonce, 0,
           sizeof(service->transaction_nonce));
    service->previous_owner_present = false;
    service->snapshot_live = false;
    service->same_identity = false;
    service->passkey_live = false;
    service->old_bond_deleted = false;
    service->candidate_authorized = false;
    service->identity_collision_terminal_state =
        WALLPAPER_REBIND_STATE_IDLE;
    service->identity_collision_terminal_error =
        WALLPAPER_REBIND_ERROR_NONE;
    service->identity_collision_terminal_recorded = false;
    service->identity_collision_disconnect_requested = false;
}

static void finish_session(
    wallpaper_rebind_service_t *service,
    wallpaper_rebind_state_t state,
    wallpaper_rebind_error_t error,
    wallpaper_rebind_status_t *status)
{
    wallpaper_rebind_session_finish(&service->session, state, error, status);
    if (status != NULL) {
        uint8_t combined = 0U;
        for (size_t index = 0U;
             index < sizeof(service->transaction_nonce); ++index) {
            combined |= service->transaction_nonce[index];
        }
        if (combined != 0U) {
            memcpy(status->nonce, service->transaction_nonce,
                   sizeof(status->nonce));
        }
    }
}

static const wallpaper_owner_security_t k_secure_owner = {
    .encrypted = true,
    .authenticated = true,
    .bonded = true,
    .secure_connections = true,
};

static bool open_durable_owner(
    wallpaper_rebind_service_t *service,
    wallpaper_owner_store_t *opened,
    bool *owner_present,
    wallpaper_owner_identity_t *owner)
{
    const eebadge_kv_probe_result_t probe = service->journal_kv.probe(
        service->journal_kv.ctx, WALLPAPER_OWNER_STORE_KEY);
    if (probe == EEBADGE_PROBE_ERROR ||
        !wallpaper_owner_store_open(opened, &service->journal_kv)) {
        return false;
    }
    memset(owner, 0, sizeof(*owner));
    *owner_present = wallpaper_owner_store_get(opened, owner);
    return (probe == EEBADGE_PROBE_PRESENT && *owner_present) ||
           (probe == EEBADGE_PROBE_ABSENT && !*owner_present);
}

static bool refresh_durable_owner(
    wallpaper_rebind_service_t *service,
    wallpaper_owner_identity_t *owner,
    bool *owner_present)
{
    wallpaper_owner_store_t durable = {0};
    if (!open_durable_owner(
            service, &durable, owner_present, owner)) {
        return false;
    }
    *service->owners = durable;
    return true;
}

static bool recover_previous_owner_durable(
    wallpaper_rebind_service_t *service,
    bool previous_owner_present,
    wallpaper_owner_identity_t previous_owner)
{
    wallpaper_owner_store_t durable = {0};
    wallpaper_owner_identity_t current = {0};
    bool current_present = false;
    if (!open_durable_owner(
            service, &durable, &current_present, &current)) {
        return false;
    }
    bool changed = false;
    if (!previous_owner_present) {
        if (current_present) {
            if (!wallpaper_owner_store_factory_reset(&durable)) {
                return false;
            }
            changed = true;
        }
    } else if (!current_present ||
               !identity_equal(current, previous_owner)) {
        if (!wallpaper_owner_store_replace(
                &durable, current_present ? &current : NULL,
                &previous_owner, k_secure_owner)) {
            return false;
        }
        changed = true;
    }

    wallpaper_owner_store_t verified = durable;
    wallpaper_owner_identity_t verified_owner = {0};
    bool verified_present = current_present;
    if (changed &&
        !open_durable_owner(
            service, &verified, &verified_present, &verified_owner)) {
        return false;
    }
    if (!changed) {
        verified_owner = current;
    }
    if (verified_present != previous_owner_present ||
        (previous_owner_present &&
         !identity_equal(verified_owner, previous_owner))) {
        return false;
    }
    *service->owners = verified;
    return true;
}

static wallpaper_rebind_result_t rollback_active(
    wallpaper_rebind_service_t *service,
    wallpaper_rebind_state_t state,
    wallpaper_rebind_error_t error,
    bool publish,
    bool disconnect_barrier)
{
    wallpaper_rebind_status_t status = {0};
    bool clean = true;
    const bool candidate_cleanup_needed =
        service->passkey_live || service->old_bond_deleted;

    if (service->candidate_authorized &&
        !service->ports.deauthorize_candidate(
            service->ports.ctx,
            &service->transaction_candidate)) {
        service->ports.clear_passkey(service->ports.ctx);
        service->passkey_live = false;
        finish_session(
            service, WALLPAPER_REBIND_STATE_ERROR,
            WALLPAPER_REBIND_ERROR_INTERNAL, &status);
        /* The new Owner and PREPARED journal must remain aligned with the
         * still-authorized candidate until terminal disconnect fences it.
         * Boot reconciliation can then classify and finish the forward path. */
        return publish_status(
            service, &status, &service->transaction_candidate,
            PUBLICATION_TERMINAL, false);
    }
    service->candidate_authorized = false;
    service->ports.clear_passkey(service->ports.ctx);
    service->passkey_live = false;
    if (!recover_previous_owner_durable(
            service, service->previous_owner_present,
            service->previous_owner)) {
        clean = false;
    }
    if (candidate_cleanup_needed &&
        !service->ports.delete_identity_bond(
            service->ports.ctx,
            service->transaction_candidate.peer)) {
        clean = false;
    }
    if (service->previous_owner_present && service->snapshot_live &&
        !service->ports.restore_snapshot(
            service->ports.ctx, &service->snapshot)) {
        clean = false;
    }
    if (!service->ports.reconcile_owner_bonds(
            service->ports.ctx, service->previous_owner_present,
            service->previous_owner)) {
        clean = false;
    }
    if (clean && !journal_clear(service)) {
        clean = false;
    }
    if (!clean) {
        state = WALLPAPER_REBIND_STATE_ERROR;
        error = service->journal_faulted
                    ? WALLPAPER_REBIND_ERROR_PERSIST_FAILED
                    : WALLPAPER_REBIND_ERROR_INTERNAL;
    }
    finish_session(service, state, error, &status);
    if (!publish) {
        wallpaper_rebind_result_t result = ui_result(
            &status, NULL, &service->transaction_candidate);
        result.disconnect_recovery_ready = clean && disconnect_barrier;
        if (clean) {
            reset_transaction(service);
        }
        return result;
    }
    wallpaper_rebind_result_t result = publish_status(
        service, &status, &service->transaction_candidate,
        PUBLICATION_TERMINAL, false);
    result.disconnect_recovery_ready = clean && disconnect_barrier;
    if (result.disconnect_recovery_ready) {
        attach_candidate(&result, &service->transaction_candidate);
    }
    if (clean) {
        reset_transaction(service);
    }
    return result;
}

static void record_identity_collision_terminal(
    wallpaper_rebind_service_t *service,
    wallpaper_rebind_state_t state,
    wallpaper_rebind_error_t error)
{
    if (!service->identity_collision_terminal_recorded) {
        service->identity_collision_terminal_state = state;
        service->identity_collision_terminal_error = error;
        service->identity_collision_terminal_recorded = true;
    }
}

static void request_identity_collision_disconnect(
    wallpaper_rebind_service_t *service)
{
    if (service->passkey_live) {
        service->ports.clear_passkey(service->ports.ctx);
        service->passkey_live = false;
    }
    if (!service->identity_collision_disconnect_requested) {
        service->ports.disconnect_candidate(
            service->ports.ctx,
            &service->session.identity_collision_candidate);
        service->identity_collision_disconnect_requested = true;
    }
}

static wallpaper_rebind_result_t rollback_identity_collision(
    wallpaper_rebind_service_t *service, bool publish)
{
    /*
     * NimBLE publishes IDENTITY_RESOLVED before writing replacement keys.
     * Callers reach this cleanup only through the exact SECURED/ENC_CHANGE or
     * DISCONNECTED persistence barrier for the held resolved identity.
     */
    const wallpaper_rebind_candidate_t collision_candidate =
        service->session.identity_collision_candidate;
    wallpaper_rebind_state_t state =
        service->identity_collision_terminal_recorded
            ? service->identity_collision_terminal_state
            : WALLPAPER_REBIND_STATE_ERROR;
    wallpaper_rebind_error_t error =
        service->identity_collision_terminal_recorded
            ? service->identity_collision_terminal_error
            : WALLPAPER_REBIND_ERROR_SECURITY_FAILED;
    wallpaper_rebind_status_t status = {0};
    bool clean = service->previous_owner_present &&
        service->snapshot_live && service->snapshot.our_sec_present &&
        service->snapshot.peer_sec_present;

    if (service->passkey_live) {
        service->ports.clear_passkey(service->ports.ctx);
        service->passkey_live = false;
    }
    if (clean && !service->ports.delete_identity_bond(
                     service->ports.ctx, collision_candidate.peer)) {
        clean = false;
    }
    if (service->snapshot_live &&
        !service->ports.restore_snapshot(
            service->ports.ctx, &service->snapshot)) {
        clean = false;
    }
    if (!recover_previous_owner_durable(
            service, true, service->previous_owner)) {
        clean = false;
    }
    if (!service->ports.reconcile_owner_bonds(
            service->ports.ctx, true, service->previous_owner)) {
        clean = false;
    }
    if (clean && !journal_clear(service)) {
        clean = false;
    }
    if (!clean) {
        state = WALLPAPER_REBIND_STATE_ERROR;
        error = service->journal_faulted
                    ? WALLPAPER_REBIND_ERROR_PERSIST_FAILED
                    : WALLPAPER_REBIND_ERROR_INTERNAL;
    }

    service->transaction_candidate = collision_candidate;
    finish_session(service, state, error, &status);
    if (!publish) {
        wallpaper_rebind_result_t result = ui_result(
            &status, NULL, &collision_candidate);
        result.disconnect_recovery_ready = clean;
        if (clean) {
            reset_transaction(service);
        }
        return result;
    }
    wallpaper_rebind_result_t result = publish_status(
        service, &status, &collision_candidate,
        PUBLICATION_TERMINAL, false);
    if (clean) {
        reset_transaction(service);
    }
    return result;
}

static wallpaper_rebind_result_t committed_failure(
    wallpaper_rebind_service_t *service)
{
    wallpaper_rebind_status_t status = {0};
    finish_session(
        service, WALLPAPER_REBIND_STATE_ERROR,
        WALLPAPER_REBIND_ERROR_INTERNAL, &status);
    return publish_status(
        service, &status, &service->transaction_candidate,
        PUBLICATION_TERMINAL, true);
}

static wallpaper_rebind_result_t ambiguous_owner_persist_failure(
    wallpaper_rebind_service_t *service)
{
    wallpaper_rebind_status_t status = {0};
    service->ports.clear_passkey(service->ports.ctx);
    service->passkey_live = false;
    if (service->candidate_authorized) {
        if (service->ports.deauthorize_candidate(
                service->ports.ctx,
                &service->transaction_candidate)) {
            service->candidate_authorized = false;
        }
    }
    finish_session(
        service, WALLPAPER_REBIND_STATE_ERROR,
        WALLPAPER_REBIND_ERROR_PERSIST_FAILED, &status);
    /*
     * The durable Owner cannot be classified after a commit/readback
     * ambiguity.  Keep PREPARED and both bonds intact; boot reconciliation
     * must inspect the durable Owner before choosing rollback or forward.
     */
    return publish_status(
        service, &status, &service->transaction_candidate,
        PUBLICATION_TERMINAL, false);
}

bool wallpaper_rebind_service_init(
    wallpaper_rebind_service_t *service,
    wallpaper_owner_store_t *owners,
    const eebadge_kv_store_t *journal_kv,
    const wallpaper_rebind_ports_t *ports)
{
    if (service == NULL || owners == NULL ||
        !journal_kv_ready(journal_kv) || !ports_ready(ports)) {
        return false;
    }
    memset(service, 0, sizeof(*service));
    wallpaper_rebind_session_init(&service->session);
    service->owners = owners;
    service->journal_kv = *journal_kv;
    service->ports = *ports;
    service->initialized = true;
    return true;
}

wallpaper_rebind_result_t wallpaper_rebind_service_request(
    wallpaper_rebind_service_t *service,
    const wallpaper_rebind_candidate_t *candidate,
    const wallpaper_rebind_request_t *request,
    uint32_t passkey, uint64_t now_ms)
{
    wallpaper_rebind_status_t status = {0};
    if (!service_ready(service)) {
        return empty_result();
    }
    if (service->pending_publication == PUBLICATION_TERMINAL ||
        service->deferred_terminal) {
        status.state = WALLPAPER_REBIND_STATE_BUSY;
        status.error = WALLPAPER_REBIND_ERROR_BUSY;
        if (request != NULL) {
            memcpy(status.nonce, request->nonce, sizeof(status.nonce));
        }
        return publish_status(
            service, &status, candidate,
            PUBLICATION_REGULAR, false);
    }
    if (service->session.identity_collision_pending) {
        if (request != NULL &&
            request->opcode == WALLPAPER_REBIND_OPCODE_CANCEL &&
            wallpaper_rebind_session_matches_identity_collision(
                &service->session, candidate) &&
            memcmp(service->session.nonce, request->nonce,
                   sizeof(service->session.nonce)) == 0) {
            record_identity_collision_terminal(
                service, WALLPAPER_REBIND_STATE_CANCELED,
                WALLPAPER_REBIND_ERROR_NONE);
            request_identity_collision_disconnect(service);
            return empty_result();
        }
        if (request != NULL &&
            request->opcode == WALLPAPER_REBIND_OPCODE_REQUEST) {
            status.state = WALLPAPER_REBIND_STATE_BUSY;
            status.error = WALLPAPER_REBIND_ERROR_BUSY;
            memcpy(status.nonce, request->nonce, sizeof(status.nonce));
            return publish_status(
                service, &status, candidate,
                PUBLICATION_REGULAR, false);
        }
        return empty_result();
    }
    if (!service->session.active && request != NULL &&
        request->opcode == WALLPAPER_REBIND_OPCODE_REQUEST) {
        wallpaper_rebind_journal_record_t recovery = {0};
        bool recovery_present = false;
        if (!journal_open(service, &recovery, &recovery_present)) {
            status.state = WALLPAPER_REBIND_STATE_ERROR;
            status.error = WALLPAPER_REBIND_ERROR_PERSIST_FAILED;
            memcpy(status.nonce, request->nonce, sizeof(status.nonce));
            return publish_status(
                service, &status, candidate,
                PUBLICATION_REGULAR, false);
        }
        if (recovery_present) {
            status.state = WALLPAPER_REBIND_STATE_BUSY;
            status.error = WALLPAPER_REBIND_ERROR_BUSY;
            memcpy(status.nonce, request->nonce, sizeof(status.nonce));
            return publish_status(
                service, &status, candidate,
                PUBLICATION_REGULAR, false);
        }
    }
    const wallpaper_rebind_decision_t decision =
        wallpaper_rebind_session_request(
            &service->session, candidate, request,
            passkey, now_ms, &status);
    if (decision == WALLPAPER_REBIND_DECISION_NO_CHANGE) {
        const uint8_t publication =
            service->session.active &&
                    status.state == WALLPAPER_REBIND_STATE_ARMED &&
                    service->pending_publication == PUBLICATION_NONE
                ? PUBLICATION_ARMED
                : PUBLICATION_REGULAR;
        return publish_status(
            service, &status, candidate, publication, false);
    }
    if (decision == WALLPAPER_REBIND_DECISION_CANCEL ||
        decision == WALLPAPER_REBIND_DECISION_EXPIRE) {
        return rollback_active(
            service, status.state, status.error, true, false);
    }
    if (decision != WALLPAPER_REBIND_DECISION_ARM || candidate == NULL) {
        return publish_status(
            service, &status, candidate,
            PUBLICATION_REGULAR, false);
    }

    reset_transaction(service);
    service->transaction_candidate = *candidate;
    memcpy(service->transaction_nonce, service->session.nonce,
           sizeof(service->transaction_nonce));
    service->previous_owner_present = wallpaper_owner_store_get(
        service->owners, &service->previous_owner);
    service->same_identity = service->previous_owner_present &&
        identity_equal(service->previous_owner, candidate->peer);

    uint32_t generation = 0U;
    if (!journal_next_generation(service, &generation)) {
        return rollback_active(
            service, WALLPAPER_REBIND_STATE_ERROR,
            WALLPAPER_REBIND_ERROR_PERSIST_FAILED, true, false);
    }
    if (service->previous_owner_present) {
        if (!service->ports.snapshot_owner_bond(
                service->ports.ctx, service->previous_owner,
                &service->snapshot)) {
            return rollback_active(
                service, WALLPAPER_REBIND_STATE_ERROR,
                WALLPAPER_REBIND_ERROR_PERSIST_FAILED, true, false);
        }
        service->snapshot_live = true;
    }
    service->snapshot.generation = generation;
    service->snapshot.previous_owner_present =
        service->previous_owner_present;
    service->snapshot.same_identity = service->same_identity;
    service->snapshot.owner_committed = false;
    if (service->previous_owner_present) {
        service->snapshot.owner = service->previous_owner;
    }
    service->snapshot.candidate_owner =
        service->transaction_candidate.peer;
    if (!journal_write(service, &service->snapshot)) {
        return rollback_active(
            service, WALLPAPER_REBIND_STATE_ERROR,
            WALLPAPER_REBIND_ERROR_PERSIST_FAILED, true, false);
    }
    service->snapshot_live = service->previous_owner_present;
    if (service->same_identity) {
        if (!service->ports.delete_identity_bond(
                service->ports.ctx, service->previous_owner)) {
            service->old_bond_deleted = true;
            return rollback_active(
                service, WALLPAPER_REBIND_STATE_ERROR,
                WALLPAPER_REBIND_ERROR_INTERNAL, true, false);
        }
        service->old_bond_deleted = true;
    }

    service->passkey_live = true;
    if (!service->ports.arm_passkey(
            service->ports.ctx, candidate, service->session.nonce,
            service->session.passkey, service->session.deadline_ms)) {
        return rollback_active(
            service, WALLPAPER_REBIND_STATE_ERROR,
            WALLPAPER_REBIND_ERROR_INTERNAL, true, false);
    }
    return publish_status(
        service, &status, &service->transaction_candidate,
        PUBLICATION_ARMED, false);
}

static void migrate_candidate_reference(
    wallpaper_rebind_candidate_t *reference,
    const wallpaper_rebind_candidate_t *current_candidate,
    const wallpaper_rebind_candidate_t *resolved_candidate)
{
    if (candidate_equal(reference, current_candidate)) {
        *reference = *resolved_candidate;
    }
}

wallpaper_rebind_result_t wallpaper_rebind_service_identity_resolved(
    wallpaper_rebind_service_t *service,
    const wallpaper_rebind_candidate_t *resolved_candidate,
    uint64_t now_ms)
{
    if (!service_ready(service) || resolved_candidate == NULL) {
        return empty_result();
    }
    if (service->previous_owner_present && !service->same_identity &&
        identity_equal(
            service->previous_owner, resolved_candidate->peer)) {
        const bool already_pending =
            service->session.identity_collision_pending;
        if (!wallpaper_rebind_session_hold_identity_collision(
                &service->session, resolved_candidate, now_ms)) {
            return empty_result();
        }
        if (!already_pending && service->passkey_live) {
            service->ports.clear_passkey(service->ports.ctx);
            service->passkey_live = false;
        }
        return empty_result();
    }
    const bool already_resolved = service->session.identity_resolved;
    const wallpaper_rebind_candidate_t current_candidate =
        service->transaction_candidate;
    if (!wallpaper_rebind_session_resolve_identity(
            &service->session, resolved_candidate, now_ms)) {
        return empty_result();
    }
    if (already_resolved) {
        return empty_result();
    }

    service->transaction_candidate = *resolved_candidate;
    migrate_candidate_reference(
        &service->pending_candidate, &current_candidate,
        resolved_candidate);
    migrate_candidate_reference(
        &service->deferred_candidate, &current_candidate,
        resolved_candidate);

    if (!service->ports.migrate_candidate_identity(
            service->ports.ctx, &current_candidate,
            resolved_candidate)) {
        return rollback_active(
            service, WALLPAPER_REBIND_STATE_ERROR,
            WALLPAPER_REBIND_ERROR_INTERNAL, true, false);
    }
    service->snapshot.candidate_owner = resolved_candidate->peer;
    if (!journal_write(service, &service->snapshot)) {
        return rollback_active(
            service, WALLPAPER_REBIND_STATE_ERROR,
            WALLPAPER_REBIND_ERROR_PERSIST_FAILED, true, false);
    }
    return empty_result();
}

wallpaper_rebind_result_t wallpaper_rebind_service_secured(
    wallpaper_rebind_service_t *service,
    const wallpaper_rebind_candidate_t *candidate,
    wallpaper_owner_security_t security, uint64_t now_ms)
{
    wallpaper_rebind_status_t status = {0};
    if (!service_ready(service)) {
        return empty_result();
    }
    if (service->session.identity_collision_pending) {
        if (wallpaper_rebind_session_matches_identity_collision(
                &service->session, candidate)) {
            return rollback_identity_collision(service, true);
        }
        return empty_result();
    }
    const bool active_match = wallpaper_rebind_session_matches_active(
        &service->session, candidate, now_ms);
    const wallpaper_rebind_decision_t decision =
        wallpaper_rebind_session_security(
            &service->session, candidate, security, now_ms, &status);
    if (decision == WALLPAPER_REBIND_DECISION_EXPIRE) {
        return rollback_active(
            service, status.state, status.error, true, false);
    }
    if (decision != WALLPAPER_REBIND_DECISION_ACCEPT_SECURITY) {
        if (active_match &&
            status.error == WALLPAPER_REBIND_ERROR_SECURITY_FAILED) {
            return rollback_active(
                service, WALLPAPER_REBIND_STATE_ERROR,
                WALLPAPER_REBIND_ERROR_SECURITY_FAILED, true, false);
        }
        return empty_result();
    }

    if (!service->ports.candidate_bond_exists(
            service->ports.ctx, candidate->peer)) {
        return rollback_active(
            service, WALLPAPER_REBIND_STATE_ERROR,
            WALLPAPER_REBIND_ERROR_PERSIST_FAILED, true, false);
    }
    const wallpaper_owner_identity_t *expected =
        service->previous_owner_present ? &service->previous_owner : NULL;
    if (!wallpaper_owner_store_replace(
            service->owners, expected, &candidate->peer, security)) {
        wallpaper_owner_identity_t durable_owner = {0};
        bool durable_owner_present = false;
        if (!refresh_durable_owner(
                service, &durable_owner, &durable_owner_present)) {
            return ambiguous_owner_persist_failure(service);
        }
        if (!durable_owner_present ||
            !identity_equal(durable_owner, candidate->peer)) {
            return rollback_active(
                service, WALLPAPER_REBIND_STATE_ERROR,
                WALLPAPER_REBIND_ERROR_PERSIST_FAILED, true, false);
        }
    }
    if (!service->ports.authorize_candidate(
            service->ports.ctx, candidate->peer,
            WALLPAPER_REBIND_AUTHORIZE_RUNTIME_CONNECTION)) {
        return rollback_active(
            service, WALLPAPER_REBIND_STATE_ERROR,
            WALLPAPER_REBIND_ERROR_INTERNAL, true, false);
    }
    service->candidate_authorized = true;
    if (!service->ports.candidate_is_current(
            service->ports.ctx, candidate)) {
        return rollback_active(
            service, WALLPAPER_REBIND_STATE_ERROR,
            WALLPAPER_REBIND_ERROR_INTERNAL, true, false);
    }
    if (!journal_mark_owner_committed(service)) {
        if (service->same_identity &&
            journal_confirms_active_prepared(service)) {
            return rollback_active(
                service, WALLPAPER_REBIND_STATE_ERROR,
                WALLPAPER_REBIND_ERROR_PERSIST_FAILED, true, false);
        }
        /*
         * A failed verified mark can mean either PREPARED or a durably
         * committed OWNER_COMMITTED record whose final readback failed.
         * Unless the exact active PREPARED record was positively reopened,
         * preserve bonds and journal for boot reconciliation.
         */
        return ambiguous_owner_persist_failure(service);
    }
    service->snapshot.owner_committed = true;

    service->ports.clear_passkey(service->ports.ctx);
    service->passkey_live = false;
    if (service->previous_owner_present && !service->same_identity) {
        if (!service->ports.delete_identity_bond(
                service->ports.ctx, service->previous_owner)) {
            return committed_failure(service);
        }
    }
    if (!service->ports.abort_staging(service->ports.ctx)) {
        return committed_failure(service);
    }
    if (!journal_clear(service)) {
        return committed_failure(service);
    }

    finish_session(
        service, WALLPAPER_REBIND_STATE_SUCCEEDED,
        WALLPAPER_REBIND_ERROR_NONE, &status);
    wallpaper_rebind_result_t result = publish_status(
        service, &status, &service->transaction_candidate,
        PUBLICATION_TERMINAL, true);
    reset_transaction(service);
    return result;
}

wallpaper_rebind_result_t wallpaper_rebind_service_pairing(
    wallpaper_rebind_service_t *service,
    const wallpaper_rebind_candidate_t *candidate,
    uint64_t now_ms)
{
    if (!service_ready(service) ||
        service->session.identity_collision_pending ||
        !wallpaper_rebind_session_matches_active(
            &service->session, candidate, now_ms)) {
        return empty_result();
    }
    wallpaper_rebind_status_t status = {
        .state = WALLPAPER_REBIND_STATE_ARMED,
        .error = WALLPAPER_REBIND_ERROR_NONE,
        .remaining_seconds = wallpaper_rebind_session_remaining_seconds(
            &service->session, now_ms),
    };
    memcpy(status.nonce, service->session.nonce, sizeof(status.nonce));
    char passkey_text[7];
    format_passkey(service->session.passkey, passkey_text);
    return ui_result(&status, passkey_text, candidate);
}

wallpaper_rebind_result_t wallpaper_rebind_service_status_completed(
    wallpaper_rebind_service_t *service,
    uint64_t status_token, bool published)
{
    if (!service_ready(service) || status_token == 0U ||
        status_token != service->pending_status_token) {
        return empty_result();
    }

    const uint8_t publication = service->pending_publication;
    const wallpaper_rebind_status_t status = service->pending_status;
    const wallpaper_rebind_candidate_t candidate =
        service->pending_candidate;
    const bool authorize_candidate =
        service->pending_authorize_candidate;
    char passkey_text[7];
    memcpy(passkey_text, service->pending_passkey_text,
           sizeof(passkey_text));
    service->pending_status_token = 0U;
    service->pending_publication = PUBLICATION_NONE;
    memset(&service->pending_status, 0, sizeof(service->pending_status));
    memset(&service->pending_candidate, 0,
           sizeof(service->pending_candidate));
    service->pending_authorize_candidate = false;
    memset(service->pending_passkey_text, 0,
           sizeof(service->pending_passkey_text));

    if (published) {
        if (publication == PUBLICATION_ARMED) {
            if (service->deferred_terminal) {
                return promote_deferred_terminal(service);
            }
            return ui_result(&status, passkey_text, &candidate);
        }
        if (publication == PUBLICATION_TERMINAL) {
            wallpaper_rebind_result_t result = ui_result(
                &status, NULL, &candidate);
            result.disconnect_after_notify = true;
            result.authorize_candidate = authorize_candidate;
            return result;
        }
        return empty_result();
    }

    wallpaper_rebind_result_t result = empty_result();
    if (publication == PUBLICATION_ARMED) {
        if (service->session.identity_collision_pending) {
            record_identity_collision_terminal(
                service, WALLPAPER_REBIND_STATE_ERROR,
                WALLPAPER_REBIND_ERROR_INTERNAL);
            request_identity_collision_disconnect(service);
        } else if (service->deferred_terminal) {
            const wallpaper_rebind_status_t deferred_status =
                service->deferred_status;
            clear_deferred_terminal(service);
            result = ui_result(
                &deferred_status, NULL, &candidate);
            service->ports.disconnect_candidate(
                service->ports.ctx, &candidate);
        } else {
            result = rollback_active(
                service, WALLPAPER_REBIND_STATE_ERROR,
                WALLPAPER_REBIND_ERROR_INTERNAL, false, false);
            service->ports.disconnect_candidate(
                service->ports.ctx, &candidate);
        }
    } else if (publication == PUBLICATION_TERMINAL) {
        result = ui_result(&status, NULL, &candidate);
        service->ports.disconnect_candidate(
            service->ports.ctx, &candidate);
    }
    return result;
}

wallpaper_rebind_result_t wallpaper_rebind_service_poll(
    wallpaper_rebind_service_t *service, uint64_t now_ms)
{
    wallpaper_rebind_status_t status = {0};
    if (!service_ready(service)) {
        return empty_result();
    }
    if (service->session.identity_collision_pending) {
        if (now_ms >= service->session.deadline_ms) {
            record_identity_collision_terminal(
                service, WALLPAPER_REBIND_STATE_EXPIRED,
                WALLPAPER_REBIND_ERROR_EXPIRED);
            request_identity_collision_disconnect(service);
        }
        return empty_result();
    }
    const wallpaper_rebind_decision_t decision =
        wallpaper_rebind_session_poll(&service->session, now_ms, &status);
    if (decision == WALLPAPER_REBIND_DECISION_EXPIRE) {
        return rollback_active(
            service, status.state, status.error, true, false);
    }
    if (service->session.active) {
        char passkey_text[7];
        format_passkey(service->session.passkey, passkey_text);
        return ui_result(
            &status, passkey_text, &service->session.candidate);
    }
    return empty_result();
}

wallpaper_rebind_result_t wallpaper_rebind_service_disconnect(
    wallpaper_rebind_service_t *service,
    const wallpaper_rebind_candidate_t *candidate,
    uint64_t now_ms)
{
    wallpaper_rebind_status_t status = {0};
    if (!service_ready(service)) {
        return empty_result();
    }
    if (!service->session.active) {
        wallpaper_rebind_journal_record_t journal = {0};
        bool journal_present = false;
        wallpaper_rebind_result_t result = empty_result();
        if (candidate_equal(candidate, candidate) &&
            journal_open(service, &journal, &journal_present) &&
            !journal_present) {
            attach_candidate(&result, candidate);
            result.disconnect_recovery_ready = true;
        }
        return result;
    }
    if (service->session.identity_collision_pending) {
        if (wallpaper_rebind_session_matches_identity_collision(
                &service->session, candidate)) {
            return rollback_identity_collision(service, false);
        }
        return empty_result();
    }
    if (candidate_equal(&service->session.candidate, candidate) &&
        now_ms >= service->session.deadline_ms) {
        return rollback_active(
            service, WALLPAPER_REBIND_STATE_EXPIRED,
            WALLPAPER_REBIND_ERROR_EXPIRED, true, true);
    }
    const wallpaper_rebind_decision_t decision =
        wallpaper_rebind_session_disconnect(
            &service->session, candidate, &status);
    if (decision != WALLPAPER_REBIND_DECISION_CANCEL) {
        return empty_result();
    }
    return rollback_active(
        service, status.state, status.error, true, true);
}

wallpaper_rebind_result_t wallpaper_rebind_service_close(
    wallpaper_rebind_service_t *service)
{
    if (!service_ready(service) || !service->session.active) {
        return empty_result();
    }
    if (service->session.identity_collision_pending) {
        record_identity_collision_terminal(
            service, WALLPAPER_REBIND_STATE_CANCELED,
            WALLPAPER_REBIND_ERROR_NONE);
        request_identity_collision_disconnect(service);
        return empty_result();
    }
    return rollback_active(
        service, WALLPAPER_REBIND_STATE_CANCELED,
        WALLPAPER_REBIND_ERROR_NONE, true, false);
}

static bool reconcile_current_owner_bonds(
    wallpaper_rebind_service_t *service,
    wallpaper_owner_identity_t *owner,
    bool *owner_present)
{
    memset(owner, 0, sizeof(*owner));
    if (!refresh_durable_owner(service, owner, owner_present)) {
        return false;
    }
    if (!service->ports.reconcile_owner_bonds(
            service->ports.ctx, *owner_present, *owner)) {
        return false;
    }
    return true;
}

bool wallpaper_rebind_service_reconcile_boot(
    wallpaper_rebind_service_t *service)
{
    if (!service_ready(service)) {
        return false;
    }
    service->ports.clear_passkey(service->ports.ctx);
    service->passkey_live = false;

    wallpaper_rebind_journal_record_t record = {0};
    bool present = false;
    if (!journal_open(service, &record, &present)) {
        return false;
    }
    wallpaper_owner_identity_t owner = {0};
    bool owner_present = false;
    if (!present) {
        if (!reconcile_current_owner_bonds(
                service, &owner, &owner_present)) {
            return false;
        }
        wallpaper_rebind_session_init(&service->session);
        reset_transaction(service);
        return true;
    }

    if (!record.owner_committed) {
        if (!refresh_durable_owner(
                service, &owner, &owner_present)) {
            return false;
        }
        const bool owner_advanced = !record.same_identity && owner_present &&
            identity_equal(owner, record.candidate_owner);
        if (owner_advanced) {
            if (!service->ports.authorize_candidate(
                    service->ports.ctx, owner,
                    WALLPAPER_REBIND_AUTHORIZE_BOOT_FORWARD) ||
                (record.previous_owner_present &&
                 !record.same_identity &&
                 !service->ports.delete_identity_bond(
                     service->ports.ctx, record.owner)) ||
                !service->ports.reconcile_owner_bonds(
                    service->ports.ctx, true, owner) ||
                !service->ports.abort_staging(service->ports.ctx) ||
                !journal_clear(service)) {
                return false;
            }
            wallpaper_rebind_session_init(&service->session);
            reset_transaction(service);
            return true;
        }
        const bool previous_owner_durable =
            owner_present == record.previous_owner_present &&
            (!record.previous_owner_present ||
             identity_equal(owner, record.owner));
        if (!previous_owner_durable) {
            return false;
        }
        if (record.previous_owner_present &&
            !service->ports.restore_snapshot(
                service->ports.ctx, &record)) {
            return false;
        }
        if (!recover_previous_owner_durable(
                service, record.previous_owner_present,
                record.owner)) {
            return false;
        }
        if (!service->ports.reconcile_owner_bonds(
                service->ports.ctx,
                record.previous_owner_present, record.owner) ||
            !journal_clear(service)) {
            return false;
        }
    } else {
        if (!refresh_durable_owner(
                service, &owner, &owner_present) ||
            !owner_present ||
            !identity_equal(owner, record.candidate_owner) ||
            !service->ports.reconcile_owner_bonds(
                service->ports.ctx, true, owner) ||
            !service->ports.abort_staging(service->ports.ctx) ||
            !journal_clear(service)) {
            return false;
        }
    }
    wallpaper_rebind_session_init(&service->session);
    reset_transaction(service);
    return true;
}

bool wallpaper_rebind_service_factory_reset(
    wallpaper_rebind_service_t *service)
{
    if (!service_ready(service)) {
        return false;
    }
    service->ports.clear_passkey(service->ports.ctx);
    wallpaper_owner_identity_t owner = {0};
    if (!service->ports.reconcile_owner_bonds(
            service->ports.ctx, false, owner)) {
        return false;
    }
    if (!journal_factory_reset(service) ||
        !wallpaper_owner_store_factory_reset(service->owners)) {
        return false;
    }
    wallpaper_rebind_session_init(&service->session);
    reset_transaction(service);
    service->pending_status_token = 0U;
    service->pending_publication = PUBLICATION_NONE;
    clear_deferred_terminal(service);
    return true;
}
