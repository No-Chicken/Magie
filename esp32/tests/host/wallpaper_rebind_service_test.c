#include "wallpaper_rebind_service.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define ARRAY_SIZE(values) (sizeof(values) / sizeof((values)[0]))
#define MAX_OPS 64U

typedef enum {
    OP_SEQUENCE_ADVANCE,
    OP_SNAPSHOT_OLD,
    OP_JOURNAL_WRITE,
    OP_DELETE_OLD,
    OP_ARM,
    OP_MIGRATE_CANDIDATE,
    OP_VERIFY_CANDIDATE,
    OP_OWNER_REPLACE,
    OP_AUTHORIZE_CANDIDATE,
    OP_DEAUTHORIZE_CANDIDATE,
    OP_CLEAR_PASSKEY,
    OP_DELETE_CANDIDATE,
    OP_RESTORE_OLD,
    OP_ABORT_STAGING,
    OP_CLEAR_JOURNAL,
    OP_RECONCILE_BONDS,
    OP_DISCONNECT,
} operation_t;

typedef struct {
    uint8_t bytes[WALLPAPER_REBIND_JOURNAL_BYTES];
    size_t length;
    uint8_t pending_bytes[WALLPAPER_REBIND_JOURNAL_BYTES];
    size_t pending_length;
    bool present;
    bool pending_present;
    bool pending_erase;
} fake_value_t;

typedef struct {
    wallpaper_rebind_service_t *service;
    fake_value_t owner;
    fake_value_t journal;
    fake_value_t sequence;
    operation_t ops[MAX_OPS];
    size_t op_count;
    unsigned operation_calls[OP_DISCONNECT + 1U];
    unsigned owner_get_calls;
    uint32_t fail_owner_get_mask;
    operation_t fail_operation;
    unsigned fail_operation_call;
    bool fail_journal_set;
    bool fail_journal_readback;
    bool fail_journal_post_commit_readback;
    bool fail_owner_set;
    bool fail_authorize;
    bool fail_deauthorize;
    bool fail_clear_journal;
    bool fail_delete_old;
    bool fail_delete_candidate;
    bool fail_restore;
    bool fail_arm;
    bool fail_migrate_candidate;
    bool fail_abort;
    bool fail_reconcile;
    bool fail_disconnect;
    bool strict_runtime_authorize;
    bool invalidate_candidate_after_authorize;
    bool candidate_current;
    wallpaper_rebind_authorize_context_t last_authorize_context;
    bool candidate_exists;
    bool old_bond_exists;
    bool candidate_bond_live;
    bool candidate_authorized;
    bool passkey_armed;
    wallpaper_owner_identity_t old_owner;
    wallpaper_owner_identity_t candidate;
    wallpaper_rebind_candidate_t armed_candidate;
    wallpaper_rebind_candidate_t disconnected_candidate;
    uint8_t armed_nonce[WALLPAPER_REBIND_NONCE_BYTES];
    uint32_t armed_passkey;
    uint64_t armed_deadline_ms;
    bool reconciled_owner_present;
    wallpaper_owner_identity_t reconciled_owner;
} fake_t;

typedef struct {
    fake_t fake;
    eebadge_kv_store_t kv;
    wallpaper_owner_store_t owners;
    wallpaper_rebind_service_t service;
} fixture_t;

static const wallpaper_owner_identity_t OLD_OWNER = {
    .bytes = {1U, 2U, 3U}, .length = 3U,
};
static const wallpaper_owner_identity_t NEW_OWNER = {
    .bytes = {4U, 5U, 6U}, .length = 3U,
};
static const wallpaper_owner_identity_t UNRELATED_OWNER = {
    .bytes = {0xa1U, 0xa2U, 0xa3U}, .length = 3U,
};
static const wallpaper_rebind_candidate_t DISTINCT_CANDIDATE = {
    .session_epoch = UINT64_C(11),
    .connection_incarnation = UINT64_C(101),
    .transport_generation = 1001U,
    .connection_handle = 17U,
    .peer = {.bytes = {4U, 5U, 6U}, .length = 3U},
};
static const wallpaper_rebind_candidate_t SAME_CANDIDATE = {
    .session_epoch = UINT64_C(12),
    .connection_incarnation = UINT64_C(102),
    .transport_generation = 1002U,
    .connection_handle = 18U,
    .peer = {.bytes = {1U, 2U, 3U}, .length = 3U},
};
static const wallpaper_rebind_candidate_t PRIVACY_CANDIDATE = {
    .session_epoch = UINT64_C(13),
    .connection_incarnation = UINT64_C(103),
    .transport_generation = 1003U,
    .connection_handle = 19U,
    .peer = {.bytes = {7U, 8U, 9U}, .length = 3U},
};
static const wallpaper_rebind_candidate_t RESOLVED_CANDIDATE = {
    .session_epoch = UINT64_C(13),
    .connection_incarnation = UINT64_C(103),
    .transport_generation = 1003U,
    .connection_handle = 19U,
    .peer = {.bytes = {4U, 5U, 6U}, .length = 3U},
};
static const wallpaper_rebind_request_t REQUEST = {
    .opcode = WALLPAPER_REBIND_OPCODE_REQUEST,
    .nonce = {9U, 8U, 7U, 6U, 5U, 4U, 3U, 2U,
              1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U},
};
static const wallpaper_owner_security_t SECURE = {
    .encrypted = true,
    .authenticated = true,
    .bonded = true,
    .secure_connections = true,
};

static bool identities_equal(
    wallpaper_owner_identity_t left, wallpaper_owner_identity_t right)
{
    return left.length == right.length && left.length > 0U &&
           memcmp(left.bytes, right.bytes, left.length) == 0;
}

static bool candidates_equal(
    const wallpaper_rebind_candidate_t *left,
    const wallpaper_rebind_candidate_t *right)
{
    return left != NULL && right != NULL &&
           left->session_epoch == right->session_epoch &&
           left->connection_incarnation == right->connection_incarnation &&
           left->transport_generation == right->transport_generation &&
           left->connection_handle == right->connection_handle &&
           identities_equal(left->peer, right->peer);
}

static void record_op(fake_t *fake, operation_t op)
{
    assert(fake->op_count < MAX_OPS);
    fake->ops[fake->op_count++] = op;
    ++fake->operation_calls[op];
}

static bool injected_failure(const fake_t *fake, operation_t op)
{
    return fake->fail_operation_call != 0U &&
           fake->fail_operation == op &&
           fake->operation_calls[op] == fake->fail_operation_call;
}

static void expect_ops(
    const fake_t *fake, const operation_t *expected, size_t count)
{
    if (fake->op_count != count) {
        fprintf(stderr, "operation count: got=%zu expected=%zu\n",
                fake->op_count, count);
        for (size_t index = 0U; index < fake->op_count; ++index) {
            fprintf(stderr, " got[%zu]=%d\n", index,
                    (int)fake->ops[index]);
        }
        for (size_t index = 0U; index < count; ++index) {
            fprintf(stderr, " expected[%zu]=%d\n", index,
                    (int)expected[index]);
        }
    }
    assert(fake->op_count == count);
    for (size_t index = 0U; index < count; ++index) {
        assert(fake->ops[index] == expected[index]);
    }
}

static void reset_ops(fake_t *fake)
{
    fake->op_count = 0U;
    memset(fake->ops, 0, sizeof(fake->ops));
    memset(fake->operation_calls, 0,
           sizeof(fake->operation_calls));
    fake->owner_get_calls = 0U;
}

static fake_value_t *value_for(fake_t *fake, const char *key)
{
    if (strcmp(key, WALLPAPER_OWNER_STORE_KEY) == 0) {
        return &fake->owner;
    }
    if (strcmp(key, WALLPAPER_REBIND_JOURNAL_KEY) == 0) {
        return &fake->journal;
    }
    if (strcmp(key, WALLPAPER_REBIND_SEQUENCE_KEY) == 0) {
        return &fake->sequence;
    }
    return NULL;
}

static bool fake_get(
    void *ctx, const char *key, void *value, size_t *length)
{
    fake_t *fake = ctx;
    fake_value_t *stored = value_for(fake, key);
    if (stored == NULL ||
        (!stored->present && !stored->pending_present) ||
        stored->pending_erase || length == NULL) {
        return false;
    }
    if (stored == &fake->owner) {
        ++fake->owner_get_calls;
        if (fake->owner_get_calls <= 32U &&
            (fake->fail_owner_get_mask &
             (UINT32_C(1) << (fake->owner_get_calls - 1U))) != 0U) {
            return false;
        }
    }
    if (stored == &fake->journal && fake->fail_journal_readback) {
        fake->fail_journal_readback = false;
        return false;
    }
    const uint8_t *bytes = stored->pending_present
                               ? stored->pending_bytes
                               : stored->bytes;
    const size_t stored_length = stored->pending_present
                                     ? stored->pending_length
                                     : stored->length;
    if (value == NULL || *length < stored_length) {
        *length = stored_length;
        return false;
    }
    memcpy(value, bytes, stored_length);
    *length = stored_length;
    return true;
}

static bool fake_set(
    void *ctx, const char *key, const void *value, size_t length)
{
    fake_t *fake = ctx;
    fake_value_t *stored = value_for(fake, key);
    if (stored == NULL || value == NULL || length > sizeof(stored->bytes)) {
        return false;
    }
    if (stored == &fake->journal) {
        record_op(fake, OP_JOURNAL_WRITE);
        if (fake->fail_journal_set ||
            injected_failure(fake, OP_JOURNAL_WRITE)) {
            return false;
        }
    } else if (stored == &fake->sequence) {
        record_op(fake, OP_SEQUENCE_ADVANCE);
        if (injected_failure(fake, OP_SEQUENCE_ADVANCE)) {
            return false;
        }
    } else {
        record_op(fake, OP_OWNER_REPLACE);
        if (fake->fail_owner_set ||
            injected_failure(fake, OP_OWNER_REPLACE)) {
            return false;
        }
    }
    memcpy(stored->pending_bytes, value, length);
    stored->pending_length = length;
    stored->pending_present = true;
    stored->pending_erase = false;
    return true;
}

static bool fake_erase(void *ctx, const char *key)
{
    fake_t *fake = ctx;
    fake_value_t *stored = value_for(fake, key);
    if (stored == NULL) {
        return false;
    }
    if (stored == &fake->journal) {
        record_op(fake, OP_CLEAR_JOURNAL);
        if (fake->fail_clear_journal ||
            injected_failure(fake, OP_CLEAR_JOURNAL)) {
            return false;
        }
    }
    stored->pending_present = false;
    stored->pending_erase = true;
    return true;
}

static bool fake_commit(void *ctx)
{
    fake_t *fake = ctx;
    const bool fail_journal_readback_after_commit =
        fake->fail_journal_post_commit_readback &&
        fake->journal.pending_present;
    fake_value_t *values[] = {
        &fake->owner, &fake->journal, &fake->sequence,
    };
    for (size_t index = 0U; index < ARRAY_SIZE(values); ++index) {
        fake_value_t *stored = values[index];
        if (stored->pending_erase) {
            stored->present = false;
            stored->length = 0U;
        } else if (stored->pending_present) {
            memcpy(stored->bytes, stored->pending_bytes,
                   stored->pending_length);
            stored->length = stored->pending_length;
            stored->present = true;
        }
        stored->pending_length = 0U;
        stored->pending_present = false;
        stored->pending_erase = false;
    }
    if (fail_journal_readback_after_commit) {
        fake->fail_journal_post_commit_readback = false;
        fake->fail_journal_readback = true;
    }
    return true;
}

static bool fake_discard(void *ctx)
{
    fake_t *fake = ctx;
    fake->owner.pending_present = false;
    fake->owner.pending_erase = false;
    fake->owner.pending_length = 0U;
    fake->journal.pending_present = false;
    fake->journal.pending_erase = false;
    fake->journal.pending_length = 0U;
    fake->sequence.pending_present = false;
    fake->sequence.pending_erase = false;
    fake->sequence.pending_length = 0U;
    return true;
}

static eebadge_kv_probe_result_t fake_probe(
    void *ctx, const char *key)
{
    fake_t *fake = ctx;
    fake_value_t *stored = value_for(fake, key);
    if (stored == NULL) {
        return EEBADGE_PROBE_ERROR;
    }
    if (!stored->present) {
        return EEBADGE_PROBE_ABSENT;
    }
    return EEBADGE_PROBE_PRESENT;
}

static eebadge_kv_store_t fake_store(fake_t *fake)
{
    return (eebadge_kv_store_t){
        .get = fake_get,
        .set = fake_set,
        .erase = fake_erase,
        .commit = fake_commit,
        .discard_pending = fake_discard,
        .ctx = fake,
        .probe = fake_probe,
    };
}

