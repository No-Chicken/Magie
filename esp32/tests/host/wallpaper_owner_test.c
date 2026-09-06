#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "eebadge/storage.h"
#include "wallpaper_owner_store.h"

#define FAKE_KV_CAPACITY 256U

typedef struct {
    uint8_t durable[FAKE_KV_CAPACITY];
    size_t durable_length;
    uint8_t pending[FAKE_KV_CAPACITY];
    size_t pending_length;
    bool durable_present;
    bool pending_present;
    bool erase_pending;
} fake_kv_slot_t;

typedef struct {
    fake_kv_slot_t owner;
    fake_kv_slot_t journal;
    unsigned gets;
    unsigned sets;
    unsigned erases;
    unsigned commits;
    unsigned discards;
    unsigned fail_get_call;
    unsigned fail_set_call;
    unsigned fail_erase_call;
    unsigned fail_commit_call;
    unsigned suppress_commit_apply_call;
    unsigned fail_discard_call;
    bool probe_error;
    bool corrupt_reads;
} fake_kv_t;

static fake_kv_slot_t *fake_slot(fake_kv_t *fake, const char *key)
{
    if (fake == NULL || key == NULL) {
        return NULL;
    }
    if (strcmp(key, WALLPAPER_OWNER_STORE_KEY) == 0) {
        return &fake->owner;
    }
    if (strcmp(key, "wp_rebind_v1") == 0) {
        return &fake->journal;
    }
    return NULL;
}

static bool fails_on(unsigned call, unsigned fail_call)
{
    return fail_call != 0U && call == fail_call;
}

static eebadge_kv_probe_result_t fake_probe(
    void *ctx, const char *key)
{
    fake_kv_t *fake = ctx;
    fake_kv_slot_t *slot = fake_slot(fake, key);
    if (fake == NULL || slot == NULL || fake->probe_error) {
        return EEBADGE_PROBE_ERROR;
    }
    return slot->durable_present
               ? EEBADGE_PROBE_PRESENT : EEBADGE_PROBE_ABSENT;
}

static bool fake_get(
    void *ctx, const char *key, void *value, size_t *length)
{
    fake_kv_t *fake = ctx;
    fake_kv_slot_t *slot = fake_slot(fake, key);
    if (fake == NULL) {
        return false;
    }
    ++fake->gets;
    const bool present = slot != NULL &&
        (slot->pending_present || slot->durable_present);
    const uint8_t *source = slot != NULL && slot->pending_present
                                ? slot->pending : slot->durable;
    const size_t source_length = slot != NULL && slot->pending_present
                                     ? slot->pending_length
                                     : slot->durable_length;
    if (slot == NULL || fails_on(fake->gets, fake->fail_get_call) ||
        value == NULL || length == NULL || !present ||
        *length < source_length) {
        return false;
    }
    memcpy(value, source, source_length);
    if (fake->corrupt_reads && source_length > 0U) {
        ((uint8_t *)value)[0] ^= 0xffU;
    }
    *length = source_length;
    return true;
}

static bool fake_set(
    void *ctx, const char *key, const void *value, size_t length)
{
    fake_kv_t *fake = ctx;
    fake_kv_slot_t *slot = fake_slot(fake, key);
    if (fake == NULL) {
        return false;
    }
    ++fake->sets;
    if (slot == NULL || fails_on(fake->sets, fake->fail_set_call) ||
        value == NULL || length > sizeof(slot->pending)) {
        return false;
    }
    memcpy(slot->pending, value, length);
    slot->pending_length = length;
    slot->pending_present = true;
    slot->erase_pending = false;
    return true;
}

static bool fake_erase(void *ctx, const char *key)
{
    fake_kv_t *fake = ctx;
    fake_kv_slot_t *slot = fake_slot(fake, key);
    if (fake == NULL) {
        return false;
    }
    ++fake->erases;
    if (slot == NULL || fails_on(fake->erases, fake->fail_erase_call)) {
        return false;
    }
    slot->erase_pending = true;
    slot->pending_present = false;
    return true;
}

static bool fake_commit(void *ctx)
{
    fake_kv_t *fake = ctx;
    if (fake == NULL) {
        return false;
    }
    ++fake->commits;
    if (fails_on(fake->commits, fake->fail_commit_call)) {
        return false;
    }
    const bool suppress_apply = fails_on(
        fake->commits, fake->suppress_commit_apply_call);
    fake_kv_slot_t *slots[] = {&fake->owner, &fake->journal};
    for (size_t index = 0U; index < 2U; ++index) {
        fake_kv_slot_t *slot = slots[index];
        if (!suppress_apply && slot->erase_pending) {
            memset(slot->durable, 0, sizeof(slot->durable));
            slot->durable_length = 0U;
            slot->durable_present = false;
        } else if (!suppress_apply && slot->pending_present) {
            memcpy(slot->durable, slot->pending, slot->pending_length);
            slot->durable_length = slot->pending_length;
            slot->durable_present = true;
        }
        slot->erase_pending = false;
        slot->pending_present = false;
    }
    return true;
}

