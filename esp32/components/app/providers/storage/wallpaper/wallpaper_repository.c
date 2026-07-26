#include "wallpaper_repository.h"

#include <stdio.h>
#include <string.h>

static const char *const k_manifest_keys[2] = {
    "wp_manifest_0", "wp_manifest_1"
};

static const wallpaper_entry_t k_builtins[WALLPAPER_REPOSITORY_BUILTIN_COUNT] = {
    {.id = "aurora", .title = "Aurora", .subtitle = "Cool green light",
     .built_in = true, .available = true},
    {.id = "sunset", .title = "Sunset", .subtitle = "Warm paper glow",
     .built_in = true, .available = true},
    {.id = "ocean", .title = "Ocean", .subtitle = "Deep blue current",
     .built_in = true, .available = true},
    {.id = "mono", .title = "Monochrome",
     .subtitle = "Quiet black and white", .built_in = true, .available = true},
};

typedef struct {
    uint32_t state[8];
    uint64_t bits;
    uint8_t block[64];
    size_t used;
} sha256_t;

static uint32_t rotate_right(uint32_t value, unsigned count)
{
    return (value >> count) | (value << (32U - count));
}

static void sha256_transform(sha256_t *sha, const uint8_t block[64])
{
    static const uint32_t constants[64] = {
        0x428a2f98U,0x71374491U,0xb5c0fbcfU,0xe9b5dba5U,0x3956c25bU,0x59f111f1U,0x923f82a4U,0xab1c5ed5U,
        0xd807aa98U,0x12835b01U,0x243185beU,0x550c7dc3U,0x72be5d74U,0x80deb1feU,0x9bdc06a7U,0xc19bf174U,
        0xe49b69c1U,0xefbe4786U,0x0fc19dc6U,0x240ca1ccU,0x2de92c6fU,0x4a7484aaU,0x5cb0a9dcU,0x76f988daU,
        0x983e5152U,0xa831c66dU,0xb00327c8U,0xbf597fc7U,0xc6e00bf3U,0xd5a79147U,0x06ca6351U,0x14292967U,
        0x27b70a85U,0x2e1b2138U,0x4d2c6dfcU,0x53380d13U,0x650a7354U,0x766a0abbU,0x81c2c92eU,0x92722c85U,
        0xa2bfe8a1U,0xa81a664bU,0xc24b8b70U,0xc76c51a3U,0xd192e819U,0xd6990624U,0xf40e3585U,0x106aa070U,
        0x19a4c116U,0x1e376c08U,0x2748774cU,0x34b0bcb5U,0x391c0cb3U,0x4ed8aa4aU,0x5b9cca4fU,0x682e6ff3U,
        0x748f82eeU,0x78a5636fU,0x84c87814U,0x8cc70208U,0x90befffaU,0xa4506cebU,0xbef9a3f7U,0xc67178f2U
    };
    uint32_t words[64];
    for (unsigned index = 0U; index < 16U; ++index) {
        words[index] = ((uint32_t)block[index * 4U] << 24U) |
                       ((uint32_t)block[index * 4U + 1U] << 16U) |
                       ((uint32_t)block[index * 4U + 2U] << 8U) |
                       block[index * 4U + 3U];
    }
    for (unsigned index = 16U; index < 64U; ++index) {
        const uint32_t s0 = rotate_right(words[index - 15U], 7U) ^
                            rotate_right(words[index - 15U], 18U) ^
                            (words[index - 15U] >> 3U);
        const uint32_t s1 = rotate_right(words[index - 2U], 17U) ^
                            rotate_right(words[index - 2U], 19U) ^
                            (words[index - 2U] >> 10U);
        words[index] = words[index - 16U] + s0 +
                       words[index - 7U] + s1;
    }
    uint32_t a=sha->state[0], b=sha->state[1], c=sha->state[2], d=sha->state[3];
    uint32_t e=sha->state[4], f=sha->state[5], g=sha->state[6], h=sha->state[7];
    for (unsigned index = 0U; index < 64U; ++index) {
        const uint32_t sum1 = rotate_right(e,6U)^rotate_right(e,11U)^rotate_right(e,25U);
        const uint32_t choice = (e & f) ^ ((~e) & g);
        const uint32_t first = h + sum1 + choice + constants[index] + words[index];
        const uint32_t sum0 = rotate_right(a,2U)^rotate_right(a,13U)^rotate_right(a,22U);
        const uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
        const uint32_t second = sum0 + majority;
        h=g; g=f; f=e; e=d+first; d=c; c=b; b=a; a=first+second;
    }
    sha->state[0]+=a; sha->state[1]+=b; sha->state[2]+=c; sha->state[3]+=d;
    sha->state[4]+=e; sha->state[5]+=f; sha->state[6]+=g; sha->state[7]+=h;
}

