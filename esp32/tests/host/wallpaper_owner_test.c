#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "eebadge/storage.h"
#include "wallpaper_owner_store.h"

typedef struct {
    uint8_t durable[128];
    size_t durable_length;
    uint8_t pending[128];
    size_t pending_length;
    bool durable_present;
    bool pending_present;
    bool erase_pending;
    bool fail_commit;
    bool fail_read;
    unsigned commits;
} fake_kv_t;

static eebadge_kv_probe_result_t fake_probe(
    void *ctx, const char *key)
{
    fake_kv_t *fake = ctx;
    assert(strcmp(key, WALLPAPER_OWNER_STORE_KEY) == 0);
    return fake->durable_present
               ? EEBADGE_PROBE_PRESENT : EEBADGE_PROBE_ABSENT;
}

static bool fake_get(
    void *ctx, const char *key, void *value, size_t *length)
{
    fake_kv_t *fake = ctx;
    assert(strcmp(key, WALLPAPER_OWNER_STORE_KEY) == 0);
    if (fake->fail_read || !fake->durable_present || length == NULL ||
        *length < fake->durable_length) {
        return false;
    }
    memcpy(value, fake->durable, fake->durable_length);
    *length = fake->durable_length;
    return true;
}

static bool fake_set(
    void *ctx, const char *key, const void *value, size_t length)
{
    fake_kv_t *fake = ctx;
    assert(strcmp(key, WALLPAPER_OWNER_STORE_KEY) == 0);
    if (value == NULL || length > sizeof(fake->pending)) {
        return false;
    }
    memcpy(fake->pending, value, length);
    fake->pending_length = length;
    fake->pending_present = true;
    fake->erase_pending = false;
    return true;
}

static bool fake_erase(void *ctx, const char *key)
{
    fake_kv_t *fake = ctx;
    assert(strcmp(key, WALLPAPER_OWNER_STORE_KEY) == 0);
    fake->erase_pending = true;
    fake->pending_present = false;
    return true;
}

