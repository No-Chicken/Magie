#include "wallpaper_repository.h"

#include <stdio.h>
#include <string.h>

#include "eebadge/wallpaper_animation.h"

static const char *const k_manifest_keys[2] = {
    "wp_manifest_0", "wp_manifest_1"
};
static const char k_hidden_builtins_key[] = "wp_bi_hidden";

enum {
    WALLPAPER_BUILTIN_VISIBILITY_VERSION = 1U,
    WALLPAPER_BUILTIN_VISIBILITY_BYTES = 8U,
    WALLPAPER_REPOSITORY_VERIFY_CHUNK_BYTES = 512U,
};

static const wallpaper_entry_t k_builtins[WALLPAPER_REPOSITORY_BUILTIN_COUNT] = {
    {.item_id = WALLPAPER_REPOSITORY_BUILTIN_ID_BASE + 1U,
     .id = "eepaki", .title = "EEPaki",
     .subtitle = "Built-in wallpaper",
     .blob_key = "builtin/eepaki",
     .media = {.kind = WALLPAPER_MEDIA_STATIC,
               .package_version = 0U,
               .frame_count = 1U,
               .duration_ticks = 0U},
     .built_in = true, .available = true},
    {.item_id = WALLPAPER_REPOSITORY_BUILTIN_ID_BASE + 2U,
     .id = "home_wallpaper_1", .title = "Wallpaper 1",
     .subtitle = "Built-in wallpaper",
     .blob_key = "builtin/home-1",
     .media = {.kind = WALLPAPER_MEDIA_STATIC,
               .package_version = 0U,
               .frame_count = 1U,
               .duration_ticks = 0U},
     .built_in = true, .available = true},
    {.item_id = WALLPAPER_REPOSITORY_BUILTIN_ID_BASE + 3U,
     .id = "home_wallpaper_2", .title = "Wallpaper 2",
     .subtitle = "Built-in wallpaper",
     .blob_key = "builtin/home-2",
     .media = {.kind = WALLPAPER_MEDIA_STATIC,
               .package_version = 0U,
               .frame_count = 1U,
               .duration_ticks = 0U},
     .built_in = true, .available = true},
    {.item_id = WALLPAPER_REPOSITORY_BUILTIN_ID_BASE + 4U,
     .id = "home_wallpaper_3", .title = "Wallpaper 3",
     .subtitle = "Built-in wallpaper",
     .blob_key = "builtin/home-3",
     .media = {.kind = WALLPAPER_MEDIA_STATIC,
               .package_version = 0U,
               .frame_count = 1U,
               .duration_ticks = 0U},
     .built_in = true, .available = true},
};

static const wallpaper_repository_media_t k_static_media = {
    .kind = WALLPAPER_MEDIA_STATIC,
    .package_version = 0U,
    .frame_count = 1U,
    .duration_ticks = 0U,
};

static void advance_catalog_revision(wallpaper_repository_t *repository)
{
    if (repository == NULL) {
        return;
    }
    repository->catalog_revision =
        repository->catalog_revision == UINT32_MAX
            ? 1U : repository->catalog_revision + 1U;
    if (repository->catalog_revision == 0U) {
        repository->catalog_revision = 1U;
    }
}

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

static bool sha256_consume(
    void *ctx, const uint8_t *bytes, size_t length)
{
    sha256_update((sha256_t *)ctx, bytes, length);
    return true;
}

static bool verify_blob(
    const eebadge_blob_store_t *blobs, const char *key, size_t length,
    const uint8_t expected[32])
{
    sha256_t sha;
    sha256_init(&sha);
    uint8_t chunk[WALLPAPER_REPOSITORY_VERIFY_CHUNK_BYTES];
    if (blobs->read_sequential != NULL) {
        if (!eebadge_blob_read_sequential(
                blobs, key, 0U, length, chunk, sizeof(chunk),
                sha256_consume, &sha)) {
            return false;
        }
    } else {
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
    }
    uint8_t actual[32];
    sha256_finish(&sha, actual);
    return memcmp(actual, expected, sizeof(actual)) == 0;
}

typedef struct {
    const eebadge_blob_store_t *blobs;
    const char *key;
} animation_header_source_t;

static size_t read_animation_header_at(
    void *ctx, uint32_t offset, uint8_t *bytes, size_t length)
{
    const animation_header_source_t *source = ctx;
    return source != NULL && eebadge_blob_read(
               source->blobs, source->key, offset, bytes, length)
               ? length
               : 0U;
}

static bool verify_animation_header(
    const eebadge_blob_store_t *blobs,
    const wallpaper_manifest_item_t *item)
{
    animation_header_source_t context = {
        .blobs = blobs,
        .key = item->blob_key,
    };
    const wallpaper_animation_source_t source = {
        .read_at = read_animation_header_at,
        .ctx = &context,
        .length = item->byte_length,
    };
    wallpaper_animation_header_t header;
    return wallpaper_animation_read_header(&source, &header) ==
               WALLPAPER_ANIMATION_OK &&
           header.frame_count == item->media.frame_count &&
           header.total_duration_ticks == item->media.duration_ticks &&
           header.total_length == item->byte_length;
}

typedef struct {
    const wallpaper_manifest_t *references;
    const char *preserved_key;
    char unreferenced[EEBADGE_STORAGE_KEY_MAX_BYTES + 1U];
    bool has_unreferenced;
    uint32_t maximum_item_id;
    bool referenced_seen[WALLPAPER_MANIFEST_MAX_ITEMS];
    uint32_t referenced_size[WALLPAPER_MANIFEST_MAX_ITEMS];
} namespace_scan_t;

static bool kv_ready(const eebadge_kv_store_t *kv)
{
    return kv != NULL && kv->probe != NULL && kv->get != NULL &&
           kv->set != NULL &&
           kv->erase != NULL && kv->commit != NULL &&
           kv->discard_pending != NULL;
}