static void sha256_init(sha256_t *sha)
{
    *sha = (sha256_t){.state={0x6a09e667U,0xbb67ae85U,0x3c6ef372U,0xa54ff53aU,
                                  0x510e527fU,0x9b05688cU,0x1f83d9abU,0x5be0cd19U}};
}

static void sha256_update(sha256_t *sha, const uint8_t *bytes, size_t length)
{
    sha->bits += (uint64_t)length * 8U;
    while (length > 0U) {
        size_t count = sizeof(sha->block) - sha->used;
        if (count > length) count = length;
        memcpy(&sha->block[sha->used], bytes, count);
        sha->used += count; bytes += count; length -= count;
        if (sha->used == sizeof(sha->block)) {
            sha256_transform(sha, sha->block);
            sha->used = 0U;
        }
    }
}

static void sha256_finish(sha256_t *sha, uint8_t digest[32])
{
    sha->block[sha->used++] = 0x80U;
    if (sha->used > 56U) {
        memset(&sha->block[sha->used], 0, 64U - sha->used);
        sha256_transform(sha, sha->block);
        sha->used = 0U;
    }
    memset(&sha->block[sha->used], 0, 56U - sha->used);
    for (unsigned index = 0U; index < 8U; ++index)
        sha->block[63U-index]=(uint8_t)(sha->bits>>(index*8U));
    sha256_transform(sha, sha->block);
    for (unsigned index = 0U; index < 8U; ++index) {
        digest[index*4U]=(uint8_t)(sha->state[index]>>24U);
        digest[index*4U+1U]=(uint8_t)(sha->state[index]>>16U);
        digest[index*4U+2U]=(uint8_t)(sha->state[index]>>8U);
        digest[index*4U+3U]=(uint8_t)sha->state[index];
    }
}

static bool verify_blob(
    const eebadge_blob_store_t *blobs, const char *key, size_t length,
    const uint8_t expected[32])
{
    sha256_t sha;
    sha256_init(&sha);
    uint8_t chunk[128];
    size_t offset = 0U;
    while (offset < length) {
        size_t count = length - offset;
        if (count > sizeof(chunk)) count = sizeof(chunk);
        if (!eebadge_blob_read(
                blobs, key, (uint32_t)offset, chunk, count)) {
            return false;
        }
        sha256_update(&sha, chunk, count);
        offset += count;
    }
    uint8_t actual[32];
    sha256_finish(&sha, actual);
    return memcmp(actual, expected, sizeof(actual)) == 0;
}

typedef struct {
    char key[EEBADGE_STORAGE_KEY_MAX_BYTES + 1U];
    uint32_t size;
    bool custom;
    uint32_t item_id;
} listed_blob_t;

typedef struct {
    listed_blob_t blobs[WALLPAPER_REPOSITORY_LIST_MAX];
    size_t count;
    uint32_t maximum_item_id;
} listing_t;

