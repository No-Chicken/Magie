#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "eebadge/storage.h"
#include "wallpaper_owner_store.h"

#define WALLPAPER_REBIND_JOURNAL_KEY "wp_rebind_v1"
#define WALLPAPER_REBIND_SEQUENCE_KEY "wp_rebind_seq"
#define WALLPAPER_REBIND_SECURITY_RECORD_BYTES 77U
#define WALLPAPER_REBIND_JOURNAL_BYTES 234U

typedef struct {
    uint8_t peer_address_type;
    uint8_t peer_address[6];
    uint16_t bond_count;
    uint8_t key_size;
    uint16_t ediv;
    uint64_t rand_num;
    uint8_t ltk[16];
    uint8_t irk[16];
    uint8_t csrk[16];
    uint32_t sign_counter;
    bool ltk_present;
    bool irk_present;
    bool csrk_present;
    bool authenticated;
    bool secure_connections;
} wallpaper_rebind_security_record_t;

typedef struct {
    uint32_t generation;
    wallpaper_owner_identity_t owner;
    wallpaper_owner_identity_t candidate_owner;
    wallpaper_rebind_security_record_t our_sec;
    wallpaper_rebind_security_record_t peer_sec;
    bool our_sec_present;
    bool peer_sec_present;
    bool owner_committed;
    bool previous_owner_present;
    bool same_identity;
} wallpaper_rebind_journal_record_t;

bool wallpaper_rebind_journal_open(
    const eebadge_kv_store_t *kv,
    wallpaper_rebind_journal_record_t *record, bool *present);
bool wallpaper_rebind_journal_write_verified(
    const eebadge_kv_store_t *kv,
    const wallpaper_rebind_journal_record_t *record);
bool wallpaper_rebind_journal_mark_owner_committed_verified(
    const eebadge_kv_store_t *kv);
bool wallpaper_rebind_journal_next_generation(
    const eebadge_kv_store_t *kv, uint32_t *generation);
bool wallpaper_rebind_journal_clear(const eebadge_kv_store_t *kv);
bool wallpaper_rebind_journal_factory_reset(const eebadge_kv_store_t *kv);