static bool blob_ready(const eebadge_blob_store_t *blobs)
{
    return blobs != NULL && blobs->open_staging != NULL &&
           blobs->append != NULL && blobs->read != NULL &&
           blobs->sync != NULL && blobs->rename != NULL &&
           blobs->adopt != NULL &&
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

static bool scan_blob(void *ctx, const char *key, uint32_t size)
{
    namespace_scan_t *scan = ctx;
    if (!eebadge_storage_key_is_valid(key)) {
        return false;
    }
    uint32_t parsed_id = 0U;
    if (parse_custom_key(key, &parsed_id) &&
        parsed_id > scan->maximum_item_id) {
        scan->maximum_item_id = parsed_id;
    }
    bool referenced = false;
    if (scan->references != NULL) {
        for (size_t index = 0U;
             index < scan->references->item_count; ++index) {
            if (strcmp(
                    scan->references->items[index].blob_key, key) == 0) {
                scan->referenced_seen[index] = true;
                scan->referenced_size[index] = size;
                referenced = true;
                break;
            }
        }
    }
    if (!referenced &&
        (scan->preserved_key == NULL ||
         strcmp(key, scan->preserved_key) != 0) &&
        !scan->has_unreferenced) {
        memcpy(scan->unreferenced, key, strlen(key) + 1U);
        scan->has_unreferenced = true;
    }
    return true;
}

static bool scan_namespace(
    const eebadge_blob_store_t *blobs,
    const wallpaper_manifest_t *references, const char *preserved_key,
    namespace_scan_t *scan)
{
    memset(scan, 0, sizeof(*scan));
    scan->references = references;
    scan->preserved_key = preserved_key;
    return eebadge_blob_list(blobs, scan_blob, scan);
}

typedef struct {
    const char *key;
    uint32_t size;
    bool found;
} listed_blob_size_t;

static bool capture_listed_blob_size(
    void *ctx, const char *key, uint32_t size)
{
    listed_blob_size_t *listed = ctx;
    if (strcmp(listed->key, key) == 0) {
        listed->size = size;
        listed->found = true;
    }
    return true;
}

static bool listed_blob_size(
    const wallpaper_repository_t *repository, const char *key,
    uint32_t *size)
{
    listed_blob_size_t listed = {.key = key};
    if (!eebadge_blob_list(
            &repository->blobs, capture_listed_blob_size,
            &listed)) {
        return false;
    }
    *size = listed.found ? listed.size : 0U;
    return true;
}

static bool manifest_item_matches_content(
    const wallpaper_manifest_item_t *item, size_t length,
    const uint8_t digest[WALLPAPER_REPOSITORY_SHA256_BYTES])
{
    return item->byte_length == length &&
           memcmp(item->digest, digest, sizeof(item->digest)) == 0;
}

static bool manifest_items_have_same_content(
    const wallpaper_manifest_item_t *left,
    const wallpaper_manifest_item_t *right)
{
    return manifest_item_matches_content(
        left, right->byte_length, right->digest);
}

static bool scanned_manifest_blob_is_valid(
    const wallpaper_repository_t *repository,
    const namespace_scan_t *scan, size_t index)
{
    if (repository == NULL || scan == NULL ||
        index >= repository->manifest.item_count ||
        !scan->referenced_seen[index]) {
        return false;
    }
    const wallpaper_manifest_item_t *item =
        &repository->manifest.items[index];
    return scan->referenced_size[index] == item->byte_length &&
           verify_blob(
               &repository->blobs, item->blob_key,
               item->byte_length, item->digest);
}

static bool retained_duplicate_blobs_are_valid(
    const wallpaper_repository_t *repository,
    const namespace_scan_t *scan)
{
    for (size_t keep = 0U;
         keep < repository->manifest.item_count; ++keep) {
        bool already_grouped = false;
        for (size_t earlier = 0U; earlier < keep; ++earlier) {
            if (manifest_items_have_same_content(
                    &repository->manifest.items[earlier],
                    &repository->manifest.items[keep])) {
                already_grouped = true;
                break;
            }
        }
        if (already_grouped) {
            continue;
        }
        bool duplicate = false;
        for (size_t candidate = keep + 1U;
             candidate < repository->manifest.item_count; ++candidate) {
            if (manifest_items_have_same_content(
                    &repository->manifest.items[keep],
                    &repository->manifest.items[candidate])) {
                duplicate = true;
                break;
            }
        }
        if (duplicate &&
            !scanned_manifest_blob_is_valid(repository, scan, keep)) {
            return false;
        }
    }
    return true;
}

typedef enum {
    MANIFEST_LOAD_VALID = 0,
    MANIFEST_LOAD_ABSENT,
    MANIFEST_LOAD_INVALID,
    MANIFEST_LOAD_ERROR,
} manifest_load_result_t;

static manifest_load_result_t load_manifest(
    const eebadge_kv_store_t *kv, unsigned slot, wallpaper_manifest_t *out)
{
    const eebadge_kv_probe_result_t probe =
        kv->probe(kv->ctx, k_manifest_keys[slot]);
    if (probe == EEBADGE_PROBE_ABSENT) {
        return MANIFEST_LOAD_ABSENT;
    }
    if (probe != EEBADGE_PROBE_PRESENT) {
        return MANIFEST_LOAD_ERROR;
    }
    uint8_t bytes[WALLPAPER_MANIFEST_SERIALIZED_BYTES];
    size_t length = sizeof(bytes);
    if (!kv->get(kv->ctx, k_manifest_keys[slot], bytes, &length)) {
        return MANIFEST_LOAD_ERROR;
    }
    if (!wallpaper_manifest_decode(out, bytes, length)) {
        return MANIFEST_LOAD_INVALID;
    }
    return MANIFEST_LOAD_VALID;
}

static void discard_pending(wallpaper_repository_t *repository)
{
    (void)repository->kv.discard_pending(repository->kv.ctx);
}

static void encode_hidden_builtins(
    uint32_t mask, uint8_t out[WALLPAPER_BUILTIN_VISIBILITY_BYTES])
{
    memset(out, 0, WALLPAPER_BUILTIN_VISIBILITY_BYTES);
    out[0] = WALLPAPER_BUILTIN_VISIBILITY_VERSION;
    out[4] = (uint8_t)(mask & 0xffU);
    out[5] = (uint8_t)((mask >> 8U) & 0xffU);
    out[6] = (uint8_t)((mask >> 16U) & 0xffU);
    out[7] = (uint8_t)((mask >> 24U) & 0xffU);
}

static bool load_hidden_builtins(
    const eebadge_kv_store_t *kv, uint32_t *mask)
{
    const eebadge_kv_probe_result_t probe =
        kv->probe(kv->ctx, k_hidden_builtins_key);
    if (probe == EEBADGE_PROBE_ABSENT) {
        *mask = 0U;
        return true;
    }
    if (probe != EEBADGE_PROBE_PRESENT) {
        return false;
    }
    uint8_t bytes[WALLPAPER_BUILTIN_VISIBILITY_BYTES];
    size_t length = sizeof(bytes);
    if (!kv->get(kv->ctx, k_hidden_builtins_key, bytes, &length) ||
        length != sizeof(bytes) ||
        bytes[0] != WALLPAPER_BUILTIN_VISIBILITY_VERSION ||
        bytes[1] != 0U || bytes[2] != 0U || bytes[3] != 0U) {
        return false;
    }
    *mask = (uint32_t)bytes[4] |
            ((uint32_t)bytes[5] << 8U) |
            ((uint32_t)bytes[6] << 16U) |
            ((uint32_t)bytes[7] << 24U);
    return true;
}

static bool publish_hidden_builtins(
    wallpaper_repository_t *repository, uint32_t mask)
{
    uint8_t encoded[WALLPAPER_BUILTIN_VISIBILITY_BYTES];
    encode_hidden_builtins(mask, encoded);
    if (!repository->kv.set(
            repository->kv.ctx, k_hidden_builtins_key,
            encoded, sizeof(encoded))) {
        discard_pending(repository);
        return false;
    }
    uint8_t readback[WALLPAPER_BUILTIN_VISIBILITY_BYTES];
    size_t length = sizeof(readback);
    if (!repository->kv.get(
            repository->kv.ctx, k_hidden_builtins_key,
            readback, &length) ||
        length != sizeof(readback) ||
        memcmp(readback, encoded, sizeof(readback)) != 0) {
        discard_pending(repository);
        return false;
    }
    if (!repository->kv.commit(repository->kv.ctx)) {
        discard_pending(repository);
        return false;
    }
    return true;
}

static bool publish_manifest(
    wallpaper_repository_t *repository,
    const wallpaper_manifest_t *manifest)
{
    size_t length = sizeof(repository->manifest_publish_encode);
    if (!wallpaper_manifest_encode(
            manifest, repository->manifest_publish_encode, &length)) {
        return false;
    }
    const unsigned slot =
        (unsigned)(repository->active_manifest_slot ^ 1U);
    if (!repository->kv.set(
            repository->kv.ctx, k_manifest_keys[slot],
            repository->manifest_publish_encode, length)) {
        discard_pending(repository);
        return false;
    }
    size_t readback_length = sizeof(repository->manifest_publish_readback);
    if (!repository->kv.get(
            repository->kv.ctx, k_manifest_keys[slot],
            repository->manifest_publish_readback, &readback_length) ||
        !wallpaper_manifest_decode(
            &repository->manifest_publish_decoded,
            repository->manifest_publish_readback, readback_length) ||
        repository->manifest_publish_decoded.item_count !=
            manifest->item_count ||
        repository->manifest_publish_decoded.generation !=
            manifest->generation ||
        repository->manifest_publish_decoded.next_item_id !=
            manifest->next_item_id ||
        memcmp(
            repository->manifest_publish_decoded.items, manifest->items,
            manifest->item_count * sizeof(manifest->items[0])) != 0) {
        discard_pending(repository);
        return false;
    }
    if (!repository->kv.commit(repository->kv.ctx)) {
        discard_pending(repository);
        return false;
    }
    repository->active_manifest_slot = (uint8_t)slot;
    return true;
}

static bool cleanup_namespace(
    wallpaper_repository_t *repository,
    const wallpaper_manifest_t *references,
    const char *preserved_key,
    namespace_scan_t *confirmed)
{
    for (;;) {
        namespace_scan_t scan;
        if (!scan_namespace(
                &repository->blobs, references, preserved_key, &scan)) {
            return false;
        }
        if (!scan.has_unreferenced) {
            if (confirmed != NULL) {
                *confirmed = scan;
            }
            return true;
        }
        if (!eebadge_blob_remove(
                &repository->blobs, scan.unreferenced)) {
            return false;
        }
    }
}

static void populate_entry(
    wallpaper_entry_t *target,
    const wallpaper_manifest_item_t *source)
{
    memset(target, 0, sizeof(*target));
    target->item_id = source->item_id;
    snprintf(target->id, sizeof(target->id), "custom-%lu",
             (unsigned long)source->item_id);
    memcpy(target->title, source->title, sizeof(target->title));
    memcpy(target->subtitle, source->subtitle, sizeof(target->subtitle));
    memcpy(target->blob_key, source->blob_key, sizeof(target->blob_key));
    target->byte_length = source->byte_length;
    target->media = source->media;
}

static void build_entries(
    wallpaper_repository_t *repository, const namespace_scan_t *scan)
{
    memset(repository->custom, 0, sizeof(repository->custom));
    for (size_t index = 0U; index < repository->manifest.item_count; ++index) {
        const wallpaper_manifest_item_t *source =
            &repository->manifest.items[index];
        wallpaper_entry_t *target = &repository->custom[index];
        populate_entry(target, source);
        target->available = scan->referenced_seen[index] &&
            scan->referenced_size[index] == source->byte_length &&
            (source->media.kind == WALLPAPER_MEDIA_ANIMATION
                 ? verify_animation_header(&repository->blobs, source)
                 : verify_blob(
                       &repository->blobs, source->blob_key,
                       source->byte_length, source->digest));
    }
}

static void publish_committed_entries(
    wallpaper_repository_t *repository, uint32_t new_item_id)
{
    wallpaper_entry_t previous[WALLPAPER_MANIFEST_MAX_ITEMS];
    memcpy(previous, repository->custom, sizeof(previous));
    memset(repository->custom, 0, sizeof(repository->custom));
    for (size_t index = 0U; index < repository->manifest.item_count; ++index) {
        const wallpaper_manifest_item_t *source =
            &repository->manifest.items[index];
        wallpaper_entry_t *target = &repository->custom[index];
        populate_entry(target, source);
        if (source->item_id == new_item_id) {
            target->available = true;
            continue;
        }
        for (size_t old = 0U; old < WALLPAPER_MANIFEST_MAX_ITEMS; ++old) {
            if (previous[old].item_id == source->item_id) {
                target->available = previous[old].available;
                break;
            }
        }
    }
}

static bool bounded_title_length(const char *title, size_t *length)
{
    if (title == NULL) {
        return false;
    }
    for (size_t index = 0U;
         index < WALLPAPER_MANIFEST_TITLE_BYTES; ++index) {
        if (title[index] == '\0') {
            *length = index;
            return index > 0U;
        }
    }
    return false;
}

void wallpaper_repository_default_config(
    wallpaper_repository_config_t *config)
{
    if (config != NULL) {
        config->custom_capacity = WALLPAPER_MANIFEST_MAX_ITEMS;
        config->blob_directory = "/wallpapers";
    }
}

static uint32_t schema_version_from_bytes(const uint8_t bytes[4])
{
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8U) |
           ((uint32_t)bytes[2] << 16U) | ((uint32_t)bytes[3] << 24U);
}