static bool kv_ready(const eebadge_kv_store_t *kv)
{
    return kv != NULL && kv->get != NULL && kv->set != NULL &&
           kv->erase != NULL && kv->commit != NULL;
}

static bool blob_ready(const eebadge_blob_store_t *blobs)
{
    return blobs != NULL && blobs->open_staging != NULL &&
           blobs->append != NULL && blobs->read != NULL &&
           blobs->sync != NULL && blobs->rename != NULL &&
           blobs->remove != NULL && blobs->list != NULL;
}

static bool parse_custom_key(const char *key, uint32_t *item_id)
{
    static const char prefix[] = "wp_";
    static const char suffix[] = ".bin";
    if (!eebadge_storage_key_is_valid(key) ||
        strncmp(key, prefix, sizeof(prefix) - 1U) != 0) {
        return false;
    }
    const size_t length = strlen(key);
    if (length <= sizeof(prefix) + sizeof(suffix) - 2U ||
        strcmp(&key[length - (sizeof(suffix) - 1U)], suffix) != 0) {
        return false;
    }
    uint32_t value = 0U;
    const size_t end = length - (sizeof(suffix) - 1U);
    for (size_t index = sizeof(prefix) - 1U; index < end; ++index) {
        if (key[index] < '0' || key[index] > '9') {
            return false;
        }
        const uint32_t digit = (uint32_t)(key[index] - '0');
        if (value > (UINT32_MAX - digit) / 10U) {
            return false;
        }
        value = value * 10U + digit;
    }
    char canonical[WALLPAPER_MANIFEST_BLOB_KEY_BYTES];
    const int written = snprintf(
        canonical, sizeof(canonical), "wp_%08lu.bin", (unsigned long)value);
    if (value == 0U || written <= 0 ||
        (size_t)written >= sizeof(canonical) ||
        strcmp(key, canonical) != 0) {
        return false;
    }
    *item_id = value;
    return true;
}

static bool collect_blob(void *ctx, const char *key, uint32_t size)
{
    listing_t *listing = ctx;
    if (!eebadge_storage_key_is_valid(key) ||
        listing->count >= WALLPAPER_REPOSITORY_LIST_MAX) {
        return false;
    }
    listed_blob_t *blob = &listing->blobs[listing->count++];
    memcpy(blob->key, key, strlen(key) + 1U);
    blob->size = size;
    blob->custom = parse_custom_key(key, &blob->item_id);
    if (blob->custom && blob->item_id > listing->maximum_item_id) {
        listing->maximum_item_id = blob->item_id;
    }
    return true;
}

static bool collect_listing(
    const eebadge_blob_store_t *blobs, listing_t *listing)
{
    memset(listing, 0, sizeof(*listing));
    return eebadge_blob_list(blobs, collect_blob, listing);
}

static bool load_manifest(
    const eebadge_kv_store_t *kv, unsigned slot, wallpaper_manifest_t *out)
{
    uint8_t bytes[WALLPAPER_MANIFEST_SERIALIZED_BYTES];
    size_t length = sizeof(bytes);
    return kv->get(kv->ctx, k_manifest_keys[slot], bytes, &length) &&
           wallpaper_manifest_decode(out, bytes, length);
}

static bool publish_manifest(
    wallpaper_repository_t *repository,
    const wallpaper_manifest_t *manifest)
{
    uint8_t bytes[WALLPAPER_MANIFEST_SERIALIZED_BYTES];
    size_t length = sizeof(bytes);
    if (!wallpaper_manifest_encode(manifest, bytes, &length)) {
        return false;
    }
    const unsigned slot = (unsigned)(manifest->generation & 1U);
    if (!repository->kv.set(
            repository->kv.ctx, k_manifest_keys[slot], bytes, length)) {
        return false;
    }
    uint8_t readback[WALLPAPER_MANIFEST_SERIALIZED_BYTES];
    size_t readback_length = sizeof(readback);
    wallpaper_manifest_t decoded;
    if (!repository->kv.get(
            repository->kv.ctx, k_manifest_keys[slot],
            readback, &readback_length) ||
        !wallpaper_manifest_decode(
            &decoded, readback, readback_length) ||
        decoded.item_count != manifest->item_count ||
        decoded.generation != manifest->generation ||
        decoded.next_item_id != manifest->next_item_id ||
        memcmp(
            decoded.items, manifest->items,
            manifest->item_count * sizeof(manifest->items[0])) != 0) {
        return false;
    }
    return repository->kv.commit(repository->kv.ctx);
}