static void fill_security(wallpaper_rebind_security_record_t *record,
                          uint8_t seed)
{
    memset(record, 0, sizeof(*record));
    record->peer_address_type = 1U;
    record->peer_address[0] = seed;
    record->bond_count = 1U;
    record->key_size = 16U;
    record->ediv = (uint16_t)(100U + seed);
    record->rand_num = UINT64_C(0x0102030405060708) + seed;
    record->ltk[0] = seed;
    record->ltk_present = true;
    record->authenticated = true;
    record->secure_connections = true;
}

static bool snapshot_owner_bond(
    void *ctx, wallpaper_owner_identity_t owner,
    wallpaper_rebind_journal_record_t *snapshot)
{
    fake_t *fake = ctx;
    record_op(fake, OP_SNAPSHOT_OLD);
    if (injected_failure(fake, OP_SNAPSHOT_OLD) ||
        !fake->old_bond_exists ||
        !identities_equal(owner, fake->old_owner)) {
        return false;
    }
    memset(snapshot, 0, sizeof(*snapshot));
    snapshot->owner = owner;
    snapshot->our_sec_present = true;
    snapshot->peer_sec_present = true;
    fill_security(&snapshot->our_sec, 0x31U);
    fill_security(&snapshot->peer_sec, 0x32U);
    return true;
}

static bool delete_identity_bond(
    void *ctx, wallpaper_owner_identity_t identity)
{
    fake_t *fake = ctx;
    const bool deleting_old =
        identities_equal(identity, fake->old_owner) && fake->old_bond_exists;
    if (deleting_old) {
        record_op(fake, OP_DELETE_OLD);
        if (fake->fail_delete_old ||
            injected_failure(fake, OP_DELETE_OLD)) {
            return false;
        }
        fake->old_bond_exists = false;
        if (identities_equal(fake->candidate, fake->old_owner)) {
            fake->candidate_bond_live = false;
        }
        return true;
    }
    record_op(fake, OP_DELETE_CANDIDATE);
    if (fake->fail_delete_candidate ||
        injected_failure(fake, OP_DELETE_CANDIDATE)) {
        return false;
    }
    fake->candidate_bond_live = false;
    return true;
}

static bool restore_snapshot(
    void *ctx, const wallpaper_rebind_journal_record_t *snapshot)
{
    fake_t *fake = ctx;
    record_op(fake, OP_RESTORE_OLD);
    if (fake->fail_restore || injected_failure(fake, OP_RESTORE_OLD) ||
        snapshot == NULL ||
        !identities_equal(snapshot->owner, fake->old_owner)) {
        return false;
    }
    fake->old_bond_exists = true;
    fake->candidate_bond_live = false;
    return true;
}

static bool candidate_bond_exists(
    void *ctx, wallpaper_owner_identity_t identity)
{
    fake_t *fake = ctx;
    record_op(fake, OP_VERIFY_CANDIDATE);
    return !injected_failure(fake, OP_VERIFY_CANDIDATE) &&
           identities_equal(identity, fake->candidate) &&
           fake->candidate_exists && fake->candidate_bond_live;
}

static bool authorize_candidate(
    void *ctx, wallpaper_owner_identity_t identity,
    wallpaper_rebind_authorize_context_t context)
{
    fake_t *fake = ctx;
    record_op(fake, OP_AUTHORIZE_CANDIDATE);
    fake->last_authorize_context = context;
    if (fake->fail_authorize ||
        injected_failure(fake, OP_AUTHORIZE_CANDIDATE) ||
        (fake->strict_runtime_authorize &&
         context == WALLPAPER_REBIND_AUTHORIZE_RUNTIME_CONNECTION &&
         (fake->service == NULL ||
          !identities_equal(
              fake->service->transaction_candidate.peer, identity))) ||
        !identities_equal(identity, fake->candidate)) {
        return false;
    }
    fake->candidate_authorized =
        context == WALLPAPER_REBIND_AUTHORIZE_RUNTIME_CONNECTION;
    if (fake->invalidate_candidate_after_authorize &&
        context == WALLPAPER_REBIND_AUTHORIZE_RUNTIME_CONNECTION) {
        fake->candidate_current = false;
    }
    return true;
}

static bool candidate_is_current(
    void *ctx, const wallpaper_rebind_candidate_t *candidate)
{
    fake_t *fake = ctx;
    return fake->candidate_current &&
        candidates_equal(candidate, &fake->armed_candidate);
}

static bool deauthorize_candidate(
    void *ctx, const wallpaper_rebind_candidate_t *candidate)
{
    fake_t *fake = ctx;
    record_op(fake, OP_DEAUTHORIZE_CANDIDATE);
    if (fake->fail_deauthorize || candidate == NULL ||
        !candidates_equal(candidate, &fake->armed_candidate)) {
        return false;
    }
    fake->candidate_authorized = false;
    return true;
}

static bool arm_passkey(
    void *ctx, const wallpaper_rebind_candidate_t *candidate,
    const uint8_t nonce[WALLPAPER_REBIND_NONCE_BYTES],
    uint32_t passkey, uint64_t deadline_ms)
{
    fake_t *fake = ctx;
    record_op(fake, OP_ARM);
    if (fake->fail_arm || injected_failure(fake, OP_ARM)) {
        return false;
    }
    fake->armed_candidate = *candidate;
    memcpy(fake->armed_nonce, nonce, sizeof(fake->armed_nonce));
    fake->armed_passkey = passkey;
    fake->armed_deadline_ms = deadline_ms;
    fake->passkey_armed = true;
    return true;
}

static bool migrate_candidate_identity(
    void *ctx, const wallpaper_rebind_candidate_t *current_candidate,
    const wallpaper_rebind_candidate_t *resolved_candidate)
{
    fake_t *fake = ctx;
    record_op(fake, OP_MIGRATE_CANDIDATE);
    if (fake->fail_migrate_candidate || !fake->passkey_armed ||
        !candidates_equal(&fake->armed_candidate, current_candidate) ||
        resolved_candidate == NULL ||
        current_candidate->session_epoch != resolved_candidate->session_epoch ||
        current_candidate->connection_incarnation !=
            resolved_candidate->connection_incarnation ||
        current_candidate->transport_generation !=
            resolved_candidate->transport_generation ||
        current_candidate->connection_handle !=
            resolved_candidate->connection_handle) {
        return false;
    }
    fake->armed_candidate = *resolved_candidate;
    fake->candidate = resolved_candidate->peer;
    return true;
}

static void clear_passkey(void *ctx)
{
    fake_t *fake = ctx;
    record_op(fake, OP_CLEAR_PASSKEY);
    fake->passkey_armed = false;
}

static bool abort_staging(void *ctx)
{
    fake_t *fake = ctx;
    record_op(fake, OP_ABORT_STAGING);
    return !fake->fail_abort &&
           !injected_failure(fake, OP_ABORT_STAGING);
}

static bool reconcile_owner_bonds(
    void *ctx, bool owner_present, wallpaper_owner_identity_t owner)
{
    fake_t *fake = ctx;
    record_op(fake, OP_RECONCILE_BONDS);
    if (fake->fail_reconcile ||
        injected_failure(fake, OP_RECONCILE_BONDS)) {
        return false;
    }
    fake->reconciled_owner_present = owner_present;
    fake->reconciled_owner = owner;
    if (!owner_present) {
        fake->old_bond_exists = false;
        fake->candidate_bond_live = false;
    } else if (identities_equal(owner, fake->old_owner) &&
               !identities_equal(fake->old_owner, fake->candidate)) {
        fake->candidate_bond_live = false;
    } else if (identities_equal(owner, fake->candidate) &&
               !identities_equal(fake->old_owner, fake->candidate)) {
        fake->old_bond_exists = false;
    }
    return true;
}

static void disconnect_candidate(
    void *ctx, const wallpaper_rebind_candidate_t *candidate)
{
    fake_t *fake = ctx;
    record_op(fake, OP_DISCONNECT);
    fake->disconnected_candidate = *candidate;
    assert(!fake->fail_disconnect);
}

static wallpaper_rebind_ports_t fake_ports(fake_t *fake)
{
    return (wallpaper_rebind_ports_t){
        .snapshot_owner_bond = snapshot_owner_bond,
        .delete_identity_bond = delete_identity_bond,
        .restore_snapshot = restore_snapshot,
        .candidate_bond_exists = candidate_bond_exists,
        .authorize_candidate = authorize_candidate,
        .deauthorize_candidate = deauthorize_candidate,
        .candidate_is_current = candidate_is_current,
        .arm_passkey = arm_passkey,
        .migrate_candidate_identity = migrate_candidate_identity,
        .clear_passkey = clear_passkey,
        .abort_staging = abort_staging,
        .reconcile_owner_bonds = reconcile_owner_bonds,
        .disconnect_candidate = disconnect_candidate,
        .ctx = fake,
    };
}

static void fixture_init(fixture_t *fixture, bool with_owner,
                         const wallpaper_rebind_candidate_t *candidate)
{
    memset(fixture, 0, sizeof(*fixture));
    fixture->fake.old_owner = OLD_OWNER;
    fixture->fake.candidate = candidate->peer;
    fixture->fake.old_bond_exists = with_owner;
    fixture->fake.candidate_current = true;
    fixture->kv = fake_store(&fixture->fake);
    assert(wallpaper_owner_store_open(&fixture->owners, &fixture->kv));
    if (with_owner) {
        assert(wallpaper_owner_store_authorize(
                   &fixture->owners, OLD_OWNER, SECURE) ==
               WALLPAPER_OWNER_DECISION_CLAIMED);
    }
    reset_ops(&fixture->fake);
    const wallpaper_rebind_ports_t ports = fake_ports(&fixture->fake);
    assert(wallpaper_rebind_service_init(
        &fixture->service, &fixture->owners, &fixture->kv, &ports));
    fixture->fake.service = &fixture->service;
}

static wallpaper_rebind_result_t arm_request(
    fixture_t *fixture, const wallpaper_rebind_candidate_t *candidate)
{
    return wallpaper_rebind_service_request(
        &fixture->service, candidate, &REQUEST, 4207U, 1000U);
}

static void reboot_fixture_service(fixture_t *fixture)
{
    fixture->fake.candidate_authorized = false;
    memset(&fixture->owners, 0, sizeof(fixture->owners));
    memset(&fixture->service, 0, sizeof(fixture->service));
    fixture->kv = fake_store(&fixture->fake);
    const bool owner_opened = wallpaper_owner_store_open(
        &fixture->owners, &fixture->kv);
    assert(owner_opened || fixture->fake.fail_owner_get_mask != 0U);
    const wallpaper_rebind_ports_t ports = fake_ports(&fixture->fake);
    assert(wallpaper_rebind_service_init(
        &fixture->service, &fixture->owners, &fixture->kv, &ports));
    fixture->fake.service = &fixture->service;
}

static void publish_armed(fixture_t *fixture,
                          wallpaper_rebind_result_t armed)
{
    assert(armed.status_ready);
    assert(armed.status.state == WALLPAPER_REBIND_STATE_ARMED);
    assert(armed.status_token != 0U);
    assert(armed.candidate_ready);
    const wallpaper_rebind_result_t completed =
        wallpaper_rebind_service_status_completed(
            &fixture->service, armed.status_token, true);
    assert(completed.ui_ready);
    assert(completed.candidate_ready);
    assert(candidates_equal(
        &completed.candidate, &fixture->fake.armed_candidate));
    assert(strcmp(completed.passkey_text, "004207") == 0);
    assert(!completed.disconnect_after_notify);
}

static wallpaper_rebind_journal_record_t journal_record(
    wallpaper_owner_identity_t owner, uint32_t generation)
{
    wallpaper_rebind_journal_record_t record = {0};
    record.generation = generation;
    record.owner = owner;
    record.candidate_owner = owner;
    record.previous_owner_present = true;
    record.same_identity = true;
    record.our_sec_present = true;
    record.peer_sec_present = true;
    fill_security(&record.our_sec, 0x41U);
    fill_security(&record.peer_sec, 0x42U);
    return record;
}

static void persist_journal_record(
    fixture_t *fixture, wallpaper_rebind_journal_record_t *record)
{
    uint32_t generation = 0U;
    assert(wallpaper_rebind_journal_next_generation(
        &fixture->kv, &generation));
    record->generation = generation;
    assert(wallpaper_rebind_journal_write_verified(
        &fixture->kv, record));
}

