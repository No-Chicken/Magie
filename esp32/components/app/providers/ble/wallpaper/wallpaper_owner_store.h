#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "eebadge/storage.h"

#define WALLPAPER_OWNER_ID_MAX_BYTES 32U
#define WALLPAPER_OWNER_STORE_KEY "wp_owner_v1"

typedef struct {
    uint8_t bytes[WALLPAPER_OWNER_ID_MAX_BYTES];
    uint8_t length;
} wallpaper_owner_identity_t;

typedef struct {
    bool encrypted;
    bool authenticated;
    bool bonded;
    bool secure_connections;
} wallpaper_owner_security_t;

typedef enum {
    WALLPAPER_OWNER_DECISION_OWNER = 0,
    WALLPAPER_OWNER_DECISION_CLAIMED,
    WALLPAPER_OWNER_DECISION_AUTH_REQUIRED,
    WALLPAPER_OWNER_DECISION_NOT_OWNER,
    WALLPAPER_OWNER_DECISION_STORAGE_ERROR
} wallpaper_owner_decision_t;

typedef enum {
    WALLPAPER_OWNER_STORE_UNOWNED = 0,
    WALLPAPER_OWNER_STORE_OWNED,
    WALLPAPER_OWNER_STORE_UNUSABLE
} wallpaper_owner_store_status_t;

typedef struct {
    eebadge_kv_store_t kv;
    wallpaper_owner_identity_t owner;
    bool has_owner;
    bool usable;
    bool faulted;
} wallpaper_owner_store_t;

bool wallpaper_owner_store_open(
    wallpaper_owner_store_t *store, const eebadge_kv_store_t *kv);
bool wallpaper_owner_store_has_owner(
    const wallpaper_owner_store_t *store);
wallpaper_owner_store_status_t wallpaper_owner_store_status(
    const wallpaper_owner_store_t *store);
bool wallpaper_owner_store_matches(
    const wallpaper_owner_store_t *store,
    wallpaper_owner_identity_t identity);
bool wallpaper_owner_store_get(
    const wallpaper_owner_store_t *store,
    wallpaper_owner_identity_t *owner);
bool wallpaper_owner_store_replace(
    wallpaper_owner_store_t *store,
    const wallpaper_owner_identity_t *expected_owner,
    const wallpaper_owner_identity_t *new_owner,
    wallpaper_owner_security_t security);
wallpaper_owner_decision_t wallpaper_owner_store_authorize(
    wallpaper_owner_store_t *store,
    wallpaper_owner_identity_t identity,
    wallpaper_owner_security_t security);
bool wallpaper_owner_store_factory_reset(wallpaper_owner_store_t *store);