static bool manifest_references(
    const wallpaper_manifest_t *manifest, const char *key)
{
    for (size_t index = 0U; index < manifest->item_count; ++index) {
        if (strcmp(manifest->items[index].blob_key, key) == 0) {
            return true;
        }
    }
    return false;
}

static void cleanup_listing(
    wallpaper_repository_t *repository, const listing_t *listing)
{
    for (size_t index = 0U; index < listing->count; ++index) {
        const listed_blob_t *blob = &listing->blobs[index];
        if ((blob->custom &&
             !manifest_references(&repository->manifest, blob->key)) ||
            strcmp(blob->key, WALLPAPER_REPOSITORY_STAGING_KEY) == 0) {
            (void)eebadge_blob_remove(&repository->blobs, blob->key);
        }
    }
}

static const listed_blob_t *find_listed(
    const listing_t *listing, const char *key)
{
    for (size_t index = 0U; index < listing->count; ++index) {
        if (strcmp(listing->blobs[index].key, key) == 0) {
            return &listing->blobs[index];
        }
    }
    return NULL;
}

static void build_entries(
    wallpaper_repository_t *repository, const listing_t *listing)
{
    memset(repository->custom, 0, sizeof(repository->custom));
    for (size_t index = 0U; index < repository->manifest.item_count; ++index) {
        const wallpaper_manifest_item_t *source =
            &repository->manifest.items[index];
        wallpaper_entry_t *target = &repository->custom[index];
        target->item_id = source->item_id;
        snprintf(target->id, sizeof(target->id), "custom-%lu",
                 (unsigned long)source->item_id);
        memcpy(target->title, source->title, sizeof(target->title));
        memcpy(target->subtitle, source->subtitle, sizeof(target->subtitle));
        memcpy(target->blob_key, source->blob_key, sizeof(target->blob_key));
        target->byte_length = source->byte_length;
        const listed_blob_t *blob = find_listed(listing, source->blob_key);
        target->available =
            blob != NULL && blob->size == source->byte_length &&
            verify_blob(
                &repository->blobs, source->blob_key,
                source->byte_length, source->digest);
    }
}

void wallpaper_repository_default_config(
    wallpaper_repository_config_t *config)
{
    if (config != NULL) {
        config->custom_capacity = 3U;
        config->blob_directory = "/wallpapers";
    }
}