static void test_no_owner_claim_and_pairing_ui(void)
{
    fixture_t fixture;
    fixture_init(&fixture, false, &DISTINCT_CANDIDATE);

    wallpaper_rebind_result_t result = arm_request(
        &fixture, &DISTINCT_CANDIDATE);
    const operation_t armed_ops[] = {
        OP_SEQUENCE_ADVANCE, OP_JOURNAL_WRITE, OP_ARM,
    };
    expect_ops(&fixture.fake, armed_ops, ARRAY_SIZE(armed_ops));
    assert(fixture.fake.armed_deadline_ms == 31000U);
    assert(memcmp(fixture.fake.armed_nonce, REQUEST.nonce,
                  sizeof(REQUEST.nonce)) == 0);
    assert(result.candidate_ready);
    assert(candidates_equal(
        &result.candidate, &DISTINCT_CANDIDATE));
    publish_armed(&fixture, result);

    result = wallpaper_rebind_service_pairing(
        &fixture.service, &DISTINCT_CANDIDATE, 2000U);
    assert(result.ui_ready);
    assert(strcmp(result.passkey_text, "004207") == 0);

    reset_ops(&fixture.fake);
    fixture.fake.candidate_exists = true;
    fixture.fake.candidate_bond_live = true;
    result = wallpaper_rebind_service_secured(
        &fixture.service, &DISTINCT_CANDIDATE, SECURE, 2000U);
    const operation_t success_ops[] = {
        OP_VERIFY_CANDIDATE, OP_OWNER_REPLACE,
        OP_AUTHORIZE_CANDIDATE, OP_JOURNAL_WRITE,
        OP_CLEAR_PASSKEY,
        OP_ABORT_STAGING, OP_CLEAR_JOURNAL,
    };
    expect_ops(&fixture.fake, success_ops, ARRAY_SIZE(success_ops));
    assert(result.status_ready && result.status_token != 0U);
    assert(result.status.state == WALLPAPER_REBIND_STATE_SUCCEEDED);
    assert(result.authorize_candidate);
    assert(result.candidate_ready);
    assert(candidates_equal(
        &result.candidate, &DISTINCT_CANDIDATE));
    assert(wallpaper_owner_store_matches(&fixture.owners, NEW_OWNER));

    const wallpaper_rebind_result_t completed =
        wallpaper_rebind_service_status_completed(
            &fixture.service, result.status_token, true);
    assert(completed.disconnect_after_notify);
    assert(completed.authorize_candidate);
    assert(completed.candidate_ready);
    assert(candidates_equal(
        &completed.candidate, &DISTINCT_CANDIDATE));
    assert(fixture.fake.ops[fixture.fake.op_count - 1U] != OP_DISCONNECT);
}

static void test_distinct_identity_resolution_preserves_transaction_and_secures(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &PRIVACY_CANDIDATE);
    const wallpaper_rebind_result_t armed = arm_request(
        &fixture, &PRIVACY_CANDIDATE);
    assert(armed.status_ready);
    assert(!fixture.service.same_identity);
    const uint64_t token = armed.status_token;
    const uint64_t deadline = fixture.service.session.deadline_ms;
    reset_ops(&fixture.fake);

    wallpaper_rebind_result_t result =
        wallpaper_rebind_service_identity_resolved(
            &fixture.service, &RESOLVED_CANDIDATE, 2000U);
    assert(!result.status_ready && !result.ui_ready);
    const operation_t migrated_ops[] = {
        OP_MIGRATE_CANDIDATE, OP_JOURNAL_WRITE,
    };
    expect_ops(&fixture.fake, migrated_ops, ARRAY_SIZE(migrated_ops));
    assert(fixture.service.pending_status_token == token);
    assert(fixture.service.session.deadline_ms == deadline);
    assert(memcmp(fixture.service.transaction_nonce, REQUEST.nonce,
                  sizeof(REQUEST.nonce)) == 0);
    assert(candidates_equal(
        &fixture.service.session.candidate, &RESOLVED_CANDIDATE));
    assert(candidates_equal(
        &fixture.service.transaction_candidate, &RESOLVED_CANDIDATE));
    assert(candidates_equal(
        &fixture.fake.armed_candidate, &RESOLVED_CANDIDATE));
    assert(fixture.fake.passkey_armed);
    assert(identities_equal(
        fixture.service.snapshot.candidate_owner,
        RESOLVED_CANDIDATE.peer));
    wallpaper_rebind_journal_record_t durable = {0};
    bool durable_present = false;
    assert(wallpaper_rebind_journal_open(
        &fixture.kv, &durable, &durable_present));
    assert(durable_present);
    assert(identities_equal(
        durable.candidate_owner, RESOLVED_CANDIDATE.peer));

    result = wallpaper_rebind_service_identity_resolved(
        &fixture.service, &RESOLVED_CANDIDATE, 2500U);
    assert(!result.status_ready && !result.ui_ready);
    expect_ops(&fixture.fake, migrated_ops, ARRAY_SIZE(migrated_ops));
    publish_armed(&fixture, armed);

    result = wallpaper_rebind_service_pairing(
        &fixture.service, &PRIVACY_CANDIDATE, 3000U);
    assert(!result.ui_ready);
    result = wallpaper_rebind_service_pairing(
        &fixture.service, &RESOLVED_CANDIDATE, 3000U);
    assert(result.ui_ready);

    reset_ops(&fixture.fake);
    fixture.fake.candidate_exists = true;
    fixture.fake.candidate_bond_live = true;
    result = wallpaper_rebind_service_secured(
        &fixture.service, &RESOLVED_CANDIDATE, SECURE, 3000U);
    assert(result.status_ready);
    assert(result.status.state == WALLPAPER_REBIND_STATE_SUCCEEDED);
    assert(result.status.error == WALLPAPER_REBIND_ERROR_NONE);
    assert(fixture.fake.operation_calls[OP_VERIFY_CANDIDATE] == 1U);
    assert(fixture.fake.operation_calls[OP_AUTHORIZE_CANDIDATE] == 1U);
    wallpaper_owner_identity_t owner = {0};
    assert(wallpaper_owner_store_get(&fixture.owners, &owner));
    assert(identities_equal(owner, NEW_OWNER));
}

static void test_identity_resolution_journal_rewrite_failure_faults_closed(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &PRIVACY_CANDIDATE);
    publish_armed(
        &fixture, arm_request(&fixture, &PRIVACY_CANDIDATE));
    reset_ops(&fixture.fake);
    fixture.fake.fail_operation = OP_JOURNAL_WRITE;
    fixture.fake.fail_operation_call = 1U;

    const wallpaper_rebind_result_t result =
        wallpaper_rebind_service_identity_resolved(
            &fixture.service, &RESOLVED_CANDIDATE, 2000U);
    assert(result.status_ready);
    assert(result.status.state == WALLPAPER_REBIND_STATE_ERROR);
    assert(result.status.error == WALLPAPER_REBIND_ERROR_PERSIST_FAILED);
    assert(fixture.service.journal_faulted);
    assert(fixture.fake.journal.present);
    assert(wallpaper_owner_store_matches(&fixture.owners, OLD_OWNER));
    assert(fixture.fake.old_bond_exists);
    assert(!fixture.fake.candidate_bond_live);
    assert(!fixture.fake.candidate_authorized);
    assert(fixture.fake.operation_calls[OP_MIGRATE_CANDIDATE] == 1U);
    assert(fixture.fake.operation_calls[OP_JOURNAL_WRITE] == 1U);
    assert(fixture.fake.operation_calls[OP_CLEAR_JOURNAL] == 0U);
}

static void test_resolution_to_previous_owner_rolls_back_fail_closed(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &PRIVACY_CANDIDATE);
    const wallpaper_rebind_result_t armed = arm_request(
        &fixture, &PRIVACY_CANDIDATE);
    assert(fixture.fake.operation_calls[OP_SNAPSHOT_OLD] == 1U);
    publish_armed(&fixture, armed);
    wallpaper_rebind_candidate_t resolved_to_owner = PRIVACY_CANDIDATE;
    resolved_to_owner.peer = OLD_OWNER;
    reset_ops(&fixture.fake);

    wallpaper_rebind_result_t result =
        wallpaper_rebind_service_identity_resolved(
            &fixture.service, &resolved_to_owner, 2000U);
    assert(!result.status_ready && !result.ui_ready);
    const operation_t identity_ops[] = {OP_CLEAR_PASSKEY};
    expect_ops(&fixture.fake, identity_ops, ARRAY_SIZE(identity_ops));
    assert(fixture.service.session.identity_collision_pending);
    assert(fixture.service.session.active);
    assert(fixture.fake.journal.present);
    assert(fixture.fake.operation_calls[OP_MIGRATE_CANDIDATE] == 0U);
    assert(fixture.fake.operation_calls[OP_ABORT_STAGING] == 0U);
    assert(fixture.fake.operation_calls[OP_DELETE_OLD] == 0U);
    assert(fixture.fake.operation_calls[OP_RESTORE_OLD] == 0U);
    assert(fixture.fake.operation_calls[OP_CLEAR_JOURNAL] == 0U);
    assert(fixture.fake.old_bond_exists);

    /* Simulate NimBLE persisting the replacement keys after its callback. */
    fixture.fake.candidate_bond_live = true;
    reset_ops(&fixture.fake);
    result = wallpaper_rebind_service_secured(
        &fixture.service, &resolved_to_owner, SECURE, 2500U);
    const operation_t barrier_ops[] = {
        OP_DELETE_OLD, OP_RESTORE_OLD,
        OP_RECONCILE_BONDS, OP_CLEAR_JOURNAL,
    };
    expect_ops(&fixture.fake, barrier_ops, ARRAY_SIZE(barrier_ops));
    assert(result.status_ready);
    assert(result.status.state == WALLPAPER_REBIND_STATE_ERROR);
    assert(result.status.error == WALLPAPER_REBIND_ERROR_SECURITY_FAILED);
    assert(result.status_token != 0U);
    assert(!fixture.fake.candidate_bond_live);
    assert(fixture.fake.old_bond_exists);
    assert(!fixture.service.session.active);
    assert(!fixture.fake.journal.present);
    assert(identities_equal(
        fixture.service.pending_candidate.peer, OLD_OWNER));
    wallpaper_owner_identity_t owner = {0};
    assert(wallpaper_owner_store_get(&fixture.owners, &owner));
    assert(identities_equal(owner, OLD_OWNER));

    const wallpaper_rebind_result_t completed =
        wallpaper_rebind_service_status_completed(
            &fixture.service, result.status_token, true);
    assert(completed.ui_ready);
    assert(completed.candidate_ready);
    assert(candidates_equal(
        &completed.candidate, &resolved_to_owner));
    assert(completed.disconnect_after_notify);
    assert(!completed.authorize_candidate);
}

static wallpaper_rebind_candidate_t begin_identity_collision(
    fixture_t *fixture)
{
    fixture_init(fixture, true, &PRIVACY_CANDIDATE);
    const wallpaper_rebind_result_t armed = arm_request(
        fixture, &PRIVACY_CANDIDATE);
    publish_armed(fixture, armed);
    wallpaper_rebind_candidate_t resolved = PRIVACY_CANDIDATE;
    resolved.peer = OLD_OWNER;
    reset_ops(&fixture->fake);
    const wallpaper_rebind_result_t held =
        wallpaper_rebind_service_identity_resolved(
            &fixture->service, &resolved, 2000U);
    assert(!held.status_ready && !held.ui_ready);
    const operation_t held_ops[] = {OP_CLEAR_PASSKEY};
    expect_ops(&fixture->fake, held_ops, ARRAY_SIZE(held_ops));
    assert(fixture->service.session.identity_collision_pending);
    assert(fixture->fake.journal.present);
    reset_ops(&fixture->fake);
    return resolved;
}

static void test_identity_collision_disconnect_is_a_safe_barrier(void)
{
    fixture_t fixture;
    const wallpaper_rebind_candidate_t resolved =
        begin_identity_collision(&fixture);
    fixture.fake.candidate_bond_live = true;

    const wallpaper_rebind_result_t result =
        wallpaper_rebind_service_disconnect(
            &fixture.service, &resolved, 2500U);
    const operation_t expected[] = {
        OP_DELETE_OLD, OP_RESTORE_OLD,
        OP_RECONCILE_BONDS, OP_CLEAR_JOURNAL,
    };
    expect_ops(&fixture.fake, expected, ARRAY_SIZE(expected));
    assert(result.ui_ready);
    assert(!result.status_ready);
    assert(result.disconnect_recovery_ready);
    assert(result.candidate_ready);
    assert(candidates_equal(&result.candidate, &resolved));
    assert(result.status.error == WALLPAPER_REBIND_ERROR_SECURITY_FAILED);
    assert(fixture.fake.old_bond_exists);
    assert(!fixture.fake.journal.present);
}

static void test_identity_collision_failed_armed_publication_disconnects_once(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &PRIVACY_CANDIDATE);
    const wallpaper_rebind_result_t armed = arm_request(
        &fixture, &PRIVACY_CANDIDATE);
    wallpaper_rebind_candidate_t resolved = PRIVACY_CANDIDATE;
    resolved.peer = OLD_OWNER;
    reset_ops(&fixture.fake);
    (void)wallpaper_rebind_service_identity_resolved(
        &fixture.service, &resolved, 2000U);
    reset_ops(&fixture.fake);

    const wallpaper_rebind_result_t completion =
        wallpaper_rebind_service_status_completed(
            &fixture.service, armed.status_token, false);
    assert(!completion.status_ready && !completion.ui_ready);
    const operation_t disconnect_once[] = {OP_DISCONNECT};
    expect_ops(&fixture.fake, disconnect_once,
               ARRAY_SIZE(disconnect_once));
    assert(candidates_equal(
        &fixture.fake.disconnected_candidate, &resolved));
    assert(fixture.fake.journal.present);
    assert(fixture.service.session.identity_collision_pending);

    fixture.fake.candidate_bond_live = true;
    reset_ops(&fixture.fake);
    const wallpaper_rebind_result_t barrier =
        wallpaper_rebind_service_disconnect(
            &fixture.service, &resolved, 2500U);
    assert(barrier.ui_ready);
    assert(barrier.status.state == WALLPAPER_REBIND_STATE_ERROR);
    assert(barrier.status.error == WALLPAPER_REBIND_ERROR_INTERNAL);
    assert(!fixture.fake.journal.present);
}