static void schema_version_to_bytes(uint32_t version, uint8_t bytes[4])
{
    bytes[0] = (uint8_t)version;
    bytes[1] = (uint8_t)(version >> 8U);
    bytes[2] = (uint8_t)(version >> 16U);
    bytes[3] = (uint8_t)(version >> 24U);
}

static bool ensure_current_schema(wallpaper_repository_t *repository)
{
    const eebadge_kv_probe_result_t probe = repository->kv.probe(
        repository->kv.ctx, WALLPAPER_REPOSITORY_SCHEMA_KEY);
    if (probe == EEBADGE_PROBE_PRESENT) {
        uint8_t marker[4];
        size_t length = sizeof(marker);
        if (!repository->kv.get(
                repository->kv.ctx, WALLPAPER_REPOSITORY_SCHEMA_KEY,
                marker, &length)) {
            return false;
        }
        if (length == sizeof(marker) &&
            schema_version_from_bytes(marker) ==
                WALLPAPER_REPOSITORY_SCHEMA_VERSION) {
            return true;
        }
    } else if (probe != EEBADGE_PROBE_ABSENT) {
        return false;
    }

    if (!cleanup_namespace(repository, NULL, NULL, NULL)) {
        return false;
    }

    uint8_t marker[4];
    schema_version_to_bytes(
        WALLPAPER_REPOSITORY_SCHEMA_VERSION, marker);
    if (!repository->kv.erase(
            repository->kv.ctx, k_manifest_keys[0]) ||
        !repository->kv.erase(
            repository->kv.ctx, k_manifest_keys[1]) ||
        !repository->kv.erase(
            repository->kv.ctx, k_hidden_builtins_key) ||
        !repository->kv.set(
            repository->kv.ctx, WALLPAPER_REPOSITORY_SCHEMA_KEY,
            marker, sizeof(marker))) {
        discard_pending(repository);
        return false;
    }
    uint8_t readback[4];
    size_t readback_length = sizeof(readback);
    if (!repository->kv.get(
            repository->kv.ctx, WALLPAPER_REPOSITORY_SCHEMA_KEY,
            readback, &readback_length) ||
        readback_length != sizeof(readback) ||
        memcmp(readback, marker, sizeof(readback)) != 0 ||
        !repository->kv.commit(repository->kv.ctx)) {
        discard_pending(repository);
        return false;
    }
    return true;
}

