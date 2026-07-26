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

static bool kv_ready(const eebadge_kv_store_t *kv)
{
    return kv != NULL && kv->get != NULL && kv->set != NULL &&
           kv->erase != NULL && kv->commit != NULL;
}

static bool load_manifest(
    const eebadge_kv_store_t *kv, unsigned slot, wallpaper_manifest_t *out)
{
    size_t length = sizeof(*out);
    return kv->get(kv->ctx, k_manifest_keys[slot], out, &length) &&
           wallpaper_manifest_is_valid(out, length);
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

static void remove_unreferenced_blobs(wallpaper_repository_t *repository)
{
    for (uint32_t id = 1U; id <= repository->manifest.next_item_id; ++id) {
        char key[WALLPAPER_MANIFEST_BLOB_KEY_BYTES];
        snprintf(key, sizeof(key), "wp_%08lu.bin", (unsigned long)id);
        if (!manifest_references(&repository->manifest, key)) {
            (void)eebadge_blob_remove(&repository->blobs, key);
        }
        if (id == UINT32_MAX) {
            break;
        }
    }
}

static void build_entries(wallpaper_repository_t *repository)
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
        target->available = source->byte_length > 0U &&
            eebadge_blob_read(&repository->blobs, source->blob_key,
                              0U, (uint8_t *)&target->built_in, 1U);
        target->built_in = false;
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
    if (repository == NULL || blobs == NULL || !kv_ready(kv) ||
        config == NULL || config->custom_capacity == 0U ||
        config->custom_capacity > WALLPAPER_MANIFEST_MAX_ITEMS) {
        return false;
    }
    memset(repository, 0, sizeof(*repository));
    repository->blobs = *blobs;
    repository->kv = *kv;
    repository->config = *config;
    wallpaper_manifest_t slots[2];
    const bool valid0 = load_manifest(kv, 0U, &slots[0]);
    const bool valid1 = load_manifest(kv, 1U, &slots[1]);
    if (valid0 && (!valid1 || slots[0].generation > slots[1].generation))
        repository->manifest = slots[0];
    else if (valid1)
        repository->manifest = slots[1];
    else
        wallpaper_manifest_initialize(&repository->manifest);
    (void)eebadge_blob_remove(blobs, WALLPAPER_REPOSITORY_STAGING_KEY);
    remove_unreferenced_blobs(repository);
    build_entries(repository);
    return true;
}

bool wallpaper_repository_add(
    wallpaper_repository_t *repository, const char *title,
    const uint8_t *bytes, size_t length, const uint8_t digest[32],
    uint32_t *item_id)
{
    if (repository == NULL || title == NULL || title[0] == '\0' ||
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
    char evicted[WALLPAPER_MANIFEST_BLOB_KEY_BYTES] = {0};
    const size_t capacity = repository->config.custom_capacity;
    if (proposed.item_count >= capacity) {
        memcpy(evicted, proposed.items[0].blob_key, sizeof(evicted));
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
    wallpaper_manifest_seal(&proposed);
    const unsigned slot = (unsigned)(proposed.generation & 1U);
    if (!repository->kv.set(
            repository->kv.ctx, k_manifest_keys[slot],
            &proposed, sizeof(proposed))) {
        return false;
    }
    wallpaper_manifest_t readback;
    size_t readback_length = sizeof(readback);
    if (!repository->kv.get(
            repository->kv.ctx, k_manifest_keys[slot],
            &readback, &readback_length) ||
        !wallpaper_manifest_is_valid(&readback, readback_length) ||
        memcmp(&readback, &proposed, sizeof(proposed)) != 0) {
        return false;
    }
    if (!repository->kv.commit(repository->kv.ctx)) {
        return false;
    }
    repository->manifest = proposed;
    build_entries(repository);
    *item_id = next_id;
    if (evicted[0] != '\0' &&
        !eebadge_blob_remove(&repository->blobs, evicted)) {
        return false;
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
    if (repository == NULL) return false;
    bool ok = true;
    for (size_t index = 0U; index < repository->manifest.item_count; ++index)
        ok = eebadge_blob_remove(
                 &repository->blobs,
                 repository->manifest.items[index].blob_key) && ok;
    ok = eebadge_blob_remove(
             &repository->blobs, WALLPAPER_REPOSITORY_STAGING_KEY) && ok;
    ok = repository->kv.erase(
             repository->kv.ctx, k_manifest_keys[0]) && ok;
    ok = repository->kv.erase(
             repository->kv.ctx, k_manifest_keys[1]) && ok;
    ok = repository->kv.commit(repository->kv.ctx) && ok;
    wallpaper_manifest_initialize(&repository->manifest);
    build_entries(repository);
    return ok;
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