static void test_identity_collision_rejects_stale_barriers(void)
{
    fixture_t fixture;
    const wallpaper_rebind_candidate_t resolved =
        begin_identity_collision(&fixture);
    fixture.fake.candidate_bond_live = true;
    wallpaper_rebind_request_t replacement = REQUEST;
    ++replacement.nonce[0];
    wallpaper_rebind_result_t result = wallpaper_rebind_service_request(
        &fixture.service, &resolved, &replacement, 999999U, 2500U);
    assert(result.status_ready);
    assert(result.status.state == WALLPAPER_REBIND_STATE_BUSY);
    assert(result.status.error == WALLPAPER_REBIND_ERROR_BUSY);
    assert(fixture.fake.op_count == 0U);
    assert(fixture.fake.journal.present);
    assert(fixture.service.session.identity_collision_pending);

    result = wallpaper_rebind_service_secured(
        &fixture.service, &PRIVACY_CANDIDATE, SECURE, 2500U);
    assert(!result.status_ready && !result.ui_ready);
    result = wallpaper_rebind_service_disconnect(
        &fixture.service, &PRIVACY_CANDIDATE, 2500U);
    assert(!result.status_ready && !result.ui_ready);
    assert(fixture.fake.op_count == 0U);
    assert(fixture.fake.journal.present);
    assert(fixture.service.session.identity_collision_pending);

    wallpaper_rebind_candidate_t stale = resolved;
    ++stale.connection_incarnation;

    result = wallpaper_rebind_service_secured(
        &fixture.service, &stale, SECURE, 2500U);
    assert(!result.status_ready && !result.ui_ready);
    result = wallpaper_rebind_service_disconnect(
        &fixture.service, &stale, 2500U);
    assert(!result.status_ready && !result.ui_ready);
    assert(fixture.fake.op_count == 0U);
    assert(fixture.fake.journal.present);
    assert(fixture.service.session.identity_collision_pending);

    result = wallpaper_rebind_service_secured(
        &fixture.service, &resolved, SECURE, 2500U);
    assert(result.status_ready);
    assert(!fixture.fake.journal.present);
}

static void test_identity_collision_timeout_cancel_and_close_wait_for_disconnect(void)
{
    fixture_t fixture;
    wallpaper_rebind_candidate_t resolved =
        begin_identity_collision(&fixture);
    wallpaper_rebind_result_t result = wallpaper_rebind_service_poll(
        &fixture.service, fixture.service.session.deadline_ms);
    assert(!result.status_ready && !result.ui_ready);
    const operation_t disconnect_only[] = {OP_DISCONNECT};
    expect_ops(&fixture.fake, disconnect_only,
               ARRAY_SIZE(disconnect_only));
    assert(fixture.fake.journal.present);
    assert(fixture.service.session.identity_collision_pending);
    fixture.fake.candidate_bond_live = true;
    reset_ops(&fixture.fake);
    result = wallpaper_rebind_service_disconnect(
        &fixture.service, &resolved, 31001U);
    assert(result.ui_ready);
    assert(result.status.state == WALLPAPER_REBIND_STATE_EXPIRED);
    assert(result.status.error == WALLPAPER_REBIND_ERROR_EXPIRED);
    assert(!fixture.fake.journal.present);

    resolved = begin_identity_collision(&fixture);
    wallpaper_rebind_request_t cancel = REQUEST;
    cancel.opcode = WALLPAPER_REBIND_OPCODE_CANCEL;
    result = wallpaper_rebind_service_request(
        &fixture.service, &resolved, &cancel, 0U, 2500U);
    assert(!result.status_ready && !result.ui_ready);
    expect_ops(&fixture.fake, disconnect_only,
               ARRAY_SIZE(disconnect_only));
    assert(fixture.fake.journal.present);
    fixture.fake.candidate_bond_live = true;
    reset_ops(&fixture.fake);
    result = wallpaper_rebind_service_disconnect(
        &fixture.service, &resolved, 2001U);
    assert(result.ui_ready);
    assert(result.status.state == WALLPAPER_REBIND_STATE_CANCELED);
    assert(result.status.error == WALLPAPER_REBIND_ERROR_NONE);

    resolved = begin_identity_collision(&fixture);
    result = wallpaper_rebind_service_close(&fixture.service);
    assert(!result.status_ready && !result.ui_ready);
    expect_ops(&fixture.fake, disconnect_only,
               ARRAY_SIZE(disconnect_only));
    assert(fixture.fake.journal.present);
    fixture.fake.candidate_bond_live = true;
    reset_ops(&fixture.fake);
    result = wallpaper_rebind_service_disconnect(
        &fixture.service, &resolved, 2001U);
    assert(result.ui_ready);
    assert(result.status.state == WALLPAPER_REBIND_STATE_CANCELED);
}

static void test_identity_collision_cleanup_failure_retains_prepared(void)
{
    fixture_t fixture;
    const wallpaper_rebind_candidate_t resolved =
        begin_identity_collision(&fixture);
    fixture.fake.candidate_bond_live = true;
    fixture.fake.fail_restore = true;

    const wallpaper_rebind_result_t result =
        wallpaper_rebind_service_secured(
            &fixture.service, &resolved, SECURE, 2500U);
    assert(result.status_ready);
    assert(result.status.state == WALLPAPER_REBIND_STATE_ERROR);
    assert(result.status.error == WALLPAPER_REBIND_ERROR_INTERNAL);
    assert(fixture.fake.journal.present);
    assert(fixture.fake.operation_calls[OP_CLEAR_JOURNAL] == 0U);
    assert(fixture.fake.operation_calls[OP_ABORT_STAGING] == 0U);

    fixture.fake.fail_restore = false;
    reset_ops(&fixture.fake);
    reboot_fixture_service(&fixture);
    assert(wallpaper_rebind_service_reconcile_boot(&fixture.service));
    assert(fixture.fake.old_bond_exists);
    assert(!fixture.fake.journal.present);

    fixture_t disconnected_fixture;
    const wallpaper_rebind_candidate_t disconnected_resolved =
        begin_identity_collision(&disconnected_fixture);
    disconnected_fixture.fake.candidate_bond_live = true;
    disconnected_fixture.fake.fail_restore = true;
    const wallpaper_rebind_result_t disconnected =
        wallpaper_rebind_service_disconnect(
            &disconnected_fixture.service, &disconnected_resolved,
            2500U);
    assert(disconnected.ui_ready);
    assert(!disconnected.disconnect_recovery_ready);
    assert(disconnected_fixture.fake.journal.present);
    const wallpaper_rebind_result_t duplicate_disconnect =
        wallpaper_rebind_service_disconnect(
            &disconnected_fixture.service,
            &disconnected_resolved, 2501U);
    assert(!duplicate_disconnect.disconnect_recovery_ready);
    assert(!duplicate_disconnect.candidate_ready);
}

static void test_distinct_identity_uses_second_bond_slot(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &DISTINCT_CANDIDATE);
    wallpaper_rebind_result_t result = arm_request(
        &fixture, &DISTINCT_CANDIDATE);
    const operation_t request_ops[] = {
        OP_SEQUENCE_ADVANCE, OP_SNAPSHOT_OLD,
        OP_JOURNAL_WRITE, OP_ARM,
    };
    expect_ops(&fixture.fake, request_ops, ARRAY_SIZE(request_ops));
    assert(fixture.fake.old_bond_exists);
    publish_armed(&fixture, result);

    reset_ops(&fixture.fake);
    fixture.fake.candidate_exists = true;
    fixture.fake.candidate_bond_live = true;
    result = wallpaper_rebind_service_secured(
        &fixture.service, &DISTINCT_CANDIDATE, SECURE, 2000U);
    const operation_t success_ops[] = {
        OP_VERIFY_CANDIDATE, OP_OWNER_REPLACE,
        OP_AUTHORIZE_CANDIDATE, OP_JOURNAL_WRITE,
        OP_CLEAR_PASSKEY,
        OP_DELETE_OLD, OP_ABORT_STAGING, OP_CLEAR_JOURNAL,
    };
    expect_ops(&fixture.fake, success_ops, ARRAY_SIZE(success_ops));
    assert(result.authorize_candidate);
    assert(!fixture.fake.old_bond_exists);
}

static void test_same_identity_journals_before_delete_and_retry_is_idempotent(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &SAME_CANDIDATE);
    wallpaper_rebind_result_t first = arm_request(&fixture, &SAME_CANDIDATE);
    const operation_t request_ops[] = {
        OP_SEQUENCE_ADVANCE, OP_SNAPSHOT_OLD, OP_JOURNAL_WRITE,
        OP_DELETE_OLD, OP_ARM,
    };
    expect_ops(&fixture.fake, request_ops, ARRAY_SIZE(request_ops));
    assert(!fixture.fake.old_bond_exists);
    assert(fixture.fake.journal.present);
    assert(fixture.service.session.deadline_ms == 31000U);

    reset_ops(&fixture.fake);
    const wallpaper_rebind_result_t retry = wallpaper_rebind_service_request(
        &fixture.service, &SAME_CANDIDATE, &REQUEST, 999999U, 2000U);
    expect_ops(&fixture.fake, NULL, 0U);
    assert(fixture.service.session.deadline_ms == 31000U);
    assert(fixture.service.session.passkey == 4207U);
    const wallpaper_rebind_result_t retry_completion =
        wallpaper_rebind_service_status_completed(
            &fixture.service, retry.status_token, true);
    assert(!retry_completion.ui_ready &&
           !retry_completion.disconnect_after_notify);
    publish_armed(&fixture, first);
}

static void test_journal_failure_precedes_old_bond_deletion(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &SAME_CANDIDATE);
    fixture.fake.fail_journal_readback = true;
    const wallpaper_rebind_result_t result = arm_request(
        &fixture, &SAME_CANDIDATE);
    assert(result.status.state == WALLPAPER_REBIND_STATE_ERROR);
    assert(result.status.error == WALLPAPER_REBIND_ERROR_PERSIST_FAILED);
    assert(fixture.fake.old_bond_exists);
    assert(!fixture.fake.passkey_armed);
    assert(fixture.service.journal_faulted);
    assert(fixture.fake.journal.present);
    for (size_t index = 0U; index < fixture.fake.op_count; ++index) {
        assert(fixture.fake.ops[index] != OP_DELETE_OLD);
        assert(fixture.fake.ops[index] != OP_ARM);
        assert(fixture.fake.ops[index] != OP_ABORT_STAGING);
        assert(fixture.fake.ops[index] != OP_CLEAR_JOURNAL);
    }

    (void)wallpaper_rebind_service_status_completed(
        &fixture.service, result.status_token, true);
    reset_ops(&fixture.fake);
    const wallpaper_rebind_result_t retry = arm_request(
        &fixture, &SAME_CANDIDATE);
    assert(retry.status.state == WALLPAPER_REBIND_STATE_ERROR);
    assert(retry.status.error == WALLPAPER_REBIND_ERROR_PERSIST_FAILED);
    expect_ops(&fixture.fake, NULL, 0U);
    assert(fixture.fake.journal.present);

    reboot_fixture_service(&fixture);
    assert(!fixture.service.journal_faulted);
    assert(wallpaper_rebind_service_reconcile_boot(&fixture.service));
    assert(!fixture.fake.journal.present);
}

static void test_old_bond_delete_failure_restores_verified_snapshot(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &SAME_CANDIDATE);
    fixture.fake.fail_operation = OP_DELETE_OLD;
    fixture.fake.fail_operation_call = 1U;
    const wallpaper_rebind_result_t result = arm_request(
        &fixture, &SAME_CANDIDATE);
    assert(result.status.state == WALLPAPER_REBIND_STATE_ERROR);
    assert(result.status.error == WALLPAPER_REBIND_ERROR_INTERNAL);
    assert(fixture.fake.old_bond_exists);
    assert(!fixture.fake.journal.present);
    bool restored = false;
    for (size_t index = 0U; index < fixture.fake.op_count; ++index) {
        restored = restored || fixture.fake.ops[index] == OP_RESTORE_OLD;
        assert(fixture.fake.ops[index] != OP_ARM);
        assert(fixture.fake.ops[index] != OP_ABORT_STAGING);
    }
    assert(restored);
}