static bool fake_discard_pending(void *ctx)
{
    fake_kv_t *fake = ctx;
    if (fake == NULL) {
        return false;
    }
    ++fake->discards;
    if (fails_on(fake->discards, fake->fail_discard_call)) {
        return false;
    }
    fake->owner.pending_present = false;
    fake->owner.erase_pending = false;
    fake->journal.pending_present = false;
    fake->journal.erase_pending = false;
    return true;
}

static eebadge_kv_store_t fake_store(fake_kv_t *fake)
{
    return (eebadge_kv_store_t){
        .probe = fake_probe,
        .get = fake_get,
        .set = fake_set,
        .erase = fake_erase,
        .commit = fake_commit,
        .discard_pending = fake_discard_pending,
        .ctx = fake,
    };
}

static wallpaper_owner_identity_t identity(
    const uint8_t *bytes, uint8_t length)
{
    wallpaper_owner_identity_t value = {0};
    assert(length <= sizeof(value.bytes));
    memcpy(value.bytes, bytes, length);
    value.length = length;
    return value;
}

static bool identities_equal(
    wallpaper_owner_identity_t left,
    wallpaper_owner_identity_t right)
{
    return left.length == right.length &&
           memcmp(left.bytes, right.bytes, left.length) == 0;
}

static wallpaper_owner_security_t secure_bond(void)
{
    return (wallpaper_owner_security_t){
        .encrypted = true,
        .authenticated = true,
        .bonded = true,
        .secure_connections = true,
    };
}

static wallpaper_owner_identity_t old_owner(void)
{
    static const uint8_t bytes[] = {
        0x01U, 0x10U, 0x20U, 0x30U, 0x40U, 0x50U, 0x60U,
    };
    return identity(bytes, sizeof(bytes));
}

static wallpaper_owner_identity_t new_owner(void)
{
    static const uint8_t bytes[] = {
        0x02U, 0x60U, 0x50U, 0x40U, 0x30U, 0x20U, 0x10U,
    };
    return identity(bytes, sizeof(bytes));
}

static void open_empty(
    fake_kv_t *fake, wallpaper_owner_store_t *store,
    eebadge_kv_store_t *kv)
{
    *kv = fake_store(fake);
    assert(wallpaper_owner_store_open(store, kv));
    assert(!wallpaper_owner_store_has_owner(store));
}

static void claim_old(
    fake_kv_t *fake, wallpaper_owner_store_t *store,
    eebadge_kv_store_t *kv)
{
    open_empty(fake, store, kv);
    const wallpaper_owner_identity_t owner = old_owner();
    assert(wallpaper_owner_store_replace(
        store, NULL, &owner, secure_bond()));
}

static void assert_owner_is(
    const wallpaper_owner_store_t *store,
    wallpaper_owner_identity_t expected)
{
    wallpaper_owner_identity_t actual = {0};
    assert(wallpaper_owner_store_get(store, &actual));
    assert(identities_equal(actual, expected));
}

static void test_initial_compare_and_replace_claims_and_reboots(void)
{
    fake_kv_t fake = {0};
    eebadge_kv_store_t kv;
    wallpaper_owner_store_t store;
    open_empty(&fake, &store, &kv);

    wallpaper_owner_identity_t output = {0};
    assert(!wallpaper_owner_store_get(&store, &output));
    const wallpaper_owner_identity_t owner = old_owner();
    assert(wallpaper_owner_store_replace(
        &store, NULL, &owner, secure_bond()));
    assert_owner_is(&store, owner);
    assert(fake.sets == 1U);
    assert(fake.commits == 1U);
    assert(fake.gets == 2U);

    wallpaper_owner_store_t rebooted;
    assert(wallpaper_owner_store_open(&rebooted, &kv));
    assert_owner_is(&rebooted, owner);
}

static void test_exact_expected_owner_is_replaced(void)
{
    fake_kv_t fake = {0};
    eebadge_kv_store_t kv;
    wallpaper_owner_store_t store;
    claim_old(&fake, &store, &kv);
    const wallpaper_owner_identity_t old_value = old_owner();
    const wallpaper_owner_identity_t new_value = new_owner();

    assert(wallpaper_owner_store_replace(
        &store, &old_value, &new_value, secure_bond()));
    assert_owner_is(&store, new_value);

    wallpaper_owner_store_t rebooted;
    assert(wallpaper_owner_store_open(&rebooted, &kv));
    assert_owner_is(&rebooted, new_value);
}