static wallpaper_repository_space_t repository_space_with_content(
    const wallpaper_repository_t *repository, uint32_t protected_item_id,
    size_t duplicate_length,
    const uint8_t duplicate_digest[WALLPAPER_REPOSITORY_SHA256_BYTES])
{
    wallpaper_repository_space_t result = {0};
    if (repository == NULL) {
        return result;
    }
    result.generation = repository->manifest.generation;
    result.item_count = repository->manifest.item_count;
    result.item_limit = WALLPAPER_MANIFEST_MAX_ITEMS;
    result.reservation_active = repository->reservation_active;
    result.staging_expected_bytes =
        repository->reservation_active
            ? repository->reservation_expected_bytes : 0U;
    result.cleanup_pending = repository->cleanup_pending;
    for (size_t index = 0U; index < repository->manifest.item_count; ++index) {
        const wallpaper_manifest_item_t *item =
            &repository->manifest.items[index];
        result.committed_blob_bytes += item->byte_length;
        if (item->item_id != protected_item_id &&
            (duplicate_digest == NULL ||
             !manifest_item_matches_content(
                 item, duplicate_length, duplicate_digest))) {
            result.reclaimable_bytes += item->byte_length;
        }
    }
    eebadge_blob_space_t measured;
    if (!eebadge_blob_space(&repository->blobs, &measured)) {
        return result;
    }
    result.geometry_valid = true;
    result.total_bytes = measured.total_bytes;
    result.used_bytes = measured.used_bytes;
    result.free_bytes = measured.total_bytes - measured.used_bytes;
    uint64_t available = result.free_bytes;
    if (UINT64_MAX - available < result.reclaimable_bytes) {
        available = UINT64_MAX;
    } else {
        available += result.reclaimable_bytes;
    }
    if (available > WALLPAPER_REPOSITORY_RESERVE_BYTES) {
        available -= WALLPAPER_REPOSITORY_RESERVE_BYTES;
    } else {
        available = 0U;
    }
    result.max_acceptable_bytes =
        available < WALLPAPER_REPOSITORY_ANIMATION_MAX_BYTES
            ? available : WALLPAPER_REPOSITORY_ANIMATION_MAX_BYTES;
    return result;
}

wallpaper_repository_space_t wallpaper_repository_space(
    const wallpaper_repository_t *repository, uint32_t protected_item_id)
{
    return repository_space_with_content(
        repository, protected_item_id, 0U, NULL);
}

static void clear_reservation(wallpaper_repository_t *repository)
{
    repository->reservation_active = false;
    repository->reservation_expected_bytes = 0U;
    repository->reservation_protected_item_id = 0U;
    repository->reservation_duplicate_item_id = 0U;
}

static size_t find_content_index(
    const wallpaper_repository_t *repository, size_t length,
    const uint8_t digest[WALLPAPER_REPOSITORY_SHA256_BYTES])
{
    for (size_t index = 0U;
         index < repository->manifest.item_count; ++index) {
        const wallpaper_manifest_item_t *item =
            &repository->manifest.items[index];
        if (manifest_item_matches_content(item, length, digest)) {
            return index;
        }
    }
    return SIZE_MAX;
}