typedef enum {
    FAILURE_SECURITY,
    FAILURE_TIMEOUT,
    FAILURE_CANCEL,
    FAILURE_DISCONNECT,
    FAILURE_CLOSE,
} failure_kind_t;

static void run_same_identity_terminal_failure(failure_kind_t kind)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &SAME_CANDIDATE);
    wallpaper_rebind_result_t armed = arm_request(&fixture, &SAME_CANDIDATE);
    publish_armed(&fixture, armed);
    reset_ops(&fixture.fake);

    wallpaper_rebind_result_t result;
    if (kind == FAILURE_SECURITY) {
        wallpaper_owner_security_t insecure = SECURE;
        insecure.authenticated = false;
        result = wallpaper_rebind_service_secured(
            &fixture.service, &SAME_CANDIDATE, insecure, 2000U);
    } else if (kind == FAILURE_TIMEOUT) {
        result = wallpaper_rebind_service_poll(&fixture.service, 31000U);
    } else if (kind == FAILURE_CANCEL) {
        wallpaper_rebind_request_t cancel = REQUEST;
        cancel.opcode = WALLPAPER_REBIND_OPCODE_CANCEL;
        result = wallpaper_rebind_service_request(
            &fixture.service, &SAME_CANDIDATE, &cancel, 0U, 2000U);
    } else if (kind == FAILURE_DISCONNECT) {
        result = wallpaper_rebind_service_disconnect(
            &fixture.service, &SAME_CANDIDATE, 2000U);
    } else {
        result = wallpaper_rebind_service_close(&fixture.service);
    }

    assert(result.status_ready && result.status_token != 0U);
    assert(result.status.state != WALLPAPER_REBIND_STATE_SUCCEEDED);
    assert(memcmp(result.status.nonce, REQUEST.nonce,
                  sizeof(REQUEST.nonce)) == 0);
    if (kind == FAILURE_DISCONNECT) {
        assert(result.disconnect_recovery_ready);
        assert(result.candidate_ready);
        assert(candidates_equal(&result.candidate, &SAME_CANDIDATE));
    } else {
        assert(!result.disconnect_recovery_ready);
    }
    assert(wallpaper_owner_store_matches(&fixture.owners, OLD_OWNER));
    assert(fixture.fake.old_bond_exists);
    assert(!fixture.fake.journal.present);
    for (size_t index = 0U; index < fixture.fake.op_count; ++index) {
        assert(fixture.fake.ops[index] != OP_ABORT_STAGING);
    }
}

static void test_all_unsuccessful_paths_restore_without_aborting_staging(void)
{
    for (failure_kind_t kind = FAILURE_SECURITY;
         kind <= FAILURE_CLOSE; kind = (failure_kind_t)(kind + 1)) {
        run_same_identity_terminal_failure(kind);
    }
}

static void test_disconnect_recovery_keeps_exact_candidate_while_status_pending(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &SAME_CANDIDATE);
    const wallpaper_rebind_result_t armed =
        arm_request(&fixture, &SAME_CANDIDATE);
    assert(armed.status_ready && armed.status_token != 0U);

    const wallpaper_rebind_result_t disconnected =
        wallpaper_rebind_service_disconnect(
            &fixture.service, &SAME_CANDIDATE, 2000U);
    assert(disconnected.disconnect_recovery_ready);
    assert(disconnected.candidate_ready);
    assert(candidates_equal(
        &disconnected.candidate, &SAME_CANDIDATE));
}

static void test_ordinary_disconnect_recovers_without_prepared_journal(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &DISTINCT_CANDIDATE);
    wallpaper_rebind_result_t result =
        wallpaper_rebind_service_disconnect(
            &fixture.service, &DISTINCT_CANDIDATE, 2000U);
    assert(result.disconnect_recovery_ready);
    assert(result.candidate_ready);
    assert(candidates_equal(
        &result.candidate, &DISTINCT_CANDIDATE));
}

static void test_candidate_or_owner_persistence_failure_rolls_back(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &SAME_CANDIDATE);
    publish_armed(&fixture, arm_request(&fixture, &SAME_CANDIDATE));
    reset_ops(&fixture.fake);
    fixture.fake.candidate_exists = false;
    fixture.fake.candidate_bond_live = true;
    wallpaper_rebind_result_t result = wallpaper_rebind_service_secured(
        &fixture.service, &SAME_CANDIDATE, SECURE, 2000U);
    assert(result.status.error == WALLPAPER_REBIND_ERROR_PERSIST_FAILED);
    assert(fixture.fake.old_bond_exists);
    assert(!fixture.fake.candidate_bond_live);
    assert(wallpaper_owner_store_matches(&fixture.owners, OLD_OWNER));

    fixture_init(&fixture, true, &DISTINCT_CANDIDATE);
    publish_armed(&fixture, arm_request(&fixture, &DISTINCT_CANDIDATE));
    reset_ops(&fixture.fake);
    fixture.fake.candidate_exists = true;
    fixture.fake.candidate_bond_live = true;
    fixture.fake.fail_owner_set = true;
    result = wallpaper_rebind_service_secured(
        &fixture.service, &DISTINCT_CANDIDATE, SECURE, 2000U);
    assert(result.status.error == WALLPAPER_REBIND_ERROR_PERSIST_FAILED);
    assert(wallpaper_owner_store_matches(&fixture.owners, OLD_OWNER));
    assert(fixture.fake.old_bond_exists);
    assert(!fixture.fake.candidate_bond_live);
    for (size_t index = 0U; index < fixture.fake.op_count; ++index) {
        assert(fixture.fake.ops[index] != OP_ABORT_STAGING);
    }
}

static void run_owner_commit_readback_failure_recovery(
    bool previous_owner_present)
{
    fixture_t fixture;
    fixture_init(
        &fixture, previous_owner_present, &DISTINCT_CANDIDATE);
    publish_armed(
        &fixture, arm_request(&fixture, &DISTINCT_CANDIDATE));
    reset_ops(&fixture.fake);
    /*
     * Fail the durable readback after the pending readback succeeds, then
     * fail the rollback's first reopen so an ambiguous durable commit is
     * recovered from the journal on reboot instead of restoring the old
     * owner silently.
     */
    fixture.fake.fail_owner_get_mask = UINT32_C(0x6);
    fixture.fake.candidate_exists = true;
    fixture.fake.candidate_bond_live = true;

    const wallpaper_rebind_result_t result =
        wallpaper_rebind_service_secured(
            &fixture.service, &DISTINCT_CANDIDATE, SECURE, 2000U);
    assert(result.status.state == WALLPAPER_REBIND_STATE_ERROR);
    assert(result.status.error == WALLPAPER_REBIND_ERROR_PERSIST_FAILED);
    assert(fixture.fake.journal.present);

    wallpaper_owner_store_t independently_reopened = {0};
    assert(wallpaper_owner_store_open(
        &independently_reopened, &fixture.kv));
    assert(wallpaper_owner_store_matches(
        &independently_reopened, NEW_OWNER));
    assert(wallpaper_owner_store_status(&fixture.owners) ==
           WALLPAPER_OWNER_STORE_UNUSABLE);

    reboot_fixture_service(&fixture);
    reset_ops(&fixture.fake);
    fixture.fake.fail_owner_get_mask = 0U;
    assert(wallpaper_rebind_service_reconcile_boot(&fixture.service));
    assert(!fixture.fake.journal.present);
    assert(wallpaper_owner_store_matches(
        &fixture.owners, NEW_OWNER));
    assert(!fixture.fake.old_bond_exists);
}

static void test_owner_commit_readback_failure_is_recovered_durably(void)
{
    run_owner_commit_readback_failure_recovery(false);
    run_owner_commit_readback_failure_recovery(true);
}

static void test_authorization_failure_rolls_back_before_commit(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &DISTINCT_CANDIDATE);
    publish_armed(&fixture, arm_request(&fixture, &DISTINCT_CANDIDATE));
    reset_ops(&fixture.fake);
    fixture.fake.candidate_exists = true;
    fixture.fake.candidate_bond_live = true;
    fixture.fake.fail_authorize = true;

    const wallpaper_rebind_result_t result =
        wallpaper_rebind_service_secured(
            &fixture.service, &DISTINCT_CANDIDATE, SECURE, 2000U);
    const operation_t expected[] = {
        OP_VERIFY_CANDIDATE, OP_OWNER_REPLACE,
        OP_AUTHORIZE_CANDIDATE, OP_CLEAR_PASSKEY,
        OP_OWNER_REPLACE, OP_DELETE_CANDIDATE,
        OP_RESTORE_OLD, OP_RECONCILE_BONDS, OP_CLEAR_JOURNAL,
    };
    expect_ops(&fixture.fake, expected, ARRAY_SIZE(expected));
    assert(result.status.state == WALLPAPER_REBIND_STATE_ERROR);
    assert(!result.authorize_candidate);
    assert(wallpaper_owner_store_matches(&fixture.owners, OLD_OWNER));
    assert(fixture.fake.old_bond_exists);
    assert(!fixture.fake.candidate_bond_live);
    assert(!fixture.fake.candidate_authorized);
    assert(!fixture.fake.journal.present);
    assert(!fixture.service.journal_faulted);
}

static void test_prepared_boot_forwards_durable_owner_commit(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &DISTINCT_CANDIDATE);
    publish_armed(&fixture, arm_request(&fixture, &DISTINCT_CANDIDATE));
    fixture.fake.candidate_bond_live = true;
    assert(wallpaper_owner_store_replace(
        &fixture.owners, &OLD_OWNER, &NEW_OWNER, SECURE));
    assert(authorize_candidate(
        &fixture.fake, NEW_OWNER,
        WALLPAPER_REBIND_AUTHORIZE_RUNTIME_CONNECTION));

    reboot_fixture_service(&fixture);
    reset_ops(&fixture.fake);
    assert(wallpaper_rebind_service_reconcile_boot(&fixture.service));
    const operation_t expected[] = {
        OP_CLEAR_PASSKEY, OP_AUTHORIZE_CANDIDATE,
        OP_DELETE_OLD, OP_RECONCILE_BONDS,
        OP_ABORT_STAGING, OP_CLEAR_JOURNAL,
    };
    expect_ops(&fixture.fake, expected, ARRAY_SIZE(expected));
    assert(wallpaper_owner_store_matches(&fixture.owners, NEW_OWNER));
    assert(!fixture.fake.old_bond_exists);
    assert(fixture.fake.candidate_bond_live);
    assert(!fixture.fake.candidate_authorized);
    assert(fixture.fake.last_authorize_context ==
           WALLPAPER_REBIND_AUTHORIZE_BOOT_FORWARD);
    assert(!fixture.fake.journal.present);
}

static void test_post_commit_abort_failure_keeps_new_owner_and_retries(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &SAME_CANDIDATE);
    publish_armed(&fixture, arm_request(&fixture, &SAME_CANDIDATE));
    reset_ops(&fixture.fake);
    fixture.fake.candidate_exists = true;
    fixture.fake.candidate_bond_live = true;
    fixture.fake.fail_abort = true;
    wallpaper_rebind_result_t result = wallpaper_rebind_service_secured(
        &fixture.service, &SAME_CANDIDATE, SECURE, 2000U);
    assert(result.status.state == WALLPAPER_REBIND_STATE_ERROR);
    assert(result.status.error == WALLPAPER_REBIND_ERROR_INTERNAL);
    assert(result.authorize_candidate);
    assert(wallpaper_owner_store_matches(&fixture.owners, OLD_OWNER));
    assert(fixture.fake.journal.present);

    reboot_fixture_service(&fixture);
    reset_ops(&fixture.fake);
    fixture.fake.fail_abort = false;
    assert(wallpaper_rebind_service_reconcile_boot(&fixture.service));
    const operation_t cleanup_ops[] = {
        OP_CLEAR_PASSKEY, OP_RECONCILE_BONDS,
        OP_ABORT_STAGING, OP_CLEAR_JOURNAL,
    };
    expect_ops(&fixture.fake, cleanup_ops, ARRAY_SIZE(cleanup_ops));
    assert(!fixture.fake.journal.present);
}