static void test_stale_expected_owner_rejects_without_writes(void)
{
    fake_kv_t fake = {0};
    eebadge_kv_store_t kv;
    wallpaper_owner_store_t store;
    claim_old(&fake, &store, &kv);
    const unsigned sets_before = fake.sets;
    const unsigned commits_before = fake.commits;
    const wallpaper_owner_identity_t stale = new_owner();
    const wallpaper_owner_identity_t replacement = old_owner();

    assert(!wallpaper_owner_store_replace(
        &store, &stale, &replacement, secure_bond()));
    assert(fake.sets == sets_before);
    assert(fake.commits == commits_before);
    assert_owner_is(&store, old_owner());

    fake_kv_t empty_fake = {0};
    wallpaper_owner_store_t empty_store;
    open_empty(&empty_fake, &empty_store, &kv);
    assert(!wallpaper_owner_store_replace(
        &empty_store, &stale, &replacement, secure_bond()));
    assert(empty_fake.sets == 0U);
    assert(empty_fake.commits == 0U);
}

static void test_replacement_requires_full_secure_bond(void)
{
    for (unsigned missing = 0U; missing < 4U; ++missing) {
        fake_kv_t fake = {0};
        eebadge_kv_store_t kv;
        wallpaper_owner_store_t store;
        claim_old(&fake, &store, &kv);
        const unsigned sets_before = fake.sets;
        wallpaper_owner_security_t security = secure_bond();
        bool *requirements[] = {
            &security.encrypted,
            &security.authenticated,
            &security.bonded,
            &security.secure_connections,
        };
        *requirements[missing] = false;
        const wallpaper_owner_identity_t expected = old_owner();
        const wallpaper_owner_identity_t replacement = new_owner();
        assert(!wallpaper_owner_store_replace(
            &store, &expected, &replacement, security));
        assert(fake.sets == sets_before);
        assert_owner_is(&store, expected);
    }
}

static void test_set_or_commit_failure_restores_in_memory_owner(void)
{
    for (unsigned operation = 0U; operation < 2U; ++operation) {
        fake_kv_t fake = {0};
        eebadge_kv_store_t kv;
        wallpaper_owner_store_t store;
        claim_old(&fake, &store, &kv);
        if (operation == 0U) {
            fake.fail_set_call = fake.sets + 1U;
        } else {
            fake.fail_commit_call = fake.commits + 1U;
        }
        const wallpaper_owner_identity_t expected = old_owner();
        const wallpaper_owner_identity_t replacement = new_owner();
        assert(!wallpaper_owner_store_replace(
            &store, &expected, &replacement, secure_bond()));
        assert(wallpaper_owner_store_status(&store) ==
               WALLPAPER_OWNER_STORE_UNUSABLE);
        assert(fake.discards == 1U);
        assert(!fake.owner.pending_present);
        wallpaper_owner_store_t reopened;
        assert(wallpaper_owner_store_open(&reopened, &kv));
        assert_owner_is(&reopened, expected);
    }
}

static void test_readback_failure_or_mismatch_restores_old_owner(void)
{
    for (unsigned mode = 0U; mode < 2U; ++mode) {
        fake_kv_t fake = {0};
        eebadge_kv_store_t kv;
        wallpaper_owner_store_t store;
        claim_old(&fake, &store, &kv);
        if (mode == 0U) {
            fake.fail_get_call = fake.gets + 1U;
        } else {
            fake.corrupt_reads = true;
        }
        const wallpaper_owner_identity_t expected = old_owner();
        const wallpaper_owner_identity_t replacement = new_owner();
        assert(!wallpaper_owner_store_replace(
            &store, &expected, &replacement, secure_bond()));
        assert(wallpaper_owner_store_status(&store) ==
               WALLPAPER_OWNER_STORE_UNUSABLE);
        assert(fake.discards == 1U);
        fake.corrupt_reads = false;
        wallpaper_owner_store_t reopened;
        assert(wallpaper_owner_store_open(&reopened, &kv));
        assert_owner_is(&reopened, expected);
    }
}