bool wallpaper_repository_open(
    wallpaper_repository_t *repository,
    const eebadge_blob_store_t *blobs,
    const eebadge_kv_store_t *kv,
    const wallpaper_repository_config_t *config)
{
    if (repository == NULL || !blob_ready(blobs) || !kv_ready(kv) ||
        config == NULL || config->custom_capacity == 0U ||
        config->custom_capacity > WALLPAPER_MANIFEST_MAX_ITEMS ||
        !eebadge_blob_store_directory_matches(
            blobs, config->blob_directory)) {
        return false;
    }
    memset(repository, 0, sizeof(*repository));
    repository->blobs = *blobs;
    repository->kv = *kv;
    repository->config = *config;
    listing_t listing;
    if (!collect_listing(blobs, &listing)) {
        return false;
    }
    wallpaper_manifest_t slots[2];
    const bool valid0 = load_manifest(kv, 0U, &slots[0]);
    const bool valid1 = load_manifest(kv, 1U, &slots[1]);
    if (valid0 && (!valid1 || slots[0].generation >= slots[1].generation))
        repository->manifest = slots[0];
    else if (valid1)
        repository->manifest = slots[1];
    else
        wallpaper_manifest_initialize(&repository->manifest);

    bool normalization_needed = false;
    if (listing.maximum_item_id >= repository->manifest.next_item_id) {
        repository->manifest.next_item_id =
            listing.maximum_item_id == UINT32_MAX
                ? UINT32_MAX : listing.maximum_item_id + 1U;
        normalization_needed = true;
    }
    while (repository->manifest.item_count > config->custom_capacity) {
        memmove(
            &repository->manifest.items[0],
            &repository->manifest.items[1],
            (repository->manifest.item_count - 1U) *
                sizeof(repository->manifest.items[0]));
        repository->manifest.item_count--;
        normalization_needed = true;
    }
    repository->item_id_exhausted =
        repository->manifest.next_item_id == UINT32_MAX;
    if (normalization_needed) {
        if (repository->manifest.generation == UINT64_MAX) {
            return false;
        }
        repository->manifest.generation++;
        if (!publish_manifest(repository, &repository->manifest)) {
            return false;
        }
    }
    cleanup_listing(repository, &listing);
    listing_t current;
    if (!collect_listing(blobs, &current)) {
        return false;
    }
    build_entries(repository, &current);
    return true;
}

bool wallpaper_repository_add(
    wallpaper_repository_t *repository, const char *title,
    const uint8_t *bytes, size_t length, const uint8_t digest[32],
    uint32_t *item_id)
{
    if (repository == NULL || repository->item_id_exhausted ||
        repository->manifest.generation == UINT64_MAX ||
        repository->manifest.next_item_id == UINT32_MAX ||
        title == NULL || title[0] == '\0' ||
        strlen(title) >= WALLPAPER_MANIFEST_TITLE_BYTES ||
        bytes == NULL || length == 0U || length > UINT32_MAX ||
        digest == NULL || item_id == NULL) {
        return false;
    }
    if (!eebadge_blob_open_staging(
            &repository->blobs, WALLPAPER_REPOSITORY_STAGING_KEY,
            (uint32_t)length) ||
        !eebadge_blob_append(
            &repository->blobs, WALLPAPER_REPOSITORY_STAGING_KEY,
            0U, bytes, length) ||
        !eebadge_blob_sync(
            &repository->blobs, WALLPAPER_REPOSITORY_STAGING_KEY) ||
        !verify_blob(
            &repository->blobs, WALLPAPER_REPOSITORY_STAGING_KEY,
            length, digest)) {
        return false;
    }
    const uint32_t next_id = repository->manifest.next_item_id;
    char immutable[WALLPAPER_MANIFEST_BLOB_KEY_BYTES];
    snprintf(immutable, sizeof(immutable), "wp_%08lu.bin",
             (unsigned long)next_id);
    if (!eebadge_blob_rename(
            &repository->blobs, WALLPAPER_REPOSITORY_STAGING_KEY,
            immutable)) {
        return false;
    }

    wallpaper_manifest_t proposed = repository->manifest;
    char evicted[WALLPAPER_MANIFEST_MAX_ITEMS]
                [WALLPAPER_MANIFEST_BLOB_KEY_BYTES] = {{0}};
    size_t evicted_count = 0U;
    const size_t capacity = repository->config.custom_capacity;
    while (proposed.item_count >= capacity) {
        memcpy(
            evicted[evicted_count++], proposed.items[0].blob_key,
            sizeof(evicted[0]));
        memmove(&proposed.items[0], &proposed.items[1],
                (proposed.item_count - 1U) * sizeof(proposed.items[0]));
        proposed.item_count--;
    }
    wallpaper_manifest_item_t *entry =
        &proposed.items[proposed.item_count++];
    memset(entry, 0, sizeof(*entry));
    entry->item_id = next_id;
    entry->byte_length = (uint32_t)length;
    memcpy(entry->title, title, strlen(title) + 1U);
    memcpy(entry->blob_key, immutable, strlen(immutable) + 1U);
    memcpy(entry->digest, digest, sizeof(entry->digest));
    proposed.next_item_id++;
    proposed.generation++;
    if (!publish_manifest(repository, &proposed)) {
        return false;
    }
    repository->manifest = proposed;
    *item_id = next_id;
    listing_t listing;
    if (collect_listing(&repository->blobs, &listing)) {
        build_entries(repository, &listing);
    }
    for (size_t index = 0U; index < evicted_count; ++index) {
        (void)eebadge_blob_remove(&repository->blobs, evicted[index]);
    }
    return true;
}