static void test_recovery_journal_blocks_next_transaction(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &SAME_CANDIDATE);
    publish_armed(&fixture, arm_request(&fixture, &SAME_CANDIDATE));
    fixture.fake.candidate_exists = true;
    fixture.fake.candidate_bond_live = true;
    fixture.fake.fail_abort = true;
    const wallpaper_rebind_result_t failed =
        wallpaper_rebind_service_secured(
            &fixture.service, &SAME_CANDIDATE, SECURE, 2000U);
    assert(failed.status.state == WALLPAPER_REBIND_STATE_ERROR);
    assert(fixture.fake.journal.present);
    const wallpaper_rebind_result_t completed =
        wallpaper_rebind_service_status_completed(
            &fixture.service, failed.status_token, true);
    assert(completed.disconnect_after_notify);

    uint8_t journal_before[WALLPAPER_REBIND_JOURNAL_BYTES];
    memcpy(journal_before, fixture.fake.journal.bytes,
           sizeof(journal_before));
    uint8_t sequence_before[16];
    memcpy(sequence_before, fixture.fake.sequence.bytes,
           sizeof(sequence_before));
    reset_ops(&fixture.fake);
    const wallpaper_rebind_result_t blocked =
        arm_request(&fixture, &SAME_CANDIDATE);
    assert(blocked.status_ready);
    assert(blocked.status.state == WALLPAPER_REBIND_STATE_BUSY);
    assert(blocked.status.error == WALLPAPER_REBIND_ERROR_BUSY);
    expect_ops(&fixture.fake, NULL, 0U);
    assert(memcmp(journal_before, fixture.fake.journal.bytes,
                  sizeof(journal_before)) == 0);
    assert(memcmp(sequence_before, fixture.fake.sequence.bytes,
                  sizeof(sequence_before)) == 0);
}

static void test_boot_reconciliation_matrix(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &SAME_CANDIDATE);
    (void)arm_request(&fixture, &SAME_CANDIDATE);
    assert(fixture.fake.journal.present);
    assert(!fixture.fake.old_bond_exists);
    fixture.fake.candidate_bond_live = true;
    reboot_fixture_service(&fixture);
    reset_ops(&fixture.fake);
    assert(wallpaper_rebind_service_reconcile_boot(&fixture.service));
    const operation_t before_owner_ops[] = {
        OP_CLEAR_PASSKEY, OP_RESTORE_OLD, OP_RECONCILE_BONDS,
        OP_CLEAR_JOURNAL,
    };
    expect_ops(&fixture.fake, before_owner_ops, ARRAY_SIZE(before_owner_ops));

    fixture_init(&fixture, true, &SAME_CANDIDATE);
    wallpaper_rebind_journal_record_t record = journal_record(OLD_OWNER, 8U);
    record.owner_committed = true;
    persist_journal_record(&fixture, &record);
    fixture.fake.old_bond_exists = false;
    fixture.fake.candidate_bond_live = true;
    reboot_fixture_service(&fixture);
    reset_ops(&fixture.fake);
    assert(wallpaper_rebind_service_reconcile_boot(&fixture.service));
    const operation_t after_owner_ops[] = {
        OP_CLEAR_PASSKEY, OP_RECONCILE_BONDS, OP_ABORT_STAGING,
        OP_CLEAR_JOURNAL,
    };
    expect_ops(&fixture.fake, after_owner_ops, ARRAY_SIZE(after_owner_ops));
    assert(wallpaper_owner_store_matches(&fixture.owners, OLD_OWNER));
    assert(fixture.fake.candidate_bond_live);

    fixture_init(&fixture, false, &DISTINCT_CANDIDATE);
    memset(&record, 0, sizeof(record));
    record.candidate_owner = NEW_OWNER;
    persist_journal_record(&fixture, &record);
    reset_ops(&fixture.fake);
    fixture.fake.old_bond_exists = true;
    fixture.fake.candidate_bond_live = true;
    reboot_fixture_service(&fixture);
    reset_ops(&fixture.fake);
    assert(wallpaper_rebind_service_reconcile_boot(&fixture.service));
    const operation_t no_owner_ops[] = {
        OP_CLEAR_PASSKEY, OP_RECONCILE_BONDS, OP_CLEAR_JOURNAL,
    };
    expect_ops(&fixture.fake, no_owner_ops, ARRAY_SIZE(no_owner_ops));
    assert(!fixture.fake.old_bond_exists);
    assert(!fixture.fake.candidate_bond_live);
}

static void test_distinct_reboot_reconciles_to_durable_owner(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &DISTINCT_CANDIDATE);
    publish_armed(&fixture, arm_request(&fixture, &DISTINCT_CANDIDATE));
    fixture.fake.candidate_bond_live = true;
    reboot_fixture_service(&fixture);
    reset_ops(&fixture.fake);
    assert(wallpaper_rebind_service_reconcile_boot(&fixture.service));
    const operation_t before_owner[] = {
        OP_CLEAR_PASSKEY, OP_RESTORE_OLD,
        OP_RECONCILE_BONDS, OP_CLEAR_JOURNAL,
    };
    expect_ops(&fixture.fake, before_owner, ARRAY_SIZE(before_owner));
    assert(fixture.fake.old_bond_exists);
    assert(!fixture.fake.candidate_bond_live);

    fixture_init(&fixture, true, &DISTINCT_CANDIDATE);
    publish_armed(&fixture, arm_request(&fixture, &DISTINCT_CANDIDATE));
    fixture.fake.candidate_exists = true;
    fixture.fake.candidate_bond_live = true;
    fixture.fake.fail_delete_old = true;
    const wallpaper_rebind_result_t committed =
        wallpaper_rebind_service_secured(
            &fixture.service, &DISTINCT_CANDIDATE, SECURE, 2000U);
    assert(committed.status.state == WALLPAPER_REBIND_STATE_ERROR);
    assert(committed.authorize_candidate);
    assert(wallpaper_owner_store_matches(&fixture.owners, NEW_OWNER));
    assert(fixture.fake.old_bond_exists);
    fixture.fake.fail_delete_old = false;
    reboot_fixture_service(&fixture);
    reset_ops(&fixture.fake);
    assert(wallpaper_rebind_service_reconcile_boot(&fixture.service));
    const operation_t after_owner[] = {
        OP_CLEAR_PASSKEY, OP_RECONCILE_BONDS,
        OP_ABORT_STAGING, OP_CLEAR_JOURNAL,
    };
    expect_ops(&fixture.fake, after_owner, ARRAY_SIZE(after_owner));
    assert(!fixture.fake.old_bond_exists);
    assert(fixture.fake.candidate_bond_live);
    assert(wallpaper_owner_store_matches(&fixture.owners, NEW_OWNER));
}

static void test_resolved_identity_reboot_reconciles_forward(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &PRIVACY_CANDIDATE);
    publish_armed(
        &fixture, arm_request(&fixture, &PRIVACY_CANDIDATE));
    (void)wallpaper_rebind_service_identity_resolved(
        &fixture.service, &RESOLVED_CANDIDATE, 1500U);
    fixture.fake.candidate_exists = true;
    fixture.fake.candidate_bond_live = true;
    fixture.fake.fail_delete_old = true;

    const wallpaper_rebind_result_t committed =
        wallpaper_rebind_service_secured(
            &fixture.service, &RESOLVED_CANDIDATE, SECURE, 2000U);
    assert(committed.status_ready);
    assert(committed.status.state == WALLPAPER_REBIND_STATE_ERROR);
    assert(committed.authorize_candidate);
    assert(wallpaper_owner_store_matches(&fixture.owners, NEW_OWNER));

    fixture.fake.fail_delete_old = false;
    reboot_fixture_service(&fixture);
    reset_ops(&fixture.fake);
    assert(wallpaper_rebind_service_reconcile_boot(&fixture.service));
    const operation_t after_owner[] = {
        OP_CLEAR_PASSKEY, OP_RECONCILE_BONDS,
        OP_ABORT_STAGING, OP_CLEAR_JOURNAL,
    };
    expect_ops(&fixture.fake, after_owner, ARRAY_SIZE(after_owner));
    assert(!fixture.fake.old_bond_exists);
    assert(fixture.fake.candidate_bond_live);
    assert(wallpaper_owner_store_matches(&fixture.owners, NEW_OWNER));
}

static void test_owner_committed_mark_failure_restores_old_bond(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &SAME_CANDIDATE);
    publish_armed(&fixture, arm_request(&fixture, &SAME_CANDIDATE));
    reset_ops(&fixture.fake);
    fixture.fake.candidate_exists = true;
    fixture.fake.candidate_bond_live = true;
    fixture.fake.fail_operation = OP_JOURNAL_WRITE;
    fixture.fake.fail_operation_call = 1U;

    const wallpaper_rebind_result_t result =
        wallpaper_rebind_service_secured(
            &fixture.service, &SAME_CANDIDATE, SECURE, 2000U);
    assert(result.status.state == WALLPAPER_REBIND_STATE_ERROR);
    assert(result.status.error == WALLPAPER_REBIND_ERROR_PERSIST_FAILED);
    assert(!result.authorize_candidate);
    assert(fixture.fake.old_bond_exists);
    assert(!fixture.fake.candidate_bond_live);
    assert(!fixture.fake.candidate_authorized);
    assert(fixture.fake.journal.present);
    assert(fixture.service.journal_faulted);
    bool restored = false;
    for (size_t index = 0U; index < fixture.fake.op_count; ++index) {
        restored = restored || fixture.fake.ops[index] == OP_RESTORE_OLD;
        assert(fixture.fake.ops[index] != OP_ABORT_STAGING);
    }
    assert(restored);
}

static void test_same_identity_committed_readback_ambiguity_preserves_new_keys(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &SAME_CANDIDATE);
    publish_armed(&fixture, arm_request(&fixture, &SAME_CANDIDATE));
    reset_ops(&fixture.fake);
    fixture.fake.candidate_exists = true;
    fixture.fake.candidate_bond_live = true;
    fixture.fake.fail_journal_post_commit_readback = true;

    const wallpaper_rebind_result_t result =
        wallpaper_rebind_service_secured(
            &fixture.service, &SAME_CANDIDATE, SECURE, 2000U);
    assert(result.status_ready);
    assert(result.status.state == WALLPAPER_REBIND_STATE_ERROR);
    assert(result.status.error == WALLPAPER_REBIND_ERROR_PERSIST_FAILED);
    assert(fixture.service.journal_faulted);
    assert(fixture.fake.journal.present);
    assert(fixture.fake.candidate_bond_live);
    assert(!fixture.fake.candidate_authorized);
    assert(fixture.fake.operation_calls[
               OP_DEAUTHORIZE_CANDIDATE] == 1U);
    assert(!fixture.fake.old_bond_exists);
    assert(fixture.fake.operation_calls[OP_DELETE_CANDIDATE] == 0U);
    assert(fixture.fake.operation_calls[OP_RESTORE_OLD] == 0U);
    assert(fixture.fake.operation_calls[OP_RECONCILE_BONDS] == 0U);
    assert(fixture.fake.operation_calls[OP_ABORT_STAGING] == 0U);
    assert(fixture.fake.operation_calls[OP_CLEAR_JOURNAL] == 0U);

    wallpaper_rebind_journal_record_t durable = {0};
    bool present = false;
    assert(wallpaper_rebind_journal_open(
        &fixture.kv, &durable, &present));
    assert(present && durable.owner_committed);

    reboot_fixture_service(&fixture);
    reset_ops(&fixture.fake);
    assert(wallpaper_rebind_service_reconcile_boot(&fixture.service));
    assert(fixture.fake.candidate_bond_live);
    assert(!fixture.fake.old_bond_exists);
    assert(!fixture.fake.journal.present);
}

static void test_reboot_rejects_unrelated_durable_owner(void)
{
    for (unsigned committed = 0U; committed < 2U; ++committed) {
        fixture_t fixture;
        fixture_init(&fixture, true, &DISTINCT_CANDIDATE);
        publish_armed(
            &fixture, arm_request(&fixture, &DISTINCT_CANDIDATE));
        fixture.fake.candidate_bond_live = true;
        if (committed != 0U) {
            assert(wallpaper_rebind_journal_mark_owner_committed_verified(
                &fixture.kv));
        }
        assert(wallpaper_owner_store_replace(
            &fixture.owners, &OLD_OWNER, &UNRELATED_OWNER, SECURE));

        reboot_fixture_service(&fixture);
        reset_ops(&fixture.fake);
        assert(!wallpaper_rebind_service_reconcile_boot(
            &fixture.service));
        assert(fixture.fake.journal.present);
        assert(wallpaper_owner_store_matches(
            &fixture.owners, UNRELATED_OWNER));
        for (size_t index = 0U; index < fixture.fake.op_count; ++index) {
            assert(fixture.fake.ops[index] != OP_AUTHORIZE_CANDIDATE);
            assert(fixture.fake.ops[index] != OP_ABORT_STAGING);
            assert(fixture.fake.ops[index] != OP_CLEAR_JOURNAL);
        }
    }
}

static void test_distinct_owner_commit_mark_failure_recovers_forward(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &DISTINCT_CANDIDATE);
    publish_armed(
        &fixture, arm_request(&fixture, &DISTINCT_CANDIDATE));
    reset_ops(&fixture.fake);
    fixture.fake.candidate_exists = true;
    fixture.fake.candidate_bond_live = true;
    fixture.fake.fail_operation = OP_JOURNAL_WRITE;
    fixture.fake.fail_operation_call = 1U;

    const wallpaper_rebind_result_t result =
        wallpaper_rebind_service_secured(
            &fixture.service, &DISTINCT_CANDIDATE, SECURE, 2000U);
    assert(result.status.state == WALLPAPER_REBIND_STATE_ERROR);
    assert(result.status.error == WALLPAPER_REBIND_ERROR_PERSIST_FAILED);
    assert(fixture.service.journal_faulted);
    assert(fixture.fake.journal.present);
    assert(wallpaper_owner_store_matches(&fixture.owners, NEW_OWNER));
    assert(fixture.fake.old_bond_exists);
    assert(fixture.fake.candidate_bond_live);

    reboot_fixture_service(&fixture);
    reset_ops(&fixture.fake);
    assert(wallpaper_rebind_service_reconcile_boot(&fixture.service));
    assert(wallpaper_owner_store_matches(&fixture.owners, NEW_OWNER));
    assert(!fixture.fake.old_bond_exists);
    assert(fixture.fake.candidate_bond_live);
    assert(!fixture.fake.journal.present);
    assert(!fixture.service.journal_faulted);
}

