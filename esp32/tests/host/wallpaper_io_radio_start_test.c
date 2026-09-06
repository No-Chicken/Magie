#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "eebadge/storage.h"
#include "wallpaper_io_radio_start.h"
#include "wallpaper_owner_store.h"

typedef struct {
    uint8_t durable[64];
    size_t durable_length;
    uint8_t pending[64];
    size_t pending_length;
    bool durable_present;
    bool pending_present;
    bool fail_commit;
} owner_kv_t;

static eebadge_kv_probe_result_t owner_probe(void *ctx, const char *key)
{
    owner_kv_t *kv = ctx;
    assert(strcmp(key, WALLPAPER_OWNER_STORE_KEY) == 0);
    return kv->durable_present
               ? EEBADGE_PROBE_PRESENT : EEBADGE_PROBE_ABSENT;
}

static bool owner_get(
    void *ctx, const char *key, void *value, size_t *length)
{
    owner_kv_t *kv = ctx;
    assert(strcmp(key, WALLPAPER_OWNER_STORE_KEY) == 0);
    if (!kv->durable_present || value == NULL || length == NULL ||
        *length < kv->durable_length) {
        return false;
    }
    memcpy(value, kv->durable, kv->durable_length);
    *length = kv->durable_length;
    return true;
}

static bool owner_set(
    void *ctx, const char *key, const void *value, size_t length)
{
    owner_kv_t *kv = ctx;
    assert(strcmp(key, WALLPAPER_OWNER_STORE_KEY) == 0);
    assert(value != NULL && length <= sizeof(kv->pending));
    memcpy(kv->pending, value, length);
    kv->pending_length = length;
    kv->pending_present = true;
    return true;
}

static bool owner_erase(void *ctx, const char *key)
{
    owner_kv_t *kv = ctx;
    assert(strcmp(key, WALLPAPER_OWNER_STORE_KEY) == 0);
    kv->pending_present = false;
    kv->durable_present = false;
    return true;
}

static bool owner_commit(void *ctx)
{
    owner_kv_t *kv = ctx;
    if (kv->fail_commit) {
        return false;
    }
    if (kv->pending_present) {
        memcpy(kv->durable, kv->pending, kv->pending_length);
        kv->durable_length = kv->pending_length;
        kv->durable_present = true;
        kv->pending_present = false;
    }
    return true;
}

static bool owner_discard(void *ctx)
{
    owner_kv_t *kv = ctx;
    memset(kv->pending, 0, sizeof(kv->pending));
    kv->pending_length = 0U;
    kv->pending_present = false;
    return true;
}

static eebadge_kv_store_t owner_store(owner_kv_t *kv)
{
    return (eebadge_kv_store_t){
        .probe = owner_probe,
        .get = owner_get,
        .set = owner_set,
        .erase = owner_erase,
        .commit = owner_commit,
        .discard_pending = owner_discard,
        .ctx = kv,
    };
}

static wallpaper_owner_identity_t identity(void)
{
    return (wallpaper_owner_identity_t){
        .bytes = {0x01U, 0x02U},
        .length = 2U,
    };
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

typedef struct {
    unsigned random_calls;
    unsigned current_calls;
    unsigned before_calls;
    unsigned advertising_calls;
    unsigned stop_calls;
    bool pairing;
    uint32_t passkey;
    uint64_t session_epoch;
    bool current;
} radio_fake_t;

static uint32_t radio_random(void *ctx)
{
    radio_fake_t *radio = ctx;
    ++radio->random_calls;
    return UINT32_C(1000042);
}

static bool radio_is_current(void *ctx)
{
    radio_fake_t *radio = ctx;
    ++radio->current_calls;
    return radio->current;
}

static void radio_before(void *ctx)
{
    radio_fake_t *radio = ctx;
    ++radio->before_calls;
}

static bool radio_advertise(
    void *ctx, bool pairing, uint32_t passkey,
    uint64_t session_epoch)
{
    radio_fake_t *radio = ctx;
    ++radio->advertising_calls;
    radio->pairing = pairing;
    radio->passkey = passkey;
    radio->session_epoch = session_epoch;
    return true;
}

static void radio_stop(void *ctx)
{
    radio_fake_t *radio = ctx;
    ++radio->stop_calls;
}

static wallpaper_io_radio_start_port_t radio_port(radio_fake_t *radio)
{
    return (wallpaper_io_radio_start_port_t){
        .ctx = radio,
        .random = radio_random,
        .is_current = radio_is_current,
        .before_advertising = radio_before,
        .start_advertising = radio_advertise,
        .stop_advertising = radio_stop,
    };
}

static void test_faulted_owner_radio_start_fails_without_side_effects(void)
{
    owner_kv_t owner_kv = {.fail_commit = true};
    const eebadge_kv_store_t kv = owner_store(&owner_kv);
    wallpaper_owner_store_t owner;
    assert(wallpaper_owner_store_open(&owner, &kv));
    assert(wallpaper_owner_store_authorize(
               &owner, identity(), secure_bond()) ==
           WALLPAPER_OWNER_DECISION_STORAGE_ERROR);

    radio_fake_t radio = {0};
    const wallpaper_io_radio_start_port_t port = radio_port(&radio);
    wallpaper_io_radio_start_output_t output = {
        .pairing = true,
        .passkey = UINT32_MAX,
    };
    assert(wallpaper_io_radio_start_execute(
               &owner, &port, 17U, &output) ==
           WALLPAPER_IO_RADIO_START_STORAGE_ERROR);
    assert(!output.pairing);
    assert(output.passkey == 0U);
    assert(radio.random_calls == 0U);
    assert(radio.current_calls == 0U);
    assert(radio.before_calls == 0U);
    assert(radio.advertising_calls == 0U);
    assert(radio.stop_calls == 0U);
    assert(wallpaper_owner_store_status(&owner) ==
           WALLPAPER_OWNER_STORE_UNUSABLE);
}

static void test_absent_owner_radio_start_enters_pairing(void)
{
    owner_kv_t owner_kv = {0};
    const eebadge_kv_store_t kv = owner_store(&owner_kv);
    wallpaper_owner_store_t owner;
    assert(wallpaper_owner_store_open(&owner, &kv));

    radio_fake_t radio = {.current = true};
    const wallpaper_io_radio_start_port_t port = radio_port(&radio);
    wallpaper_io_radio_start_output_t output = {0};
    assert(wallpaper_io_radio_start_execute(
               &owner, &port, 23U, &output) ==
           WALLPAPER_IO_RADIO_START_OK);
    assert(output.pairing);
    assert(output.passkey == 42U);
    assert(radio.random_calls == 1U);
    assert(radio.current_calls == 2U);
    assert(radio.before_calls == 1U);
    assert(radio.advertising_calls == 1U);
    assert(radio.stop_calls == 0U);
    assert(radio.pairing);
    assert(radio.passkey == 42U);
    assert(radio.session_epoch == 23U);
    assert(wallpaper_owner_store_status(&owner) ==
           WALLPAPER_OWNER_STORE_UNOWNED);
}

int main(void)
{
    test_faulted_owner_radio_start_fails_without_side_effects();
    test_absent_owner_radio_start_enters_pairing();
    puts("WALLPAPER_IO_RADIO_START_OK cases=2 faulted=closed absent=pairing");
    return 0;
}
