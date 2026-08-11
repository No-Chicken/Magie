#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "eebadge/storage.h"
#include "wallpaper_rebind_journal.h"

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
    fake_kv_slot_t sequence;
    unsigned gets;
    unsigned probes;
    unsigned sets;
    unsigned erases;
    unsigned commits;
    unsigned discards;
    unsigned fail_get_call;
    unsigned fail_probe_call;
    unsigned fail_set_call;
    unsigned fail_erase_call;
    unsigned fail_commit_call;
    unsigned suppress_commit_apply_call;
    unsigned fail_discard_call;
    bool corrupt_reads;
    unsigned corrupt_get_call;
} fake_kv_t;

static fake_kv_slot_t *fake_slot(fake_kv_t *fake, const char *key)
{
    if (fake == NULL || key == NULL) {
        return NULL;
    }
    if (strcmp(key, "wp_owner_v1") == 0) {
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

static bool fails_on(unsigned call, unsigned fail_call)
{
    return fail_call != 0U && call == fail_call;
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
    if (slot == NULL || fails_on(fake->gets, fake->fail_get_call) ||
        value == NULL || length == NULL || !slot->durable_present ||
        *length < slot->durable_length) {
        return false;
    }
    memcpy(value, slot->durable, slot->durable_length);
    if ((fake->corrupt_reads ||
         fails_on(fake->gets, fake->corrupt_get_call)) &&
        slot->durable_length > 0U) {
        ((uint8_t *)value)[0] ^= 0x80U;
    }
    *length = slot->durable_length;
    return true;
}

static eebadge_kv_probe_result_t fake_probe(
    void *ctx, const char *key)
{
    fake_kv_t *fake = ctx;
    fake_kv_slot_t *slot = fake_slot(fake, key);
    if (fake == NULL) {
        return EEBADGE_PROBE_ERROR;
    }
    ++fake->probes;
    if (slot == NULL ||
        fails_on(fake->probes, fake->fail_probe_call)) {
        return EEBADGE_PROBE_ERROR;
    }
    if (!slot->durable_present) {
        return EEBADGE_PROBE_ABSENT;
    }
    return EEBADGE_PROBE_PRESENT;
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
    fake_kv_slot_t *slots[] = {
        &fake->owner, &fake->journal, &fake->sequence,
    };
    for (size_t index = 0U; index < 3U; ++index) {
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
    fake->sequence.pending_present = false;
    fake->sequence.erase_pending = false;
    return true;
}

static eebadge_kv_store_t fake_store(fake_kv_t *fake)
{
    return (eebadge_kv_store_t){
        .get = fake_get,
        .probe = fake_probe,
        .set = fake_set,
        .erase = fake_erase,
        .commit = fake_commit,
        .discard_pending = fake_discard_pending,
        .ctx = fake,
    };
}

static uint32_t crc32_iso_hdlc(const uint8_t *bytes, size_t length)
{
    uint32_t crc = UINT32_MAX;
    for (size_t index = 0U; index < length; ++index) {
        crc ^= bytes[index];
        for (unsigned bit = 0U; bit < 8U; ++bit) {
            crc = (crc >> 1U) ^
                  (0xedb88320U & (uint32_t)-(int32_t)(crc & 1U));
        }
    }
    return crc ^ UINT32_MAX;
}

static void write_u16_le(uint8_t *bytes, uint16_t value)
{
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8U);
}

static void write_u32_le(uint8_t *bytes, uint32_t value)
{
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8U);
    bytes[2] = (uint8_t)(value >> 16U);
    bytes[3] = (uint8_t)(value >> 24U);
}

static void write_u64_le(uint8_t *bytes, uint64_t value)
{
    for (unsigned index = 0U; index < 8U; ++index) {
        bytes[index] = (uint8_t)(value >> (index * 8U));
    }
}

static wallpaper_rebind_security_record_t security_record(uint8_t seed)
{
    wallpaper_rebind_security_record_t record = {0};
    record.peer_address_type = (uint8_t)(seed & 0x03U);
    for (size_t index = 0U; index < sizeof(record.peer_address); ++index) {
        record.peer_address[index] = (uint8_t)(seed + index);
    }
    record.bond_count = (uint16_t)(0x1200U + seed);
    record.key_size = (uint8_t)(7U + (seed % 10U));
    record.ediv = (uint16_t)(0x3400U + seed);
    record.rand_num = UINT64_C(0x0102030405060708) + seed;
    for (size_t index = 0U; index < sizeof(record.ltk); ++index) {
        record.ltk[index] = (uint8_t)(0x10U + seed + index);
        record.irk[index] = (uint8_t)(0x30U + seed + index);
        record.csrk[index] = (uint8_t)(0x50U + seed + index);
    }
    record.sign_counter = UINT32_C(0x89abcdef) + seed;
    record.ltk_present = true;
    record.irk_present = true;
    record.csrk_present = true;
    record.authenticated = true;
    record.secure_connections = true;
    return record;
}

static wallpaper_rebind_journal_record_t sample_record(void)
{
    wallpaper_rebind_journal_record_t record = {0};
    record.generation = UINT32_C(0x78563412);
    static const uint8_t owner[] = {
        0x01U, 0xa1U, 0xb2U, 0xc3U, 0xd4U, 0xe5U, 0xf6U,
    };
    memcpy(record.owner.bytes, owner, sizeof(owner));
    record.owner.length = sizeof(owner);
    record.candidate_owner = record.owner;
    record.our_sec = security_record(1U);
    record.peer_sec = security_record(2U);
    record.our_sec_present = true;
    record.peer_sec_present = true;
    record.previous_owner_present = true;
    record.same_identity = true;
    return record;
}

static void encode_expected_security(
    uint8_t bytes[WALLPAPER_REBIND_SECURITY_RECORD_BYTES],
    const wallpaper_rebind_security_record_t *record)
{
    memset(bytes, 0, WALLPAPER_REBIND_SECURITY_RECORD_BYTES);
    bytes[0] = record->peer_address_type;
    memcpy(&bytes[1], record->peer_address, 6U);
    write_u16_le(&bytes[7], record->bond_count);
    bytes[9] = record->key_size;
    write_u16_le(&bytes[10], record->ediv);
    write_u64_le(&bytes[12], record->rand_num);
    memcpy(&bytes[20], record->ltk, 16U);
    bytes[36] = record->ltk_present ? 1U : 0U;
    memcpy(&bytes[37], record->irk, 16U);
    bytes[53] = record->irk_present ? 1U : 0U;
    memcpy(&bytes[54], record->csrk, 16U);
    bytes[70] = record->csrk_present ? 1U : 0U;
    write_u32_le(&bytes[71], record->sign_counter);
    bytes[75] = record->authenticated ? 1U : 0U;
    bytes[76] = record->secure_connections ? 1U : 0U;
}

static void encode_expected(
    uint8_t bytes[WALLPAPER_REBIND_JOURNAL_BYTES],
    const wallpaper_rebind_journal_record_t *record)
{
    memset(bytes, 0, WALLPAPER_REBIND_JOURNAL_BYTES);
    memcpy(bytes, "EERJ", 4U);
    bytes[4] = 1U;
    bytes[5] = (record->our_sec_present ? 1U : 0U) |
               (record->peer_sec_present ? 2U : 0U) |
               (record->owner_committed ? 4U : 0U) |
               (record->previous_owner_present ? 8U : 0U) |
               (record->same_identity ? 16U : 0U);
    bytes[6] = record->owner.length;
    bytes[7] = record->candidate_owner.length;
    write_u32_le(&bytes[8], record->generation);
    memcpy(&bytes[12], record->owner.bytes, record->owner.length);
    memcpy(&bytes[44], record->candidate_owner.bytes,
           record->candidate_owner.length);
    encode_expected_security(&bytes[76], &record->our_sec);
    encode_expected_security(&bytes[153], &record->peer_sec);
    write_u32_le(&bytes[230], crc32_iso_hdlc(bytes, 230U));
}

static void encode_sequence(uint8_t bytes[16], uint32_t generation)
{
    memset(bytes, 0, 16U);
    memcpy(bytes, "EERS", 4U);
    bytes[4] = 1U;
    write_u32_le(&bytes[8], generation);
    write_u32_le(&bytes[12], crc32_iso_hdlc(bytes, 12U));
}

static void load_sequence(fake_kv_t *fake, uint32_t generation)
{
    encode_sequence(fake->sequence.durable, generation);
    fake->sequence.durable_length = 16U;
    fake->sequence.durable_present = true;
}

static bool security_equal(
    const wallpaper_rebind_security_record_t *left,
    const wallpaper_rebind_security_record_t *right)
{
    return left->peer_address_type == right->peer_address_type &&
           memcmp(left->peer_address, right->peer_address, 6U) == 0 &&
           left->bond_count == right->bond_count &&
           left->key_size == right->key_size &&
           left->ediv == right->ediv &&
           left->rand_num == right->rand_num &&
           memcmp(left->ltk, right->ltk, 16U) == 0 &&
           memcmp(left->irk, right->irk, 16U) == 0 &&
           memcmp(left->csrk, right->csrk, 16U) == 0 &&
           left->sign_counter == right->sign_counter &&
           left->ltk_present == right->ltk_present &&
           left->irk_present == right->irk_present &&
           left->csrk_present == right->csrk_present &&
           left->authenticated == right->authenticated &&
           left->secure_connections == right->secure_connections;
}

static void assert_record_equal(
    const wallpaper_rebind_journal_record_t *actual,
    const wallpaper_rebind_journal_record_t *expected)
{
    assert(actual->generation == expected->generation);
    assert(actual->owner.length == expected->owner.length);
    assert(memcmp(
        actual->owner.bytes, expected->owner.bytes,
        expected->owner.length) == 0);
    assert(actual->candidate_owner.length ==
           expected->candidate_owner.length);
    assert(memcmp(
        actual->candidate_owner.bytes,
        expected->candidate_owner.bytes,
        expected->candidate_owner.length) == 0);
    assert(actual->our_sec_present == expected->our_sec_present);
    assert(actual->peer_sec_present == expected->peer_sec_present);
    assert(actual->owner_committed == expected->owner_committed);
    assert(actual->previous_owner_present ==
           expected->previous_owner_present);
    assert(actual->same_identity == expected->same_identity);
    assert(security_equal(&actual->our_sec, &expected->our_sec));
    assert(security_equal(&actual->peer_sec, &expected->peer_sec));
}

static void recompute_crc(fake_kv_t *fake)
{
    write_u32_le(
        &fake->journal.durable[230],
        crc32_iso_hdlc(fake->journal.durable, 230U));
}

static void load_valid_journal(fake_kv_t *fake)
{
    const wallpaper_rebind_journal_record_t record = sample_record();
    load_sequence(fake, record.generation);
    encode_expected(fake->journal.durable, &record);
    fake->journal.durable_length = WALLPAPER_REBIND_JOURNAL_BYTES;
    fake->journal.durable_present = true;
}

static void expect_corrupt_record_is_cleared(fake_kv_t *fake)
{
    uint8_t durable_before[FAKE_KV_CAPACITY];
    memcpy(durable_before, fake->journal.durable,
           sizeof(durable_before));
    const size_t length_before = fake->journal.durable_length;
    const eebadge_kv_store_t kv = fake_store(fake);
    wallpaper_rebind_journal_record_t output;
    memset(&output, 0xa5, sizeof(output));
    bool present = true;
    assert(!wallpaper_rebind_journal_open(&kv, &output, &present));
    assert(present);
    assert(fake->journal.durable_present);
    assert(fake->journal.durable_length == length_before);
    assert(memcmp(fake->journal.durable, durable_before,
                  sizeof(durable_before)) == 0);
    assert(fake->erases == 0U);
    assert(fake->commits == 0U);
}

static void test_exact_wire_layout_and_round_trip(void)
{
    fake_kv_t fake = {0};
    fake.owner.durable[0] = 0xa5U;
    fake.owner.durable_length = 1U;
    fake.owner.durable_present = true;
    const eebadge_kv_store_t kv = fake_store(&fake);
    const wallpaper_rebind_journal_record_t expected_record = sample_record();
    load_sequence(&fake, expected_record.generation);

    assert(wallpaper_rebind_journal_write_verified(&kv, &expected_record));
    uint8_t expected_bytes[WALLPAPER_REBIND_JOURNAL_BYTES];
    encode_expected(expected_bytes, &expected_record);
    assert(fake.journal.durable_length == WALLPAPER_REBIND_JOURNAL_BYTES);
    assert(memcmp(
        fake.journal.durable, expected_bytes,
        WALLPAPER_REBIND_JOURNAL_BYTES) == 0);
    assert(fake.owner.durable_present);
    assert(fake.owner.durable[0] == 0xa5U);

    wallpaper_rebind_journal_record_t actual = {0};
    bool present = false;
    assert(wallpaper_rebind_journal_open(&kv, &actual, &present));
    assert(present);
    assert_record_equal(&actual, &expected_record);
    assert(fake.journal.durable[5] == 0x1bU);

    wallpaper_rebind_journal_record_t committed_record = expected_record;
    committed_record.owner_committed = true;
    assert(wallpaper_rebind_journal_write_verified(
        &kv, &committed_record));
    assert(fake.journal.durable[5] == 0x1fU);
    memset(&actual, 0, sizeof(actual));
    present = false;
    assert(wallpaper_rebind_journal_open(&kv, &actual, &present));
    assert(present);
    assert_record_equal(&actual, &committed_record);
}

static void test_owner_committed_transition_is_verified_and_reboots(void)
{
    fake_kv_t fake = {0};
    eebadge_kv_store_t kv = fake_store(&fake);
    const wallpaper_rebind_journal_record_t prepared = sample_record();
    load_sequence(&fake, prepared.generation);
    assert(!prepared.owner_committed);
    assert(wallpaper_rebind_journal_write_verified(&kv, &prepared));

    assert(wallpaper_rebind_journal_mark_owner_committed_verified(&kv));
    assert(fake.journal.durable[5] == 0x1fU);
    const unsigned sets_after_transition = fake.sets;

    eebadge_kv_store_t reboot_kv = fake_store(&fake);
    wallpaper_rebind_journal_record_t rebooted = {0};
    bool present = false;
    assert(wallpaper_rebind_journal_open(
        &reboot_kv, &rebooted, &present));
    assert(present);
    assert(rebooted.owner_committed);
    assert(rebooted.generation == prepared.generation);
    assert(!wallpaper_rebind_journal_mark_owner_committed_verified(
        &reboot_kv));
    assert(fake.sets == sets_after_transition);
}

static void test_owner_committed_transition_failure_preserves_durable_phase(void)
{
    for (unsigned operation = 0U; operation < 4U; ++operation) {
        fake_kv_t fake = {0};
        eebadge_kv_store_t kv = fake_store(&fake);
        const wallpaper_rebind_journal_record_t prepared = sample_record();
        load_sequence(&fake, prepared.generation);
        assert(wallpaper_rebind_journal_write_verified(&kv, &prepared));
        if (operation == 0U) {
            fake.fail_set_call = 2U;
        } else if (operation == 1U) {
            fake.fail_commit_call = 2U;
        } else if (operation == 2U) {
            fake.fail_get_call = 4U;
        } else {
            fake.corrupt_get_call = 4U;
        }

        assert(!wallpaper_rebind_journal_mark_owner_committed_verified(
            &kv));
        wallpaper_rebind_journal_record_t recovered = {0};
        bool present = false;
        assert(wallpaper_rebind_journal_open(
            &kv, &recovered, &present));
        assert(present);
        assert(recovered.owner_committed == (operation >= 2U));
        wallpaper_rebind_journal_record_t expected = prepared;
        expected.owner_committed = operation >= 2U;
        assert_record_equal(&recovered, &expected);
    }
}

static void test_sequence_absent_advance_and_reboot(void)
{
    fake_kv_t fake = {0};
    eebadge_kv_store_t kv = fake_store(&fake);
    uint32_t generation = 99U;
    assert(wallpaper_rebind_journal_next_generation(
        &kv, &generation));
    assert(generation == 1U);
    assert(fake.sequence.durable_present);
    assert(fake.sequence.durable_length == 16U);

    eebadge_kv_store_t reboot_kv = fake_store(&fake);
    generation = 99U;
    assert(wallpaper_rebind_journal_next_generation(
        &reboot_kv, &generation));
    assert(generation == 2U);
}

static void test_sequence_corruption_and_io_fail_closed(void)
{
    const struct {
        size_t offset;
        uint8_t value;
    } corruptions[] = {
        {0U, (uint8_t)'X'}, {4U, 2U}, {5U, 1U},
        {6U, 1U}, {7U, 1U}, {12U, 0U},
    };
    for (size_t index = 0U;
         index < sizeof(corruptions) / sizeof(corruptions[0]); ++index) {
        fake_kv_t fake = {0};
        load_sequence(&fake, 9U);
        fake.sequence.durable[corruptions[index].offset] =
            corruptions[index].value;
        const eebadge_kv_store_t kv = fake_store(&fake);
        uint32_t generation = 77U;
        assert(!wallpaper_rebind_journal_next_generation(
            &kv, &generation));
        assert(generation == 77U);
        assert(fake.sets == 0U);
    }

    for (unsigned failure = 0U; failure < 5U; ++failure) {
        fake_kv_t fake = {0};
        load_sequence(&fake, 9U);
        if (failure == 0U) {
            fake.fail_probe_call = 1U;
        } else if (failure == 1U) {
            fake.fail_get_call = 1U;
        } else if (failure == 2U) {
            fake.fail_set_call = 1U;
        } else if (failure == 3U) {
            fake.fail_commit_call = 1U;
        } else {
            fake.corrupt_get_call = 2U;
        }
        const eebadge_kv_store_t kv = fake_store(&fake);
        uint32_t generation = 77U;
        assert(!wallpaper_rebind_journal_next_generation(
            &kv, &generation));
        assert(generation == 77U);
    }

    fake_kv_t wrong_length = {0};
    load_sequence(&wrong_length, 9U);
    wrong_length.sequence.durable_length = 15U;
    const eebadge_kv_store_t wrong_kv = fake_store(&wrong_length);
    uint32_t generation = 77U;
    assert(!wallpaper_rebind_journal_next_generation(
        &wrong_kv, &generation));
    assert(generation == 77U);

    fake_kv_t overflow = {0};
    load_sequence(&overflow, UINT32_MAX);
    const eebadge_kv_store_t overflow_kv = fake_store(&overflow);
    assert(!wallpaper_rebind_journal_next_generation(
        &overflow_kv, &generation));
}

static void test_open_rejects_stale_generation_mismatch(void)
{
    fake_kv_t fake = {0};
    load_valid_journal(&fake);
    load_sequence(&fake, sample_record().generation + 1U);
    const eebadge_kv_store_t kv = fake_store(&fake);
    wallpaper_rebind_journal_record_t output;
    wallpaper_rebind_journal_record_t unchanged;
    memset(&output, 0xa5, sizeof(output));
    unchanged = output;
    bool present = true;
    assert(!wallpaper_rebind_journal_open(&kv, &output, &present));
    assert(present);
    assert(memcmp(&output, &unchanged, sizeof(output)) == 0);
    assert(fake.journal.durable_present);
}

static void test_clear_retains_sequence_and_factory_reset_clears_both(void)
{
    fake_kv_t fake = {0};
    load_valid_journal(&fake);
    eebadge_kv_store_t kv = fake_store(&fake);
    assert(wallpaper_rebind_journal_clear(&kv));
    assert(!fake.journal.durable_present);
    assert(fake.sequence.durable_present);
    uint32_t generation = 0U;
    assert(wallpaper_rebind_journal_next_generation(
        &kv, &generation));
    assert(generation == sample_record().generation + 1U);

    load_valid_journal(&fake);
    assert(wallpaper_rebind_journal_factory_reset(&kv));
    assert(!fake.journal.durable_present);
    assert(!fake.sequence.durable_present);
}

static void test_factory_reset_failure_discards_both_erases(void)
{
    for (unsigned failure = 0U; failure < 5U; ++failure) {
        fake_kv_t fake = {0};
        load_valid_journal(&fake);
        if (failure < 2U) {
            fake.fail_erase_call = failure + 1U;
        } else if (failure == 2U) {
            fake.fail_commit_call = 1U;
        } else if (failure == 3U) {
            fake.suppress_commit_apply_call = 1U;
        } else {
            fake.fail_probe_call = 1U;
        }
        const eebadge_kv_store_t kv = fake_store(&fake);
        assert(!wallpaper_rebind_journal_factory_reset(&kv));
        assert(fake.discards == 1U);
        assert(fake.journal.durable_present == (failure < 4U));
        assert(fake.sequence.durable_present == (failure < 4U));
        assert(!fake.journal.erase_pending);
        assert(!fake.sequence.erase_pending);
    }
}

static void test_absent_journal_is_not_an_error(void)
{
    fake_kv_t fake = {0};
    const eebadge_kv_store_t kv = fake_store(&fake);
    wallpaper_rebind_journal_record_t output;
    memset(&output, 0xa5, sizeof(output));
    bool present = true;
    assert(wallpaper_rebind_journal_open(&kv, &output, &present));
    assert(!present);
    assert(fake.probes == 1U);
    assert(fake.gets == 0U);
    assert(fake.erases == 0U);
    assert(fake.commits == 0U);
}

static void test_probe_error_is_not_reported_as_absence(void)
{
    fake_kv_t fake = {.fail_probe_call = 1U};
    const eebadge_kv_store_t kv = fake_store(&fake);
    wallpaper_rebind_journal_record_t output;
    wallpaper_rebind_journal_record_t unchanged;
    memset(&output, 0xa5, sizeof(output));
    unchanged = output;
    bool present = true;
    assert(!wallpaper_rebind_journal_open(&kv, &output, &present));
    assert(present);
    assert(memcmp(&output, &unchanged, sizeof(output)) == 0);
    assert(fake.gets == 0U);
    assert(fake.erases == 0U);
}

static void test_present_then_get_failure_is_an_error(void)
{
    fake_kv_t fake = {.fail_get_call = 1U};
    load_valid_journal(&fake);
    const eebadge_kv_store_t kv = fake_store(&fake);
    wallpaper_rebind_journal_record_t output;
    wallpaper_rebind_journal_record_t unchanged;
    memset(&output, 0x5a, sizeof(output));
    unchanged = output;
    bool present = true;
    assert(!wallpaper_rebind_journal_open(&kv, &output, &present));
    assert(present);
    assert(memcmp(&output, &unchanged, sizeof(output)) == 0);
    assert(fake.probes == 1U);
    assert(fake.gets == 1U);
    assert(fake.erases == 0U);
}

static void test_corruption_matrix_is_erased_transactionally(void)
{
    const size_t boolean_offsets[] = {
        76U + 36U, 76U + 53U, 76U + 70U,
        76U + 75U, 76U + 76U,
        153U + 36U, 153U + 53U, 153U + 70U,
        153U + 75U, 153U + 76U,
    };
    for (size_t index = 0U;
         index < sizeof(boolean_offsets) / sizeof(boolean_offsets[0]);
         ++index) {
        fake_kv_t fake = {0};
        load_valid_journal(&fake);
        fake.journal.durable[boolean_offsets[index]] = 2U;
        recompute_crc(&fake);
        expect_corrupt_record_is_cleared(&fake);
    }

    struct corruption {
        size_t offset;
        uint8_t value;
    } corruptions[] = {
        {0U, (uint8_t)'X'},
        {4U, 2U},
        {5U, 0x80U},
        {5U, 0x20U},
        {6U, 0U},
        {6U, 33U},
        {7U, 0U},
        {7U, 33U},
        {76U, 4U},
        {76U + 9U, 6U},
        {76U + 9U, 17U},
        {153U, 4U},
        {153U + 9U, 6U},
        {153U + 9U, 17U},
    };
    for (size_t index = 0U;
         index < sizeof(corruptions) / sizeof(corruptions[0]); ++index) {
        fake_kv_t fake = {0};
        load_valid_journal(&fake);
        fake.journal.durable[corruptions[index].offset] =
            corruptions[index].value;
        recompute_crc(&fake);
        expect_corrupt_record_is_cleared(&fake);
    }

    fake_kv_t owner_tail = {0};
    load_valid_journal(&owner_tail);
    owner_tail.journal.durable[43] = 1U;
    recompute_crc(&owner_tail);
    expect_corrupt_record_is_cleared(&owner_tail);

    fake_kv_t candidate_tail = {0};
    load_valid_journal(&candidate_tail);
    candidate_tail.journal.durable[75] = 1U;
    recompute_crc(&candidate_tail);
    expect_corrupt_record_is_cleared(&candidate_tail);

    fake_kv_t zero_generation = {0};
    load_valid_journal(&zero_generation);
    memset(&zero_generation.journal.durable[8], 0, 4U);
    recompute_crc(&zero_generation);
    expect_corrupt_record_is_cleared(&zero_generation);

    fake_kv_t absent_record = {0};
    load_valid_journal(&absent_record);
    absent_record.journal.durable[5] &= (uint8_t)~1U;
    recompute_crc(&absent_record);
    expect_corrupt_record_is_cleared(&absent_record);

    fake_kv_t bad_crc = {0};
    load_valid_journal(&bad_crc);
    bad_crc.journal.durable[230] ^= 1U;
    expect_corrupt_record_is_cleared(&bad_crc);

    const size_t wrong_lengths[] = {
        WALLPAPER_REBIND_JOURNAL_BYTES - 1U,
        WALLPAPER_REBIND_JOURNAL_BYTES + 1U,
    };
    for (size_t index = 0U; index < 2U; ++index) {
        fake_kv_t fake = {0};
        load_valid_journal(&fake);
        fake.journal.durable_length = wrong_lengths[index];
        expect_corrupt_record_is_cleared(&fake);
        assert(fake.gets == 1U);
    }
}

static void test_corrupt_cleanup_failure_is_reported(void)
{
    for (unsigned operation = 0U; operation < 2U; ++operation) {
        fake_kv_t fake = {0};
        load_valid_journal(&fake);
        fake.journal.durable[0] = (uint8_t)'X';
        recompute_crc(&fake);
        if (operation == 0U) {
            fake.fail_erase_call = 1U;
        } else {
            fake.fail_commit_call = 1U;
        }
        const eebadge_kv_store_t kv = fake_store(&fake);
        wallpaper_rebind_journal_record_t output;
        bool present = true;
        assert(!wallpaper_rebind_journal_open(&kv, &output, &present));
        assert(present);
        assert(fake.discards == 0U);
    }
}

static void test_invalid_records_are_rejected_before_write(void)
{
    fake_kv_t fake = {0};
    const eebadge_kv_store_t kv = fake_store(&fake);
    wallpaper_rebind_journal_record_t record = sample_record();
    record.generation = 0U;
    assert(!wallpaper_rebind_journal_write_verified(&kv, &record));
    record = sample_record();
    record.owner.length = 0U;
    assert(!wallpaper_rebind_journal_write_verified(&kv, &record));
    record = sample_record();
    record.candidate_owner.length = 0U;
    assert(!wallpaper_rebind_journal_write_verified(&kv, &record));
    record = sample_record();
    record.candidate_owner.bytes[0] ^= 0xffU;
    assert(!wallpaper_rebind_journal_write_verified(&kv, &record));
    record = sample_record();
    record.same_identity = false;
    assert(!wallpaper_rebind_journal_write_verified(&kv, &record));
    record = sample_record();
    record.our_sec.peer_address_type = 4U;
    assert(!wallpaper_rebind_journal_write_verified(&kv, &record));
    record = sample_record();
    record.peer_sec.key_size = 6U;
    assert(!wallpaper_rebind_journal_write_verified(&kv, &record));
    record = sample_record();
    record.our_sec_present = false;
    assert(!wallpaper_rebind_journal_write_verified(&kv, &record));
    assert(fake.sets == 0U);
}

static void test_initial_and_previous_owner_flag_rules(void)
{
    fake_kv_t fake = {0};
    const eebadge_kv_store_t kv = fake_store(&fake);

    wallpaper_rebind_journal_record_t initial = {0};
    initial.generation = 1U;
    initial.candidate_owner.bytes[0] = 0x42U;
    initial.candidate_owner.length = 1U;
    assert(wallpaper_rebind_journal_write_verified(&kv, &initial));
    load_sequence(&fake, 1U);
    wallpaper_rebind_journal_record_t decoded = {0};
    bool present = false;
    assert(wallpaper_rebind_journal_open(&kv, &decoded, &present));
    assert(present);
    assert(decoded.owner.length == 0U);
    assert(!decoded.previous_owner_present);
    assert(!decoded.same_identity);

    wallpaper_rebind_journal_record_t invalid = sample_record();
    invalid.previous_owner_present = false;
    assert(!wallpaper_rebind_journal_write_verified(&kv, &invalid));

    invalid = sample_record();
    invalid.same_identity = false;
    invalid.previous_owner_present = false;
    invalid.our_sec_present = false;
    invalid.peer_sec_present = false;
    memset(&invalid.our_sec, 0, sizeof(invalid.our_sec));
    memset(&invalid.peer_sec, 0, sizeof(invalid.peer_sec));
    assert(!wallpaper_rebind_journal_write_verified(&kv, &invalid));

    invalid = sample_record();
    invalid.owner.length = 0U;
    assert(!wallpaper_rebind_journal_write_verified(&kv, &invalid));

    invalid = sample_record();
    invalid.our_sec_present = false;
    memset(&invalid.our_sec, 0, sizeof(invalid.our_sec));
    assert(!wallpaper_rebind_journal_write_verified(&kv, &invalid));

    invalid = sample_record();
    invalid.peer_sec_present = false;
    memset(&invalid.peer_sec, 0, sizeof(invalid.peer_sec));
    assert(!wallpaper_rebind_journal_write_verified(&kv, &invalid));

    invalid = sample_record();
    invalid.same_identity = false;
    invalid.our_sec_present = false;
    invalid.peer_sec_present = false;
    memset(&invalid.our_sec, 0, sizeof(invalid.our_sec));
    memset(&invalid.peer_sec, 0, sizeof(invalid.peer_sec));
    assert(!wallpaper_rebind_journal_write_verified(&kv, &invalid));

    invalid = sample_record();
    invalid.same_identity = false;
    invalid.previous_owner_present = false;
    memset(&invalid.owner, 0, sizeof(invalid.owner));
    assert(!wallpaper_rebind_journal_write_verified(&kv, &invalid));
}

static void test_distinct_identity_requires_complete_security_snapshot(void)
{
    fake_kv_t valid_fake = {0};
    const eebadge_kv_store_t valid_kv = fake_store(&valid_fake);
    wallpaper_rebind_journal_record_t distinct = sample_record();
    distinct.same_identity = false;
    distinct.candidate_owner.bytes[0] ^= 0xffU;
    load_sequence(&valid_fake, distinct.generation);
    assert(wallpaper_rebind_journal_write_verified(
        &valid_kv, &distinct));
    wallpaper_rebind_journal_record_t decoded = {0};
    bool present = false;
    assert(wallpaper_rebind_journal_open(
        &valid_kv, &decoded, &present));
    assert(present);
    assert(!decoded.same_identity);
    assert(decoded.previous_owner_present);
    assert(decoded.our_sec_present && decoded.peer_sec_present);

    for (unsigned snapshot_flags = 0U; snapshot_flags <= 2U;
         ++snapshot_flags) {
        fake_kv_t fake = {0};
        const eebadge_kv_store_t kv = fake_store(&fake);
        distinct = sample_record();
        distinct.same_identity = false;
        distinct.candidate_owner.bytes[0] ^= 0xffU;
        distinct.our_sec_present = (snapshot_flags & 1U) != 0U;
        distinct.peer_sec_present = (snapshot_flags & 2U) != 0U;
        if (!distinct.our_sec_present) {
            memset(&distinct.our_sec, 0, sizeof(distinct.our_sec));
        }
        if (!distinct.peer_sec_present) {
            memset(&distinct.peer_sec, 0, sizeof(distinct.peer_sec));
        }
        assert(!wallpaper_rebind_journal_write_verified(
            &kv, &distinct));
        assert(fake.sets == 0U);

        load_valid_journal(&fake);
        fake.journal.durable[5] &= (uint8_t)~16U;
        fake.journal.durable[5] =
            (uint8_t)((fake.journal.durable[5] & (uint8_t)~3U) |
                      snapshot_flags);
        if ((snapshot_flags & 1U) == 0U) {
            memset(&fake.journal.durable[76], 0,
                   WALLPAPER_REBIND_SECURITY_RECORD_BYTES);
        }
        if ((snapshot_flags & 2U) == 0U) {
            memset(&fake.journal.durable[153], 0,
                   WALLPAPER_REBIND_SECURITY_RECORD_BYTES);
        }
        recompute_crc(&fake);
        expect_corrupt_record_is_cleared(&fake);
    }
}

static void test_write_is_committed_and_readback_verified(void)
{
    for (unsigned operation = 0U; operation < 4U; ++operation) {
        fake_kv_t fake = {0};
        const eebadge_kv_store_t kv = fake_store(&fake);
        const wallpaper_rebind_journal_record_t record = sample_record();
        if (operation == 0U) {
            fake.fail_set_call = 1U;
        } else if (operation == 1U) {
            fake.fail_commit_call = 1U;
        } else if (operation == 2U) {
            fake.fail_get_call = 1U;
        } else {
            fake.corrupt_reads = true;
        }
        assert(!wallpaper_rebind_journal_write_verified(&kv, &record));
        assert(fake.discards == 1U);
        assert(!fake.journal.pending_present);
        if (operation <= 1U) {
            assert(!fake.journal.durable_present);
        }
    }
}

static void test_clear_is_transactional(void)
{
    fake_kv_t fake = {0};
    load_valid_journal(&fake);
    eebadge_kv_store_t kv = fake_store(&fake);
    assert(wallpaper_rebind_journal_clear(&kv));
    assert(!fake.journal.durable_present);

    for (unsigned operation = 0U; operation < 4U; ++operation) {
        memset(&fake, 0, sizeof(fake));
        load_valid_journal(&fake);
        kv = fake_store(&fake);
        if (operation == 0U) {
            fake.fail_erase_call = 1U;
        } else if (operation == 1U) {
            fake.fail_commit_call = 1U;
        } else if (operation == 2U) {
            fake.suppress_commit_apply_call = 1U;
        } else {
            fake.fail_probe_call = 1U;
        }
        assert(!wallpaper_rebind_journal_clear(&kv));
        assert(fake.discards == 1U);
    }
}

static void test_unknown_fake_keys_fail(void)
{
    fake_kv_t fake = {0};
    const eebadge_kv_store_t kv = fake_store(&fake);
    uint8_t byte = 0U;
    size_t length = 1U;
    assert(kv.probe(kv.ctx, "unknown") ==
           EEBADGE_PROBE_ERROR);
    assert(!kv.get(kv.ctx, "unknown", &byte, &length));
    assert(!kv.set(kv.ctx, "unknown", &byte, 1U));
    assert(!kv.erase(kv.ctx, "unknown"));
}

int main(void)
{
    test_exact_wire_layout_and_round_trip();
    test_owner_committed_transition_is_verified_and_reboots();
    test_owner_committed_transition_failure_preserves_durable_phase();
    test_sequence_absent_advance_and_reboot();
    test_sequence_corruption_and_io_fail_closed();
    test_open_rejects_stale_generation_mismatch();
    test_clear_retains_sequence_and_factory_reset_clears_both();
    test_factory_reset_failure_discards_both_erases();
    test_absent_journal_is_not_an_error();
    test_probe_error_is_not_reported_as_absence();
    test_present_then_get_failure_is_an_error();
    test_corruption_matrix_is_erased_transactionally();
    test_corrupt_cleanup_failure_is_reported();
    test_invalid_records_are_rejected_before_write();
    test_initial_and_previous_owner_flag_rules();
    test_distinct_identity_requires_complete_security_snapshot();
    test_write_is_committed_and_readback_verified();
    test_clear_is_transactional();
    test_unknown_fake_keys_fail();
    puts("WALLPAPER_REBIND_JOURNAL_TESTS_OK cases=19 corruptions=34");
    return 0;
}