static void test_disconnect_after_authorization_rechecks_exact_candidate_before_commit(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &DISTINCT_CANDIDATE);
    publish_armed(&fixture, arm_request(&fixture, &DISTINCT_CANDIDATE));
    reset_ops(&fixture.fake);
    fixture.fake.candidate_exists = true;
    fixture.fake.candidate_bond_live = true;
    fixture.fake.invalidate_candidate_after_authorize = true;

    const wallpaper_rebind_result_t result =
        wallpaper_rebind_service_secured(
            &fixture.service, &DISTINCT_CANDIDATE, SECURE, 2000U);
    assert(result.status_ready);
    assert(result.status.state == WALLPAPER_REBIND_STATE_ERROR);
    assert(result.status.error == WALLPAPER_REBIND_ERROR_INTERNAL);
    assert(!result.authorize_candidate);
    assert(wallpaper_owner_store_matches(&fixture.owners, OLD_OWNER));
    assert(fixture.fake.old_bond_exists);
    assert(!fixture.fake.candidate_bond_live);
    assert(!fixture.fake.candidate_authorized);
    assert(!fixture.fake.journal.present);
    assert(fixture.fake.operation_calls[OP_JOURNAL_WRITE] == 0U);
    assert(fixture.fake.operation_calls[OP_ABORT_STAGING] == 0U);
}

static void test_deauthorize_failure_preserves_forward_recovery_state(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &DISTINCT_CANDIDATE);
    publish_armed(&fixture, arm_request(&fixture, &DISTINCT_CANDIDATE));
    reset_ops(&fixture.fake);
    fixture.fake.candidate_exists = true;
    fixture.fake.candidate_bond_live = true;
    fixture.fake.invalidate_candidate_after_authorize = true;
    fixture.fake.fail_deauthorize = true;

    const wallpaper_rebind_result_t result =
        wallpaper_rebind_service_secured(
            &fixture.service, &DISTINCT_CANDIDATE, SECURE, 2000U);
    assert(result.status_ready);
    assert(result.status.state == WALLPAPER_REBIND_STATE_ERROR);
    assert(result.status.error == WALLPAPER_REBIND_ERROR_INTERNAL);
    assert(wallpaper_owner_store_matches(&fixture.owners, NEW_OWNER));
    assert(fixture.fake.old_bond_exists);
    assert(fixture.fake.candidate_bond_live);
    assert(fixture.fake.candidate_authorized);
    assert(fixture.fake.journal.present);
    assert(fixture.fake.operation_calls[
               OP_DEAUTHORIZE_CANDIDATE] == 1U);
    assert(fixture.fake.operation_calls[OP_DELETE_CANDIDATE] == 0U);
    assert(fixture.fake.operation_calls[OP_RESTORE_OLD] == 0U);
    assert(fixture.fake.operation_calls[OP_RECONCILE_BONDS] == 0U);
    assert(fixture.fake.operation_calls[OP_CLEAR_JOURNAL] == 0U);
}

static void test_boot_reconcile_port_failure_keeps_recovery_journal(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &SAME_CANDIDATE);
    (void)arm_request(&fixture, &SAME_CANDIDATE);
    fixture.fake.candidate_bond_live = true;
    reboot_fixture_service(&fixture);
    reset_ops(&fixture.fake);
    fixture.fake.fail_reconcile = true;
    assert(!wallpaper_rebind_service_reconcile_boot(&fixture.service));
    assert(fixture.fake.journal.present);
    for (size_t index = 0U; index < fixture.fake.op_count; ++index) {
        assert(fixture.fake.ops[index] != OP_CLEAR_JOURNAL);
        assert(fixture.fake.ops[index] != OP_ABORT_STAGING);
    }

    fixture.fake.fail_reconcile = false;
    reset_ops(&fixture.fake);
    assert(wallpaper_rebind_service_reconcile_boot(&fixture.service));
    assert(!fixture.fake.journal.present);
}

static void test_no_journal_boot_owner_read_failure_never_prunes_bonds(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &DISTINCT_CANDIDATE);
    reset_ops(&fixture.fake);
    fixture.fake.fail_owner_get_mask = UINT32_C(1);
    reboot_fixture_service(&fixture);
    assert(!wallpaper_owner_store_has_owner(&fixture.owners));

    reset_ops(&fixture.fake);
    fixture.fake.fail_owner_get_mask = UINT32_C(1);
    assert(!wallpaper_rebind_service_reconcile_boot(&fixture.service));
    const operation_t failed_ops[] = {OP_CLEAR_PASSKEY};
    expect_ops(&fixture.fake, failed_ops, ARRAY_SIZE(failed_ops));
    assert(fixture.fake.old_bond_exists);

    reset_ops(&fixture.fake);
    fixture.fake.fail_owner_get_mask = 0U;
    assert(wallpaper_rebind_service_reconcile_boot(&fixture.service));
    const operation_t recovered_ops[] = {
        OP_CLEAR_PASSKEY, OP_RECONCILE_BONDS,
    };
    expect_ops(
        &fixture.fake, recovered_ops, ARRAY_SIZE(recovered_ops));
    assert(fixture.fake.reconciled_owner_present);
    assert(identities_equal(
        fixture.fake.reconciled_owner, OLD_OWNER));
    assert(wallpaper_owner_store_matches(&fixture.owners, OLD_OWNER));
    assert(fixture.fake.old_bond_exists);
}

static void test_committed_boot_reopens_durable_owner_after_read_recovery(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &DISTINCT_CANDIDATE);
    publish_armed(&fixture, arm_request(&fixture, &DISTINCT_CANDIDATE));
    fixture.fake.candidate_exists = true;
    fixture.fake.candidate_bond_live = true;
    fixture.fake.fail_delete_old = true;
    const wallpaper_rebind_result_t committed =
        wallpaper_rebind_service_secured(
            &fixture.service, &DISTINCT_CANDIDATE, SECURE, 2000U);
    assert(committed.status.state == WALLPAPER_REBIND_STATE_ERROR);
    assert(fixture.fake.journal.present);

    reset_ops(&fixture.fake);
    fixture.fake.fail_owner_get_mask = UINT32_C(1);
    reboot_fixture_service(&fixture);
    assert(!wallpaper_owner_store_has_owner(&fixture.owners));
    reset_ops(&fixture.fake);
    fixture.fake.fail_owner_get_mask = UINT32_C(1);
    assert(!wallpaper_rebind_service_reconcile_boot(&fixture.service));
    const operation_t failed_ops[] = {OP_CLEAR_PASSKEY};
    expect_ops(&fixture.fake, failed_ops, ARRAY_SIZE(failed_ops));
    assert(fixture.fake.journal.present);

    reset_ops(&fixture.fake);
    fixture.fake.fail_owner_get_mask = 0U;
    fixture.fake.fail_delete_old = false;
    assert(wallpaper_rebind_service_reconcile_boot(&fixture.service));
    const operation_t recovered_ops[] = {
        OP_CLEAR_PASSKEY, OP_RECONCILE_BONDS,
        OP_ABORT_STAGING, OP_CLEAR_JOURNAL,
    };
    expect_ops(
        &fixture.fake, recovered_ops, ARRAY_SIZE(recovered_ops));
    assert(fixture.fake.reconciled_owner_present);
    assert(identities_equal(
        fixture.fake.reconciled_owner, NEW_OWNER));
    assert(wallpaper_owner_store_matches(&fixture.owners, NEW_OWNER));
    assert(!fixture.fake.journal.present);
}

static void test_corrupt_journal_and_stale_mismatch_fail_closed(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &SAME_CANDIDATE);
    wallpaper_rebind_journal_record_t record = journal_record(OLD_OWNER, 2U);
    persist_journal_record(&fixture, &record);
    uint8_t valid_journal[WALLPAPER_REBIND_JOURNAL_BYTES];
    memcpy(valid_journal, fixture.fake.journal.bytes,
           sizeof(valid_journal));
    fixture.fake.journal.bytes[0] ^= 0xffU;
    uint8_t corrupt_journal[WALLPAPER_REBIND_JOURNAL_BYTES];
    memcpy(corrupt_journal, fixture.fake.journal.bytes,
           sizeof(corrupt_journal));
    reset_ops(&fixture.fake);
    assert(!wallpaper_rebind_service_reconcile_boot(&fixture.service));
    const operation_t corrupt_ops[] = {OP_CLEAR_PASSKEY};
    expect_ops(&fixture.fake, corrupt_ops, ARRAY_SIZE(corrupt_ops));
    assert(fixture.fake.journal.present);
    assert(memcmp(corrupt_journal, fixture.fake.journal.bytes,
                  sizeof(corrupt_journal)) == 0);

    memcpy(fixture.fake.journal.bytes, valid_journal,
           sizeof(valid_journal));
    uint32_t advanced = 0U;
    assert(wallpaper_rebind_journal_next_generation(
        &fixture.kv, &advanced));
    reset_ops(&fixture.fake);
    assert(!wallpaper_rebind_service_reconcile_boot(&fixture.service));
    const operation_t stale_ops[] = {
        OP_CLEAR_PASSKEY,
    };
    expect_ops(&fixture.fake, stale_ops, ARRAY_SIZE(stale_ops));
    assert(fixture.fake.journal.present);
}

static void test_failed_armed_publication_rolls_back_and_disconnects_once(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &SAME_CANDIDATE);
    wallpaper_rebind_result_t armed = arm_request(&fixture, &SAME_CANDIDATE);
    reset_ops(&fixture.fake);

    wallpaper_rebind_result_t stale =
        wallpaper_rebind_service_status_completed(
            &fixture.service, armed.status_token + 1U, false);
    assert(!stale.status_ready && !stale.ui_ready);
    expect_ops(&fixture.fake, NULL, 0U);

    wallpaper_rebind_result_t result =
        wallpaper_rebind_service_status_completed(
            &fixture.service, armed.status_token, false);
    const operation_t rollback_ops[] = {
        OP_CLEAR_PASSKEY, OP_DELETE_CANDIDATE, OP_RESTORE_OLD,
        OP_RECONCILE_BONDS, OP_CLEAR_JOURNAL, OP_DISCONNECT,
    };
    expect_ops(&fixture.fake, rollback_ops, ARRAY_SIZE(rollback_ops));
    assert(result.ui_ready);
    assert(!result.status_ready);
    assert(!fixture.fake.passkey_armed);
    assert(fixture.fake.old_bond_exists);

    reset_ops(&fixture.fake);
    stale = wallpaper_rebind_service_status_completed(
        &fixture.service, armed.status_token, false);
    assert(!stale.status_ready && !stale.ui_ready);
    expect_ops(&fixture.fake, NULL, 0U);
}

static void test_busy_status_does_not_replace_armed_completion_token(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &SAME_CANDIDATE);
    const wallpaper_rebind_result_t armed = arm_request(
        &fixture, &SAME_CANDIDATE);
    wallpaper_rebind_request_t other = REQUEST;
    other.nonce[0] ^= 0xffU;
    const wallpaper_rebind_result_t busy =
        wallpaper_rebind_service_request(
            &fixture.service, &SAME_CANDIDATE,
            &other, 777777U, 2000U);
    assert(busy.status_ready && busy.status_token != 0U);
    assert(busy.status.state == WALLPAPER_REBIND_STATE_BUSY);
    assert(busy.status.error == WALLPAPER_REBIND_ERROR_BUSY);

    reset_ops(&fixture.fake);
    const wallpaper_rebind_result_t regular_completed =
        wallpaper_rebind_service_status_completed(
            &fixture.service, busy.status_token, true);
    assert(!regular_completed.ui_ready);
    expect_ops(&fixture.fake, NULL, 0U);

    const wallpaper_rebind_result_t armed_failed =
        wallpaper_rebind_service_status_completed(
            &fixture.service, armed.status_token, false);
    assert(armed_failed.ui_ready);
    assert(!fixture.fake.passkey_armed);
    assert(fixture.fake.old_bond_exists);
    assert(fixture.fake.ops[fixture.fake.op_count - 1U] == OP_DISCONNECT);
}

typedef enum {
    DEFER_SECURITY_SUCCESS,
    DEFER_CANCEL,
    DEFER_TIMEOUT,
    DEFER_DISCONNECT,
    DEFER_CLOSE,
} deferred_trigger_t;