size_t wallpaper_repository_custom_count(
    const wallpaper_repository_t *repository)
{
    return repository == NULL ? 0U : repository->manifest.item_count;
}

size_t wallpaper_repository_total_count(
    const wallpaper_repository_t *repository)
{
    return WALLPAPER_REPOSITORY_BUILTIN_COUNT +
           wallpaper_repository_custom_count(repository);
}

const wallpaper_entry_t *wallpaper_repository_custom_at(
    const wallpaper_repository_t *repository, size_t index)
{
    return repository != NULL && index < repository->manifest.item_count
        ? &repository->custom[index] : NULL;
}

const wallpaper_entry_t *wallpaper_repository_at(
    const wallpaper_repository_t *repository, size_t index)
{
    if (index < WALLPAPER_REPOSITORY_BUILTIN_COUNT)
        return &k_builtins[index];
    return wallpaper_repository_custom_at(
        repository, index - WALLPAPER_REPOSITORY_BUILTIN_COUNT);
}

bool wallpaper_repository_read(
    const wallpaper_repository_t *repository, uint32_t item_id,
    uint32_t offset, uint8_t *bytes, size_t length)
{
    if (repository == NULL) return false;
    for (size_t index = 0U; index < repository->manifest.item_count; ++index) {
        const wallpaper_entry_t *entry = &repository->custom[index];
        if (entry->item_id == item_id && entry->available &&
            offset <= entry->byte_length &&
            length <= entry->byte_length - offset) {
            return eebadge_blob_read(
                &repository->blobs, entry->blob_key, offset, bytes, length);
        }
    }
    return false;
}

bool wallpaper_repository_factory_reset(wallpaper_repository_t *repository)
{
    if (repository == NULL) {
        return false;
    }
    listing_t listing;
    if (!collect_listing(&repository->blobs, &listing)) {
        return false;
    }
    for (size_t index = 0U; index < listing.count; ++index) {
        const listed_blob_t *blob = &listing.blobs[index];
        if ((blob->custom ||
             strcmp(blob->key, WALLPAPER_REPOSITORY_STAGING_KEY) == 0) &&
            !eebadge_blob_remove(&repository->blobs, blob->key)) {
            return false;
        }
    }
    if (!repository->kv.erase(
            repository->kv.ctx, k_manifest_keys[0]) ||
        !repository->kv.erase(
            repository->kv.ctx, k_manifest_keys[1]) ||
        !repository->kv.commit(repository->kv.ctx)) {
        return false;
    }
    wallpaper_manifest_initialize(&repository->manifest);
    repository->item_id_exhausted = false;
    listing_t empty;
    memset(&empty, 0, sizeof(empty));
    build_entries(repository, &empty);
    return true;
}

size_t wallpaper_repository_count(void)
{
    return WALLPAPER_REPOSITORY_BUILTIN_COUNT;
}

const wallpaper_entry_t *wallpaper_repository_get(size_t index)
{
    return index < WALLPAPER_REPOSITORY_BUILTIN_COUNT
        ? &k_builtins[index] : NULL;
}