static bool fake_commit(void *ctx)
{
    fake_kv_t *fake = ctx;
    ++fake->commits;
    if (fake->fail_commit) {
        return false;
    }
    if (fake->erase_pending) {
        memset(fake->durable, 0, sizeof(fake->durable));
        fake->durable_length = 0U;
        fake->durable_present = false;
    } else if (fake->pending_present) {
        memcpy(fake->durable, fake->pending, fake->pending_length);
        fake->durable_length = fake->pending_length;
        fake->durable_present = true;
    }
    fake->erase_pending = false;
    fake->pending_present = false;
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

static wallpaper_owner_security_t secure_bond(void)
{
    return (wallpaper_owner_security_t){
        .encrypted = true,
        .authenticated = true,
        .bonded = true,
        .secure_connections = true,
    };
}

static void test_first_secure_peer_claims_and_persists(void)
{
    static const uint8_t owner_bytes[] = {
        0x01U, 0x10U, 0x20U, 0x30U, 0x40U, 0x50U, 0x60U,
    };
    fake_kv_t fake = {0};
    const eebadge_kv_store_t kv = fake_store(&fake);
    wallpaper_owner_store_t store;
    assert(wallpaper_owner_store_open(&store, &kv));
    assert(!wallpaper_owner_store_has_owner(&store));

    const wallpaper_owner_identity_t owner =
        identity(owner_bytes, sizeof(owner_bytes));
    assert(wallpaper_owner_store_authorize(
               &store, owner, secure_bond()) ==
           WALLPAPER_OWNER_DECISION_CLAIMED);
    assert(wallpaper_owner_store_has_owner(&store));
    assert(wallpaper_owner_store_matches(&store, owner));
    assert(fake.commits == 1U);

    wallpaper_owner_store_t after_reboot;
    assert(wallpaper_owner_store_open(&after_reboot, &kv));
    assert(wallpaper_owner_store_authorize(
               &after_reboot, owner, secure_bond()) ==
           WALLPAPER_OWNER_DECISION_OWNER);

    wallpaper_owner_store_t after_normal_upgrade;
    assert(wallpaper_owner_store_open(&after_normal_upgrade, &kv));
    assert(wallpaper_owner_store_matches(&after_normal_upgrade, owner));
}

static void test_insecure_or_non_owner_peer_is_denied(void)
{
    static const uint8_t owner_bytes[] = {
        0x01U, 0x10U, 0x20U, 0x30U, 0x40U, 0x50U, 0x60U,
    };
    static const uint8_t stranger_bytes[] = {
        0x01U, 0x60U, 0x50U, 0x40U, 0x30U, 0x20U, 0x10U,
    };
    fake_kv_t fake = {0};
    const eebadge_kv_store_t kv = fake_store(&fake);
    wallpaper_owner_store_t store;
    assert(wallpaper_owner_store_open(&store, &kv));

    wallpaper_owner_security_t insecure = secure_bond();
    insecure.authenticated = false;
    const wallpaper_owner_identity_t owner =
        identity(owner_bytes, sizeof(owner_bytes));
    assert(wallpaper_owner_store_authorize(
               &store, owner, insecure) ==
           WALLPAPER_OWNER_DECISION_AUTH_REQUIRED);
    assert(!wallpaper_owner_store_has_owner(&store));
    assert(fake.commits == 0U);

    assert(wallpaper_owner_store_authorize(
               &store, owner, secure_bond()) ==
           WALLPAPER_OWNER_DECISION_CLAIMED);
    const wallpaper_owner_identity_t stranger =
        identity(stranger_bytes, sizeof(stranger_bytes));
    assert(wallpaper_owner_store_authorize(
               &store, stranger, secure_bond()) ==
           WALLPAPER_OWNER_DECISION_NOT_OWNER);
    assert(!wallpaper_owner_store_matches(&store, stranger));
    assert(wallpaper_owner_store_matches(&store, owner));
}

static void test_failed_claim_commit_does_not_claim_in_memory(void)
{
    static const uint8_t owner_bytes[] = {
        0x01U, 0x10U, 0x20U, 0x30U, 0x40U, 0x50U, 0x60U,
    };
    fake_kv_t fake = {.fail_commit = true};
    const eebadge_kv_store_t kv = fake_store(&fake);
    wallpaper_owner_store_t store;
    assert(wallpaper_owner_store_open(&store, &kv));
    assert(wallpaper_owner_store_authorize(
               &store, identity(owner_bytes, sizeof(owner_bytes)),
               secure_bond()) ==
           WALLPAPER_OWNER_DECISION_STORAGE_ERROR);
    assert(!wallpaper_owner_store_has_owner(&store));
}

static void test_factory_reset_removes_owner(void)
{
    static const uint8_t owner_bytes[] = {
        0x01U, 0x10U, 0x20U, 0x30U, 0x40U, 0x50U, 0x60U,
    };
    fake_kv_t fake = {0};
    const eebadge_kv_store_t kv = fake_store(&fake);
    wallpaper_owner_store_t store;
    assert(wallpaper_owner_store_open(&store, &kv));
    assert(wallpaper_owner_store_authorize(
               &store, identity(owner_bytes, sizeof(owner_bytes)),
               secure_bond()) ==
           WALLPAPER_OWNER_DECISION_CLAIMED);
    assert(wallpaper_owner_store_factory_reset(&store));
    assert(!wallpaper_owner_store_has_owner(&store));

    wallpaper_owner_store_t after_reset;
    assert(wallpaper_owner_store_open(&after_reset, &kv));
    assert(!wallpaper_owner_store_has_owner(&after_reset));
}

static void test_corrupt_owner_record_fails_closed(void)
{
    fake_kv_t fake = {
        .durable = {0xdeU, 0xadU, 0xbeU, 0xefU},
        .durable_length = 4U,
        .durable_present = true,
    };
    const eebadge_kv_store_t kv = fake_store(&fake);
    wallpaper_owner_store_t store;
    assert(!wallpaper_owner_store_open(&store, &kv));
}

static void test_owner_read_error_fails_closed_instead_of_claimable(void)
{
    fake_kv_t fake = {
        .durable = {0x45U},
        .durable_length = 1U,
        .durable_present = true,
        .fail_read = true,
    };
    const eebadge_kv_store_t kv = fake_store(&fake);
    wallpaper_owner_store_t store;
    assert(!wallpaper_owner_store_open(&store, &kv));
}

int main(void)
{
    test_first_secure_peer_claims_and_persists();
    test_insecure_or_non_owner_peer_is_denied();
    test_failed_claim_commit_does_not_claim_in_memory();
    test_factory_reset_removes_owner();
    test_corrupt_owner_record_fails_closed();
    test_owner_read_error_fails_closed_instead_of_claimable();
    puts("WALLPAPER_OWNER_TESTS_OK cases=6 persistence=reboot+upgrade read_error=closed");
    return 0;
}