static bool admission_has_item_slot_or_victims(
    const wallpaper_repository_t *repository, size_t length,
    const uint8_t digest[WALLPAPER_REPOSITORY_SHA256_BYTES],
    uint32_t protected_item_id)
{
    if (find_content_index(repository, length, digest) != SIZE_MAX ||
        repository->manifest.item_count <
            repository->config.custom_capacity) {
        return true;
    }
    size_t victims_needed =
        repository->manifest.item_count -
        repository->config.custom_capacity + 1U;
    for (size_t index = 0U;
         index < repository->manifest.item_count; ++index) {
        const wallpaper_manifest_item_t *item =
            &repository->manifest.items[index];
        if (item->item_id == protected_item_id ||
            manifest_item_matches_content(item, length, digest)) {
            continue;
        }
        if (--victims_needed == 0U) {
            return true;
        }
    }
    return false;
}

wallpaper_repository_reserve_result_t wallpaper_repository_reserve(
    wallpaper_repository_t *repository, uint32_t incoming_bytes,
    const uint8_t digest[WALLPAPER_REPOSITORY_SHA256_BYTES],
    uint32_t protected_item_id)
{
    if (repository == NULL || incoming_bytes == 0U ||
        incoming_bytes > WALLPAPER_REPOSITORY_ANIMATION_MAX_BYTES ||
        digest == NULL) {
        if (repository != NULL && !repository->reservation_active) {
            clear_reservation(repository);
        }
        return WALLPAPER_REPOSITORY_RESERVE_INVALID;
    }
    if (repository->reservation_active) {
        return WALLPAPER_REPOSITORY_RESERVE_BUSY;
    }
    clear_reservation(repository);
    const size_t duplicate_index =
        find_content_index(repository, incoming_bytes, digest);
    if (duplicate_index == SIZE_MAX &&
        (repository->item_id_exhausted ||
         repository->manifest.next_item_id == UINT32_MAX ||
         repository->manifest.generation == UINT64_MAX)) {
        return WALLPAPER_REPOSITORY_RESERVE_FULL;
    }
    if (!admission_has_item_slot_or_victims(
            repository, incoming_bytes, digest,
            protected_item_id)) {
        return WALLPAPER_REPOSITORY_RESERVE_FULL;
    }
    if (!cleanup_namespace(repository, &repository->manifest, NULL, NULL)) {
        repository->cleanup_pending = true;
        return WALLPAPER_REPOSITORY_RESERVE_IO;
    }
    const uint32_t duplicate_item_id =
        duplicate_index == SIZE_MAX
            ? 0U
            : repository->manifest.items[duplicate_index].item_id;
    const wallpaper_repository_space_t space =
        repository_space_with_content(
            repository, protected_item_id, incoming_bytes, digest);
    if (!space.geometry_valid) {
        return WALLPAPER_REPOSITORY_RESERVE_IO;
    }
    const uint64_t required =
        (uint64_t)incoming_bytes + WALLPAPER_REPOSITORY_RESERVE_BYTES;
    if (space.free_bytes < required) {
        bool victims[WALLPAPER_MANIFEST_MAX_ITEMS] = {false};
        uint64_t reclaimed = 0U;
        for (size_t index = 0U;
             index < repository->manifest.item_count; ++index) {
            const wallpaper_manifest_item_t *item =
                &repository->manifest.items[index];
            if (item->item_id == protected_item_id ||
                manifest_item_matches_content(
                    item, incoming_bytes, digest)) {
                continue;
            }
            uint32_t actual_bytes = 0U;
            if (!listed_blob_size(
                    repository, item->blob_key, &actual_bytes)) {
                return WALLPAPER_REPOSITORY_RESERVE_IO;
            }
            victims[index] = true;
            reclaimed += actual_bytes;
            if (reclaimed >= required - space.free_bytes) {
                break;
            }
        }
        if (reclaimed < required - space.free_bytes) {
            return WALLPAPER_REPOSITORY_RESERVE_FULL;
        }
        if (repository->manifest.generation == UINT64_MAX) {
            return WALLPAPER_REPOSITORY_RESERVE_IO;
        }
        wallpaper_manifest_t proposed = repository->manifest;
        proposed.item_count = 0U;
        for (size_t index = 0U;
             index < repository->manifest.item_count; ++index) {
            if (!victims[index]) {
                proposed.items[proposed.item_count++] =
                    repository->manifest.items[index];
            }
        }
        memset(
            &proposed.items[proposed.item_count], 0,
            (WALLPAPER_MANIFEST_MAX_ITEMS - proposed.item_count) *
                sizeof(proposed.items[0]));
        proposed.generation++;
        if (!publish_manifest(repository, &proposed)) {
            return WALLPAPER_REPOSITORY_RESERVE_IO;
        }
        repository->manifest = proposed;
        publish_committed_entries(repository, 0U);
        advance_catalog_revision(repository);
        repository->cleanup_pending = !cleanup_namespace(
            repository, &repository->manifest, NULL, NULL);
        if (repository->cleanup_pending) {
            return WALLPAPER_REPOSITORY_RESERVE_IO;
        }
        const wallpaper_repository_space_t after =
            repository_space_with_content(
                repository, protected_item_id,
                incoming_bytes, digest);
        if (!after.geometry_valid || after.free_bytes < required) {
            repository->cleanup_pending = !after.geometry_valid;
            return after.geometry_valid
                       ? WALLPAPER_REPOSITORY_RESERVE_FULL
                       : WALLPAPER_REPOSITORY_RESERVE_IO;
        }
    }
    repository->reservation_active = true;
    repository->reservation_expected_bytes = incoming_bytes;
    repository->reservation_protected_item_id = protected_item_id;
    repository->reservation_duplicate_item_id = duplicate_item_id;
    return WALLPAPER_REPOSITORY_RESERVE_OK;
}