static wallpaper_rebind_result_t trigger_terminal_while_armed_pending(
    fixture_t *fixture, deferred_trigger_t trigger)
{
    if (trigger == DEFER_SECURITY_SUCCESS) {
        fixture->fake.candidate_exists = true;
        fixture->fake.candidate_bond_live = true;
        return wallpaper_rebind_service_secured(
            &fixture->service, &DISTINCT_CANDIDATE, SECURE, 2000U);
    }
    if (trigger == DEFER_CANCEL) {
        wallpaper_rebind_request_t cancel = REQUEST;
        cancel.opcode = WALLPAPER_REBIND_OPCODE_CANCEL;
        return wallpaper_rebind_service_request(
            &fixture->service, &DISTINCT_CANDIDATE,
            &cancel, 0U, 2000U);
    }
    if (trigger == DEFER_TIMEOUT) {
        return wallpaper_rebind_service_poll(
            &fixture->service, 31000U);
    }
    if (trigger == DEFER_DISCONNECT) {
        return wallpaper_rebind_service_disconnect(
            &fixture->service, &DISTINCT_CANDIDATE, 2000U);
    }
    return wallpaper_rebind_service_close(&fixture->service);
}

static void test_terminal_is_deferred_behind_live_armed_token(void)
{
    for (deferred_trigger_t trigger = DEFER_SECURITY_SUCCESS;
         trigger <= DEFER_CLOSE;
         trigger = (deferred_trigger_t)(trigger + 1)) {
        for (unsigned publish_armed_status = 0U;
             publish_armed_status < 2U; ++publish_armed_status) {
            fixture_t fixture;
            fixture_init(&fixture, true, &DISTINCT_CANDIDATE);
            const wallpaper_rebind_result_t armed =
                arm_request(&fixture, &DISTINCT_CANDIDATE);
            assert(armed.status_ready && armed.status_token != 0U);

            const wallpaper_rebind_result_t terminal =
                trigger_terminal_while_armed_pending(&fixture, trigger);
            assert(!terminal.status_ready);
            assert(terminal.status_token == 0U);

            reset_ops(&fixture.fake);
            const wallpaper_rebind_result_t after_armed =
                wallpaper_rebind_service_status_completed(
                    &fixture.service, armed.status_token,
                    publish_armed_status != 0U);
            if (publish_armed_status == 0U) {
                assert(!after_armed.status_ready);
                const operation_t expected[] = {OP_DISCONNECT};
                expect_ops(
                    &fixture.fake, expected, ARRAY_SIZE(expected));
            } else {
                assert(after_armed.status_ready);
                assert(after_armed.status_token != 0U);
                assert(after_armed.status_token != armed.status_token);
                assert(after_armed.status.state ==
                       (trigger == DEFER_SECURITY_SUCCESS
                            ? WALLPAPER_REBIND_STATE_SUCCEEDED
                            : trigger == DEFER_TIMEOUT
                                  ? WALLPAPER_REBIND_STATE_EXPIRED
                                  : WALLPAPER_REBIND_STATE_CANCELED));
                expect_ops(&fixture.fake, NULL, 0U);
                const wallpaper_rebind_result_t completed =
                    wallpaper_rebind_service_status_completed(
                        &fixture.service,
                        after_armed.status_token, true);
                assert(completed.ui_ready);
                assert(completed.disconnect_after_notify);
                assert(fixture.fake.op_count == 0U);
            }
            const wallpaper_rebind_result_t stale =
                wallpaper_rebind_service_status_completed(
                    &fixture.service, armed.status_token, true);
            assert(!stale.status_ready && !stale.ui_ready);
        }
    }
}

static void test_deferred_terminal_blocks_new_transaction_and_keeps_cause(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &DISTINCT_CANDIDATE);
    const wallpaper_rebind_result_t armed =
        arm_request(&fixture, &DISTINCT_CANDIDATE);
    wallpaper_rebind_request_t cancel = REQUEST;
    cancel.opcode = WALLPAPER_REBIND_OPCODE_CANCEL;
    const wallpaper_rebind_result_t deferred =
        wallpaper_rebind_service_request(
            &fixture.service, &DISTINCT_CANDIDATE,
            &cancel, 0U, 2000U);
    assert(!deferred.status_ready);

    reset_ops(&fixture.fake);
    const wallpaper_rebind_result_t blocked =
        arm_request(&fixture, &DISTINCT_CANDIDATE);
    assert(blocked.status_ready);
    assert(blocked.status.state == WALLPAPER_REBIND_STATE_BUSY);
    assert(blocked.status.error == WALLPAPER_REBIND_ERROR_BUSY);
    expect_ops(&fixture.fake, NULL, 0U);

    const wallpaper_rebind_result_t promoted =
        wallpaper_rebind_service_status_completed(
            &fixture.service, armed.status_token, true);
    assert(promoted.status_ready);
    assert(promoted.status.state == WALLPAPER_REBIND_STATE_CANCELED);
    assert(promoted.status.error == WALLPAPER_REBIND_ERROR_NONE);
}

static void test_terminal_completion_cannot_be_superseded_by_new_request(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &DISTINCT_CANDIDATE);
    publish_armed(&fixture, arm_request(&fixture, &DISTINCT_CANDIDATE));
    wallpaper_rebind_request_t cancel = REQUEST;
    cancel.opcode = WALLPAPER_REBIND_OPCODE_CANCEL;
    const wallpaper_rebind_result_t terminal =
        wallpaper_rebind_service_request(
            &fixture.service, &DISTINCT_CANDIDATE,
            &cancel, 0U, 2000U);
    assert(terminal.status_ready);

    reset_ops(&fixture.fake);
    const wallpaper_rebind_result_t blocked = arm_request(
        &fixture, &DISTINCT_CANDIDATE);
    assert(blocked.status_ready && blocked.status_token != 0U);
    assert(blocked.status.state == WALLPAPER_REBIND_STATE_BUSY);
    assert(blocked.status.error == WALLPAPER_REBIND_ERROR_BUSY);
    expect_ops(&fixture.fake, NULL, 0U);

    const wallpaper_rebind_result_t completed =
        wallpaper_rebind_service_status_completed(
            &fixture.service, terminal.status_token, true);
    assert(completed.disconnect_after_notify);
}

static void test_distinct_cancel_deletes_partial_candidate_bond(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &DISTINCT_CANDIDATE);
    publish_armed(&fixture, arm_request(&fixture, &DISTINCT_CANDIDATE));
    reset_ops(&fixture.fake);
    fixture.fake.candidate_bond_live = true;
    wallpaper_rebind_request_t cancel = REQUEST;
    cancel.opcode = WALLPAPER_REBIND_OPCODE_CANCEL;
    const wallpaper_rebind_result_t result =
        wallpaper_rebind_service_request(
            &fixture.service, &DISTINCT_CANDIDATE,
            &cancel, 0U, 2000U);
    assert(result.status.state == WALLPAPER_REBIND_STATE_CANCELED);
    assert(!fixture.fake.candidate_bond_live);
    assert(fixture.fake.old_bond_exists);
    for (size_t index = 0U; index < fixture.fake.op_count; ++index) {
        assert(fixture.fake.ops[index] != OP_ABORT_STAGING);
    }
}

static void test_failed_terminal_publication_disconnects_exact_candidate(void)
{
    fixture_t fixture;
    fixture_init(&fixture, false, &DISTINCT_CANDIDATE);
    publish_armed(&fixture, arm_request(&fixture, &DISTINCT_CANDIDATE));
    reset_ops(&fixture.fake);
    fixture.fake.candidate_exists = true;
    fixture.fake.candidate_bond_live = true;
    const wallpaper_rebind_result_t succeeded =
        wallpaper_rebind_service_secured(
            &fixture.service, &DISTINCT_CANDIDATE, SECURE, 2000U);
    assert(succeeded.status.state == WALLPAPER_REBIND_STATE_SUCCEEDED);
    reset_ops(&fixture.fake);

    const wallpaper_rebind_result_t completed =
        wallpaper_rebind_service_status_completed(
            &fixture.service, succeeded.status_token, false);
    assert(completed.ui_ready);
    const operation_t expected[] = {OP_DISCONNECT};
    expect_ops(&fixture.fake, expected, ARRAY_SIZE(expected));
    assert(fixture.fake.disconnected_candidate.session_epoch ==
           DISTINCT_CANDIDATE.session_epoch);
    assert(fixture.fake.disconnected_candidate.connection_incarnation ==
           DISTINCT_CANDIDATE.connection_incarnation);
    assert(fixture.fake.disconnected_candidate.transport_generation ==
           DISTINCT_CANDIDATE.transport_generation);
    assert(fixture.fake.disconnected_candidate.connection_handle ==
           DISTINCT_CANDIDATE.connection_handle);
    assert(identities_equal(
        fixture.fake.disconnected_candidate.peer,
        DISTINCT_CANDIDATE.peer));
    const wallpaper_rebind_result_t duplicate =
        wallpaper_rebind_service_status_completed(
            &fixture.service, succeeded.status_token, false);
    assert(!duplicate.status_ready && !duplicate.ui_ready);
    assert(!duplicate.candidate_ready);
    expect_ops(&fixture.fake, expected, ARRAY_SIZE(expected));
}

static void test_factory_reset_clears_owner_bond_and_journal(void)
{
    fixture_t fixture;
    fixture_init(&fixture, true, &DISTINCT_CANDIDATE);
    (void)arm_request(&fixture, &DISTINCT_CANDIDATE);
    assert(fixture.fake.journal.present);
    assert(fixture.fake.sequence.present);
    fixture.fake.candidate_bond_live = true;
    reset_ops(&fixture.fake);
    assert(wallpaper_rebind_service_factory_reset(&fixture.service));
    assert(!wallpaper_owner_store_has_owner(&fixture.owners));
    assert(!fixture.fake.old_bond_exists);
    assert(!fixture.fake.candidate_bond_live);
    assert(!fixture.fake.journal.present);
    assert(!fixture.fake.sequence.present);
}

int main(void)
{
    test_no_owner_claim_and_pairing_ui();
    test_distinct_identity_resolution_preserves_transaction_and_secures();
    test_identity_resolution_journal_rewrite_failure_faults_closed();
    test_resolution_to_previous_owner_rolls_back_fail_closed();
    test_identity_collision_disconnect_is_a_safe_barrier();
    test_identity_collision_failed_armed_publication_disconnects_once();
    test_identity_collision_rejects_stale_barriers();
    test_identity_collision_timeout_cancel_and_close_wait_for_disconnect();
    test_identity_collision_cleanup_failure_retains_prepared();
    test_distinct_identity_uses_second_bond_slot();
    test_same_identity_journals_before_delete_and_retry_is_idempotent();
    test_journal_failure_precedes_old_bond_deletion();
    test_old_bond_delete_failure_restores_verified_snapshot();
    test_all_unsuccessful_paths_restore_without_aborting_staging();
    test_disconnect_recovery_keeps_exact_candidate_while_status_pending();
    test_ordinary_disconnect_recovers_without_prepared_journal();
    test_candidate_or_owner_persistence_failure_rolls_back();
    test_authorization_failure_rolls_back_before_commit();
    test_disconnect_after_authorization_rechecks_exact_candidate_before_commit();
    test_deauthorize_failure_preserves_forward_recovery_state();
    test_prepared_boot_forwards_durable_owner_commit();
    test_post_commit_abort_failure_keeps_new_owner_and_retries();
    test_recovery_journal_blocks_next_transaction();
    test_boot_reconciliation_matrix();
    test_distinct_reboot_reconciles_to_durable_owner();
    test_resolved_identity_reboot_reconciles_forward();
    test_reboot_rejects_unrelated_durable_owner();
    test_owner_committed_mark_failure_restores_old_bond();
    test_same_identity_committed_readback_ambiguity_preserves_new_keys();
    test_distinct_owner_commit_mark_failure_recovers_forward();
    test_boot_reconcile_port_failure_keeps_recovery_journal();
    test_no_journal_boot_owner_read_failure_never_prunes_bonds();
    test_committed_boot_reopens_durable_owner_after_read_recovery();
    test_corrupt_journal_and_stale_mismatch_fail_closed();
    test_failed_armed_publication_rolls_back_and_disconnects_once();
    test_busy_status_does_not_replace_armed_completion_token();
    test_terminal_is_deferred_behind_live_armed_token();
    test_deferred_terminal_blocks_new_transaction_and_keeps_cause();
    test_owner_commit_readback_failure_is_recovered_durably();
    test_terminal_completion_cannot_be_superseded_by_new_request();
    test_distinct_cancel_deletes_partial_candidate_bond();
    test_failed_terminal_publication_disconnects_exact_candidate();
    test_factory_reset_clears_owner_bond_and_journal();
    puts("WALLPAPER_REBIND_SERVICE_TESTS_OK cases=37 fixed_heap=none");
    return 0;
}