static void test_authorize_uses_verified_claim_and_factory_reset(void)
{
    fake_kv_t fake = {0};
    eebadge_kv_store_t kv;
    wallpaper_owner_store_t store;
    open_empty(&fake, &store, &kv);
    const wallpaper_owner_identity_t owner = old_owner();
    assert(wallpaper_owner_store_authorize(
               &store, owner, secure_bond()) ==
           WALLPAPER_OWNER_DECISION_CLAIMED);
    assert(wallpaper_owner_store_authorize(
               &store, owner, secure_bond()) ==
           WALLPAPER_OWNER_DECISION_OWNER);
    assert(wallpaper_owner_store_authorize(
               &store, new_owner(), secure_bond()) ==
           WALLPAPER_OWNER_DECISION_NOT_OWNER);
    assert(wallpaper_owner_store_factory_reset(&store));
    assert(!wallpaper_owner_store_has_owner(&store));

    wallpaper_owner_store_t rebooted;
    assert(wallpaper_owner_store_open(&rebooted, &kv));
    assert(!wallpaper_owner_store_has_owner(&rebooted));
}

static void test_corrupt_owner_record_fails_closed(void)
{
    fake_kv_t fake = {0};
    fake.owner.durable[0] = 0xdeU;
    fake.owner.durable[1] = 0xadU;
    fake.owner.durable_length = 2U;
    fake.owner.durable_present = true;
    const eebadge_kv_store_t kv = fake_store(&fake);
    wallpaper_owner_store_t store;
    assert(!wallpaper_owner_store_open(&store, &kv));
}

static void test_owner_read_error_fails_closed_instead_of_claimable(void)
{
    fake_kv_t fake = {.probe_error = true};
    const eebadge_kv_store_t kv = fake_store(&fake);
    wallpaper_owner_store_t store;
    assert(!wallpaper_owner_store_open(&store, &kv));
}

static void test_every_replace_ambiguity_faults_until_reopen(void)
{
    for (unsigned phase = 0U; phase < 5U; ++phase) {
        fake_kv_t fake = {0};
        eebadge_kv_store_t kv;
        wallpaper_owner_store_t store;
        claim_old(&fake, &store, &kv);
        if (phase == 0U) {
            fake.fail_set_call = fake.sets + 1U;
        } else if (phase == 1U) {
            fake.fail_get_call = fake.gets + 1U;
        } else if (phase == 2U) {
            fake.fail_commit_call = fake.commits + 1U;
        } else if (phase == 3U) {
            fake.fail_get_call = fake.gets + 2U;
        } else {
            fake.fail_set_call = fake.sets + 1U;
            fake.fail_discard_call = fake.discards + 1U;
        }
        const wallpaper_owner_identity_t expected = old_owner();
        const wallpaper_owner_identity_t replacement = new_owner();
        assert(!wallpaper_owner_store_replace(
            &store, &expected, &replacement, secure_bond()));
        assert(wallpaper_owner_store_status(&store) ==
               WALLPAPER_OWNER_STORE_UNUSABLE);
        assert(!wallpaper_owner_store_replace(
            &store, &expected, &replacement, secure_bond()));
        assert(!wallpaper_owner_store_factory_reset(&store));

        wallpaper_owner_store_t reopened;
        assert(wallpaper_owner_store_open(&reopened, &kv));
        if (phase == 3U) {
            assert_owner_is(&reopened, replacement);
        } else {
            assert_owner_is(&reopened, expected);
        }
    }
}

static void test_factory_reset_requires_durable_absence(void)
{
    for (unsigned phase = 0U; phase < 2U; ++phase) {
        fake_kv_t fake = {0};
        eebadge_kv_store_t kv;
        wallpaper_owner_store_t store;
        claim_old(&fake, &store, &kv);
        if (phase == 0U) {
            fake.suppress_commit_apply_call = fake.commits + 1U;
        } else {
            fake.probe_error = true;
        }
        assert(!wallpaper_owner_store_factory_reset(&store));
        assert(wallpaper_owner_store_status(&store) ==
               WALLPAPER_OWNER_STORE_UNUSABLE);
        assert(!wallpaper_owner_store_factory_reset(&store));
    }
}

int main(void)
{
    test_initial_compare_and_replace_claims_and_reboots();
    test_exact_expected_owner_is_replaced();
    test_stale_expected_owner_rejects_without_writes();
    test_replacement_requires_full_secure_bond();
    test_set_or_commit_failure_restores_in_memory_owner();
    test_readback_failure_or_mismatch_restores_old_owner();
    test_authorize_uses_verified_claim_and_factory_reset();
    test_corrupt_owner_record_fails_closed();
    test_owner_read_error_fails_closed_instead_of_claimable();
    test_every_replace_ambiguity_faults_until_reopen();
    test_factory_reset_requires_durable_absence();
    puts("WALLPAPER_OWNER_TESTS_OK cases=11 compare_replace=verified durable_erase=verified fault_latch=closed");
    return 0;
}