bool wallpaper_repository_release_reservation(
    wallpaper_repository_t *repository)
{
    if (repository == NULL) {
        return false;
    }
    const bool was_active = repository->reservation_active;
    clear_reservation(repository);
    return was_active;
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
    if (!ensure_current_schema(repository)) {
        return false;
    }
    wallpaper_manifest_t slots[2];
    const manifest_load_result_t load0 =
        load_manifest(kv, 0U, &slots[0]);
    const manifest_load_result_t load1 =
        load_manifest(kv, 1U, &slots[1]);
    if (load0 == MANIFEST_LOAD_ERROR ||
        load1 == MANIFEST_LOAD_ERROR) {
        return false;
    }
    const bool valid0 = load0 == MANIFEST_LOAD_VALID;
    const bool valid1 = load1 == MANIFEST_LOAD_VALID;
    if (valid0 && (!valid1 || slots[0].generation >= slots[1].generation)) {
        repository->manifest = slots[0];
        repository->active_manifest_slot = 0U;
    } else if (valid1) {
        repository->manifest = slots[1];
        repository->active_manifest_slot = 1U;
    } else if (load0 == MANIFEST_LOAD_ABSENT &&
               load1 == MANIFEST_LOAD_ABSENT) {
        wallpaper_manifest_initialize(&repository->manifest);
        repository->active_manifest_slot = 0U;
    } else {
        return false;
    }
    if (!load_hidden_builtins(
            kv, &repository->hidden_builtin_mask)) {
        return false;
    }
    const wallpaper_manifest_t durable_manifest = repository->manifest;

    namespace_scan_t initial;
    if (!scan_namespace(blobs, &repository->manifest, NULL, &initial)) {
        return false;
    }
    const bool duplicate_retainers_valid =
        retained_duplicate_blobs_are_valid(repository, &initial);
    const bool duplicates_merged =
        duplicate_retainers_valid &&
        wallpaper_manifest_merge_content_duplicates(
            &repository->manifest);
    const bool duplicate_retainer_fail_closed =
        !duplicate_retainers_valid;
    bool normalization_needed = duplicates_merged;
    if (initial.maximum_item_id >= repository->manifest.next_item_id) {
        repository->manifest.next_item_id =
            initial.maximum_item_id == UINT32_MAX
                ? UINT32_MAX : initial.maximum_item_id + 1U;
        normalization_needed = true;
    }
    const bool normalization_generation_exhausted =
        repository->manifest.generation == UINT64_MAX &&
        (normalization_needed ||
         repository->manifest.item_count > config->custom_capacity);
    const bool normalization_fail_closed =
        duplicate_retainer_fail_closed ||
        normalization_generation_exhausted;
    while (!normalization_fail_closed &&
           repository->manifest.item_count > config->custom_capacity) {
        memmove(
            &repository->manifest.items[0],
            &repository->manifest.items[1],
            (repository->manifest.item_count - 1U) *
                sizeof(repository->manifest.items[0]));
        repository->manifest.item_count--;
        normalization_needed = true;
    }
    const bool publish_normalization =
        !normalization_fail_closed &&
        normalization_needed;
    if (publish_normalization) {
        if (repository->manifest.generation == UINT64_MAX) {
            return false;
        }
        repository->manifest.generation++;
        if (!publish_manifest(repository, &repository->manifest)) {
            return false;
        }
    }
    if (normalization_fail_closed) {
        repository->manifest = durable_manifest;
        repository->item_id_exhausted =
            repository->manifest.next_item_id == UINT32_MAX;
        build_entries(repository, &initial);
        repository->cleanup_pending = initial.has_unreferenced;
        repository->catalog_revision = 1U;
        return true;
    }
    repository->item_id_exhausted =
        repository->manifest.next_item_id == UINT32_MAX;
    namespace_scan_t confirmed;
    if (!cleanup_namespace(
            repository, &repository->manifest, NULL, &confirmed)) {
        return false;
    }
    build_entries(repository, &confirmed);
    repository->cleanup_pending = false;
    repository->catalog_revision = 1U;
    return true;
}

static bool valid_add_request(
    const wallpaper_repository_t *repository, const char *title,
    size_t length, const uint8_t digest[32], uint32_t *item_id,
    size_t *title_length)
{
    if (repository == NULL || title_length == NULL ||
        !bounded_title_length(title, title_length) ||
        length == 0U || length > UINT32_MAX ||
        digest == NULL || item_id == NULL) {
        return false;
    }
    return find_content_index(repository, length, digest) != SIZE_MAX ||
           (!repository->item_id_exhausted &&
            repository->manifest.generation != UINT64_MAX &&
            repository->manifest.next_item_id != UINT32_MAX);
}

static wallpaper_repository_commit_result_t commit_duplicate_staging(
    wallpaper_repository_t *repository, const char *staging_key,
    const char *title, size_t title_length,
    const wallpaper_repository_media_t *media, size_t index,
    uint32_t *item_id)
{
    wallpaper_manifest_t proposed = repository->manifest;
    wallpaper_manifest_item_t *entry = &proposed.items[index];
    const uint32_t retained_item_id = entry->item_id;
    const bool metadata_changed =
        strcmp(entry->title, title) != 0 ||
        entry->subtitle[0] != '\0' ||
        memcmp(&entry->media, media, sizeof(*media)) != 0;
    if (metadata_changed) {
        if (proposed.generation == UINT64_MAX) {
            return WALLPAPER_REPOSITORY_COMMIT_FAILED_STAGING_PRESERVED;
        }
        memset(entry->title, 0, sizeof(entry->title));
        memcpy(entry->title, title, title_length + 1U);
        memset(entry->subtitle, 0, sizeof(entry->subtitle));
        entry->media = *media;
        proposed.generation++;
        if (!publish_manifest(repository, &proposed)) {
            return WALLPAPER_REPOSITORY_COMMIT_FAILED_STAGING_PRESERVED;
        }
        repository->manifest = proposed;
        publish_committed_entries(repository, 0U);
        advance_catalog_revision(repository);
    }
    bool availability_changed = false;
    for (size_t custom_index = 0U;
         custom_index < repository->manifest.item_count;
         ++custom_index) {
        wallpaper_entry_t *custom = &repository->custom[custom_index];
        if (custom->item_id == retained_item_id) {
            availability_changed = !custom->available;
            custom->available = true;
            break;
        }
    }
    if (availability_changed && !metadata_changed) {
        advance_catalog_revision(repository);
    }
    if (!eebadge_blob_remove(&repository->blobs, staging_key)) {
        return WALLPAPER_REPOSITORY_COMMIT_FAILED_STAGING_PRESERVED;
    }
    if (repository->reservation_active &&
        !wallpaper_repository_release_reservation(repository)) {
        return WALLPAPER_REPOSITORY_COMMIT_FAILED_STAGING_UNCONFIRMED;
    }
    *item_id = retained_item_id;
    return WALLPAPER_REPOSITORY_COMMIT_SUCCEEDED;
}

static wallpaper_repository_commit_result_t rollback_adopted_staging(
    wallpaper_repository_t *repository, const char *immutable_key,
    const char *staging_key)
{
    return eebadge_blob_adopt(
               &repository->blobs, immutable_key, staging_key)
               ? WALLPAPER_REPOSITORY_COMMIT_FAILED_STAGING_PRESERVED
               : WALLPAPER_REPOSITORY_COMMIT_FAILED_STAGING_UNCONFIRMED;
}

static wallpaper_repository_commit_result_t commit_verified_staging(
    wallpaper_repository_t *repository, const char *staging_key,
    const char *title, size_t title_length, size_t length,
    const uint8_t digest[32], const wallpaper_repository_media_t *media,
    uint32_t *item_id)
{
    if (!eebadge_storage_key_is_valid(staging_key)) {
        return WALLPAPER_REPOSITORY_COMMIT_FAILED_STAGING_UNCONFIRMED;
    }
    const size_t existing =
        find_content_index(repository, length, digest);
    if (existing != SIZE_MAX) {
        namespace_scan_t confirmed;
        if (!scan_namespace(
                &repository->blobs, &repository->manifest,
                NULL, &confirmed) ||
            !scanned_manifest_blob_is_valid(
                repository, &confirmed, existing)) {
            return WALLPAPER_REPOSITORY_COMMIT_FAILED_STAGING_PRESERVED;
        }
        return commit_duplicate_staging(
            repository, staging_key, title, title_length,
            media, existing, item_id);
    }
    const uint32_t next_id = repository->manifest.next_item_id;
    char immutable[WALLPAPER_MANIFEST_BLOB_KEY_BYTES];
    snprintf(immutable, sizeof(immutable), "wp_%08lu.bin",
             (unsigned long)next_id);
    wallpaper_manifest_t proposed = repository->manifest;
    const size_t capacity = repository->config.custom_capacity;
    while (proposed.item_count >= capacity) {
        size_t victim = 0U;
        while (victim < proposed.item_count &&
               (proposed.items[victim].item_id ==
                    repository->reservation_protected_item_id ||
                proposed.items[victim].item_id ==
                    repository->reservation_duplicate_item_id)) {
            ++victim;
        }
        if (victim == proposed.item_count) {
            return WALLPAPER_REPOSITORY_COMMIT_FAILED_STAGING_PRESERVED;
        }
        memmove(&proposed.items[victim], &proposed.items[victim + 1U],
                (proposed.item_count - victim - 1U) *
                    sizeof(proposed.items[0]));
        proposed.item_count--;
    }
    wallpaper_manifest_item_t *entry =
        &proposed.items[proposed.item_count++];
    memset(entry, 0, sizeof(*entry));
    entry->item_id = next_id;
    entry->byte_length = (uint32_t)length;
    memcpy(entry->title, title, title_length + 1U);
    memcpy(entry->blob_key, immutable, strlen(immutable) + 1U);
    memcpy(entry->digest, digest, sizeof(entry->digest));
    entry->media = *media;
    proposed.next_item_id++;
    proposed.generation++;
    if (!eebadge_blob_adopt(
            &repository->blobs, staging_key, immutable)) {
        return WALLPAPER_REPOSITORY_COMMIT_FAILED_STAGING_UNCONFIRMED;
    }
    if (!publish_manifest(repository, &proposed)) {
        return rollback_adopted_staging(
            repository, immutable, staging_key);
    }
    repository->manifest = proposed;
    publish_committed_entries(repository, next_id);
    advance_catalog_revision(repository);
    *item_id = next_id;
    repository->cleanup_pending = !cleanup_namespace(
        repository, &repository->manifest, NULL, NULL);
    if (repository->reservation_active) {
        (void)wallpaper_repository_release_reservation(repository);
    }
    return WALLPAPER_REPOSITORY_COMMIT_SUCCEEDED;
}

bool wallpaper_repository_add(
    wallpaper_repository_t *repository, const char *title,
    const uint8_t *bytes, size_t length, const uint8_t digest[32],
    uint32_t *item_id)
{
    size_t title_length = 0U;
    if (!valid_add_request(
            repository, title, length, digest, item_id, &title_length) ||
        bytes == NULL) {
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
    return commit_verified_staging(
               repository, WALLPAPER_REPOSITORY_STAGING_KEY,
               title, title_length, length, digest,
               &k_static_media, item_id) ==
           WALLPAPER_REPOSITORY_COMMIT_SUCCEEDED;
}

bool wallpaper_repository_commit_verified_staging(
    wallpaper_repository_t *repository, const char *staging_key,
    const char *title, size_t length, const uint8_t digest[32],
    uint32_t *item_id)
{
    return wallpaper_repository_commit_verified_staging_result(
               repository, staging_key, title, length, digest,
               item_id) == WALLPAPER_REPOSITORY_COMMIT_SUCCEEDED;
}

wallpaper_repository_commit_result_t
wallpaper_repository_commit_verified_staging_result(
    wallpaper_repository_t *repository, const char *staging_key,
    const char *title, size_t length, const uint8_t digest[32],
    uint32_t *item_id)
{
    static const char default_title[] = "Wallpaper";
    const char *resolved_title =
        title != NULL && title[0] == '\0' ? default_title : title;
    return wallpaper_repository_commit_verified_media_staging_result(
        repository, staging_key, resolved_title, length, digest,
        &k_static_media, item_id);
}

bool wallpaper_repository_commit_verified_media_staging(
    wallpaper_repository_t *repository, const char *staging_key,
    const char *title, size_t length, const uint8_t digest[32],
    const wallpaper_repository_media_t *media, uint32_t *item_id)
{
    return wallpaper_repository_commit_verified_media_staging_result(
               repository, staging_key, title, length, digest,
               media, item_id) ==
           WALLPAPER_REPOSITORY_COMMIT_SUCCEEDED;
}

wallpaper_repository_commit_result_t
wallpaper_repository_commit_verified_media_staging_result(
    wallpaper_repository_t *repository, const char *staging_key,
    const char *title, size_t length, const uint8_t digest[32],
    const wallpaper_repository_media_t *media, uint32_t *item_id)
{
    static const char default_title[] = "Wallpaper";
    const char *resolved_title =
        title != NULL && title[0] == '\0' ? default_title : title;
    size_t title_length = 0U;
    if (!valid_add_request(
            repository, resolved_title, length, digest,
            item_id, &title_length) ||
        !wallpaper_repository_media_is_semantically_valid(media, length)) {
        return WALLPAPER_REPOSITORY_COMMIT_FAILED_STAGING_UNCONFIRMED;
    }
    return commit_verified_staging(
        repository, staging_key, resolved_title, title_length,
        length, digest, media, item_id);
}

size_t wallpaper_repository_custom_count(
    const wallpaper_repository_t *repository)
{
    return repository == NULL ? 0U : repository->manifest.item_count;
}

size_t wallpaper_repository_total_count(
    const wallpaper_repository_t *repository)
{
    size_t visible_builtins = 0U;
    for (size_t index = 0U;
         index < WALLPAPER_REPOSITORY_BUILTIN_COUNT; ++index) {
        if (repository == NULL ||
            (repository->hidden_builtin_mask &
             (UINT32_C(1) << index)) == 0U) {
            visible_builtins++;
        }
    }
    return visible_builtins + wallpaper_repository_custom_count(repository);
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
    size_t visible_builtins = 0U;
    for (size_t builtin = 0U;
         builtin < WALLPAPER_REPOSITORY_BUILTIN_COUNT; ++builtin) {
        if (repository != NULL &&
            (repository->hidden_builtin_mask &
             (UINT32_C(1) << builtin)) != 0U) {
            continue;
        }
        if (visible_builtins == index) {
            return &k_builtins[builtin];
        }
        visible_builtins++;
    }
    return wallpaper_repository_custom_at(
        repository, index - visible_builtins);
}

uint32_t wallpaper_repository_catalog_revision(
    const wallpaper_repository_t *repository)
{
    return repository == NULL ? 0U : repository->catalog_revision;
}

size_t wallpaper_repository_catalog_count(
    const wallpaper_repository_t *repository)
{
    if (repository == NULL) {
        return 0U;
    }
    const size_t durable_count =
        wallpaper_repository_total_count(repository);
    size_t visible_count = 0U;
    for (size_t index = 0U; index < durable_count; ++index) {
        const wallpaper_entry_t *entry =
            wallpaper_repository_at(repository, index);
        if (entry != NULL && entry->available) {
            ++visible_count;
        }
    }
    return visible_count;
}

const wallpaper_entry_t *wallpaper_repository_catalog_at(
    const wallpaper_repository_t *repository, size_t visible_index)
{
    if (repository == NULL) {
        return NULL;
    }
    const size_t durable_count =
        wallpaper_repository_total_count(repository);
    size_t visible = 0U;
    for (size_t index = 0U; index < durable_count; ++index) {
        const wallpaper_entry_t *entry =
            wallpaper_repository_at(repository, index);
        if (entry == NULL || !entry->available) {
            continue;
        }
        if (visible == visible_index) {
            return entry;
        }
        ++visible;
    }
    return NULL;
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

wallpaper_repository_delete_result_t wallpaper_repository_delete(
    wallpaper_repository_t *repository, uint32_t item_id)
{
    if (repository == NULL) {
        return WALLPAPER_REPOSITORY_DELETE_NOT_FOUND;
    }
    for (size_t index = 0U;
         index < WALLPAPER_REPOSITORY_BUILTIN_COUNT; ++index) {
        if (k_builtins[index].item_id != item_id) {
            continue;
        }
        const uint32_t bit = UINT32_C(1) << index;
        if ((repository->hidden_builtin_mask & bit) != 0U) {
            return WALLPAPER_REPOSITORY_DELETE_NOT_FOUND;
        }
        const uint32_t proposed =
            repository->hidden_builtin_mask | bit;
        if (!publish_hidden_builtins(repository, proposed)) {
            return WALLPAPER_REPOSITORY_DELETE_STORAGE_IO;
        }
        repository->hidden_builtin_mask = proposed;
        advance_catalog_revision(repository);
        return WALLPAPER_REPOSITORY_DELETE_OK;
    }

    size_t found = repository->manifest.item_count;
    for (size_t index = 0U;
         index < repository->manifest.item_count; ++index) {
        if (repository->manifest.items[index].item_id == item_id) {
            found = index;
            break;
        }
    }
    if (found == repository->manifest.item_count) {
        return WALLPAPER_REPOSITORY_DELETE_NOT_FOUND;
    }
    if (repository->manifest.generation == UINT64_MAX) {
        return WALLPAPER_REPOSITORY_DELETE_STORAGE_IO;
    }

    wallpaper_manifest_t proposed = repository->manifest;
    memmove(
        &proposed.items[found], &proposed.items[found + 1U],
        (proposed.item_count - found - 1U) *
            sizeof(proposed.items[0]));
    proposed.item_count--;
    memset(
        &proposed.items[proposed.item_count], 0,
        sizeof(proposed.items[0]));
    proposed.generation++;
    if (!publish_manifest(repository, &proposed)) {
        return WALLPAPER_REPOSITORY_DELETE_STORAGE_IO;
    }

    repository->manifest = proposed;
    publish_committed_entries(repository, 0U);
    advance_catalog_revision(repository);
    repository->cleanup_pending = !cleanup_namespace(
        repository, &repository->manifest, NULL, NULL);
    return WALLPAPER_REPOSITORY_DELETE_OK;
}

bool wallpaper_repository_factory_reset(wallpaper_repository_t *repository)
{
    if (repository == NULL) {
        return false;
    }
    clear_reservation(repository);
    if (!cleanup_namespace(repository, NULL, NULL, NULL)) {
        return false;
    }
    if (!repository->kv.erase(
            repository->kv.ctx, k_manifest_keys[0]) ||
        !repository->kv.erase(
            repository->kv.ctx, k_manifest_keys[1]) ||
        !repository->kv.erase(
            repository->kv.ctx, k_hidden_builtins_key) ||
        !repository->kv.commit(repository->kv.ctx)) {
        discard_pending(repository);
        return false;
    }
    wallpaper_manifest_initialize(&repository->manifest);
    repository->item_id_exhausted = false;
    repository->cleanup_pending = false;
    repository->hidden_builtin_mask = 0U;
    repository->active_manifest_slot = 0U;
    memset(repository->custom, 0, sizeof(repository->custom));
    advance_catalog_revision(repository);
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
