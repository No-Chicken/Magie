#include "eebadge/storage.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef _WIN32
#include <io.h>
#endif
#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#endif

_Static_assert(
    EEBADGE_STORAGE_PUBLISH_COPY_CHUNK_BYTES <= 512U,
    "immutable blob copy chunk exceeds the storage adapter stack budget");

static bool bounded_length(
    const char *text, size_t maximum, size_t *length)
{
    if (text == NULL) {
        return false;
    }
    for (size_t index = 0U; index <= maximum; ++index) {
        if (text[index] == '\0') {
            if (length != NULL) {
                *length = index;
            }
            return true;
        }
    }
    return false;
}

bool eebadge_storage_key_is_valid(const char *key)
{
    size_t length = 0U;
    if (!bounded_length(key, EEBADGE_STORAGE_KEY_MAX_BYTES, &length) ||
        length == 0U || (length == 1U && key[0] == '.') ||
        (length >= 2U && isalpha((unsigned char)key[0]) &&
         key[1] == ':')) {
        return false;
    }
    for (size_t index = 0U; index < length; ++index) {
        const unsigned char byte = (unsigned char)key[index];
        if (byte == '/' || byte == '\\' || byte < 0x20U || byte == 0x7fU ||
            (byte == '.' && index + 1U < length && key[index + 1U] == '.')) {
            return false;
        }
    }
    return true;
}

bool eebadge_blob_open_staging(
    const eebadge_blob_store_t *store, const char *key, uint32_t size)
{
    return store != NULL && store->open_staging != NULL &&
           eebadge_storage_key_is_valid(key) &&
           store->open_staging(store->ctx, key, size);
}

bool eebadge_blob_append(
    const eebadge_blob_store_t *store, const char *key, uint32_t offset,
    const uint8_t *bytes, size_t length)
{
    return store != NULL && store->append != NULL &&
           eebadge_storage_key_is_valid(key) &&
           (bytes != NULL || length == 0U) &&
           store->append(store->ctx, key, offset, bytes, length);
}

bool eebadge_blob_read(
    const eebadge_blob_store_t *store, const char *key, uint32_t offset,
    uint8_t *bytes, size_t length)
{
    return store != NULL && store->read != NULL &&
           eebadge_storage_key_is_valid(key) &&
           (bytes != NULL || length == 0U) &&
           store->read(store->ctx, key, offset, bytes, length);
}

bool eebadge_blob_read_sequential(
    const eebadge_blob_store_t *store,
    const char *key, uint32_t offset, size_t length,
    uint8_t *buffer, size_t buffer_capacity,
    eebadge_blob_chunk_consumer_t consumer, void *consumer_ctx)
{
    return store != NULL && store->read_sequential != NULL &&
           eebadge_storage_key_is_valid(key) &&
           length > 0U && buffer != NULL && buffer_capacity > 0U &&
           consumer != NULL &&
           store->read_sequential(
               store->ctx, key, offset, length,
               buffer, buffer_capacity, consumer, consumer_ctx);
}

bool eebadge_blob_sync(
    const eebadge_blob_store_t *store, const char *key)
{
    return store != NULL && store->sync != NULL &&
           eebadge_storage_key_is_valid(key) &&
           store->sync(store->ctx, key);
}

bool eebadge_blob_rename(
    const eebadge_blob_store_t *store, const char *from, const char *to)
{
    return store != NULL && store->rename != NULL &&
           eebadge_storage_key_is_valid(from) &&
           eebadge_storage_key_is_valid(to) &&
           store->rename(store->ctx, from, to);
}

bool eebadge_blob_adopt(
    const eebadge_blob_store_t *store, const char *from, const char *to)
{
    return store != NULL && store->adopt != NULL &&
           eebadge_storage_key_is_valid(from) &&
           eebadge_storage_key_is_valid(to) &&
           store->adopt(store->ctx, from, to);
}

bool eebadge_blob_remove(
    const eebadge_blob_store_t *store, const char *key)
{
    return store != NULL && store->remove != NULL &&
           eebadge_storage_key_is_valid(key) &&
           store->remove(store->ctx, key);
}

bool eebadge_blob_list(
    const eebadge_blob_store_t *store,
    eebadge_blob_visitor_t visitor, void *visitor_ctx)
{
    return store != NULL && store->list != NULL && visitor != NULL &&
           store->list(store->ctx, visitor, visitor_ctx);
}

bool eebadge_blob_store_directory_matches(
    const eebadge_blob_store_t *store, const char *directory)
{
    size_t store_length = 0U;
    size_t requested_length = 0U;
    return store != NULL &&
           bounded_length(store->directory, 127U, &store_length) &&
           bounded_length(directory, 127U, &requested_length) &&
           store_length == requested_length &&
           memcmp(store->directory, directory, store_length) == 0;
}

static bool make_path(
    const eebadge_directory_context_t *context, const char *key,
    char *path, size_t capacity)
{
    const int written = snprintf(
        path, capacity, "%s/%s", context->base_path, key);
    return written > 0 && (size_t)written < capacity;
}

static int default_sync_close(void *file)
{
    return fclose((FILE *)file);
}

static int default_publish_read(
    void *ctx, int descriptor, void *bytes, unsigned length)
{
    (void)ctx;
#ifdef _WIN32
    return _read(descriptor, bytes, length);
#else
    return (int)read(descriptor, bytes, length);
#endif
}

static int default_publish_write(
    void *ctx, int descriptor, const void *bytes, unsigned length)
{
    (void)ctx;
#ifdef _WIN32
    return _write(descriptor, bytes, length);
#else
    return (int)write(descriptor, bytes, length);
#endif
}

static int default_publish_sync(void *ctx, int descriptor)
{
    (void)ctx;
#ifdef _WIN32
    return _commit(descriptor);
#else
    return fsync(descriptor);
#endif
}

static int default_publish_close(void *ctx, int descriptor)
{
    (void)ctx;
#ifdef _WIN32
    return _close(descriptor);
#else
    return close(descriptor);
#endif
}

static int default_publish_remove(void *ctx, const char *path)
{
    (void)ctx;
    return unlink(path);
}

static eebadge_directory_publish_ops_t default_publish_ops(void)
{
    return (eebadge_directory_publish_ops_t){
        .read = default_publish_read,
        .write = default_publish_write,
        .sync = default_publish_sync,
        .close = default_publish_close,
        .remove = default_publish_remove,
        .ctx = NULL,
    };
}

static bool directory_open(void *ctx, const char *key, uint32_t size)
{
    (void)size;
    if (!eebadge_storage_key_is_valid(key)) {
        return false;
    }
    eebadge_directory_context_t *context = ctx;
    char path[256];
    if (!make_path(context, key, path, sizeof(path))) {
        return false;
    }
    context->filesystem_calls++;
    FILE *file = fopen(path, "wb");
    if (file == NULL) {
        return false;
    }
    context->filesystem_calls++;
    const bool ok = fclose(file) == 0;
    return ok;
}

static bool directory_append(
    void *ctx, const char *key, uint32_t offset,
    const uint8_t *bytes, size_t length)
{
    if (!eebadge_storage_key_is_valid(key) ||
        (bytes == NULL && length != 0U)) {
        return false;
    }
    eebadge_directory_context_t *context = ctx;
    char path[256];
    if (!make_path(context, key, path, sizeof(path))) {
        return false;
    }
    context->filesystem_calls++;
    FILE *file = fopen(path, "r+b");
    if (file == NULL) {
        return false;
    }
    context->filesystem_calls++;
    if (fseek(file, (long)offset, SEEK_SET) != 0) {
        context->filesystem_calls++;
        fclose(file);
        return false;
    }
    context->filesystem_calls++;
    const bool written = fwrite(bytes, 1U, length, file) == length;
    context->filesystem_calls++;
    const bool closed = fclose(file) == 0;
    return written && closed;
}

static bool directory_read(
    void *ctx, const char *key, uint32_t offset,
    uint8_t *bytes, size_t length)
{
    if (!eebadge_storage_key_is_valid(key) ||
        (bytes == NULL && length != 0U)) {
        return false;
    }
    eebadge_directory_context_t *context = ctx;
    char path[256];
    if (!make_path(context, key, path, sizeof(path))) {
        return false;
    }
    context->filesystem_calls++;
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return false;
    }
    context->filesystem_calls++;
    if (fseek(file, (long)offset, SEEK_SET) != 0) {
        context->filesystem_calls++;
        fclose(file);
        return false;
    }
    context->filesystem_calls++;
    const bool read = fread(bytes, 1U, length, file) == length;
    context->filesystem_calls++;
    fclose(file);
    return read;
}

#define EEBADGE_STORAGE_SEQUENTIAL_COOPERATE_BYTES (64U * 1024U)

static bool directory_read_sequential(
    void *ctx, const char *key, uint32_t offset, size_t length,
    uint8_t *buffer, size_t buffer_capacity,
    eebadge_blob_chunk_consumer_t consumer, void *consumer_ctx)
{
    if (!eebadge_storage_key_is_valid(key) || length == 0U ||
        buffer == NULL || buffer_capacity == 0U || consumer == NULL) {
        return false;
    }
    eebadge_directory_context_t *context = ctx;
    char path[256];
    if (!make_path(context, key, path, sizeof(path))) {
        return false;
    }
    context->filesystem_calls++;
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return false;
    }
    bool ok = true;
    if (offset != 0U) {
        context->filesystem_calls++;
        ok = fseek(file, (long)offset, SEEK_SET) == 0;
    }
    size_t remaining = length;
#ifdef ESP_PLATFORM
    size_t bytes_since_cooperate = 0U;
#endif
    while (ok && remaining > 0U) {
        const size_t count =
            remaining < buffer_capacity ? remaining : buffer_capacity;
        context->filesystem_calls++;
        if (fread(buffer, 1U, count, file) != count ||
            !consumer(consumer_ctx, buffer, count)) {
            ok = false;
            break;
        }
        remaining -= count;
#ifdef ESP_PLATFORM
        bytes_since_cooperate += count;
        if (remaining > 0U &&
            bytes_since_cooperate >=
                EEBADGE_STORAGE_SEQUENTIAL_COOPERATE_BYTES) {
            vTaskDelay((TickType_t)1U);
            bytes_since_cooperate = 0U;
        }
#endif
    }
    context->filesystem_calls++;
    return fclose(file) == 0 && ok && remaining == 0U;
}

static bool directory_sync(void *ctx, const char *key)
{
    if (!eebadge_storage_key_is_valid(key)) {
        return false;
    }
    eebadge_directory_context_t *context = ctx;
    char path[256];
    if (!make_path(context, key, path, sizeof(path))) {
        return false;
    }
    context->filesystem_calls++;
    FILE *file = fopen(path, "r+b");
    if (file == NULL) {
        return false;
    }
    context->filesystem_calls++;
    const bool flushed = fflush(file) == 0;
    context->filesystem_calls++;
    const bool synced = flushed &&
#ifdef _WIN32
        _commit(_fileno(file)) == 0;
#else
        fsync(fileno(file)) == 0;
#endif
    context->filesystem_calls++;
    const bool closed = context->sync_close(file) == 0;
    return synced && closed;
}

bool eebadge_directory_blob_stream_open(
    eebadge_directory_blob_stream_t *stream,
    eebadge_directory_context_t *context,
    const char *key, uint32_t expected_size)
{
    if (stream == NULL || context == NULL || stream->file != NULL ||
        !eebadge_storage_key_is_valid(key) || expected_size == 0U) {
        return false;
    }
    char path[256];
    if (!make_path(context, key, path, sizeof(path))) {
        return false;
    }
    context->filesystem_calls++;
    FILE *file = fopen(path, "wb+");
    if (file == NULL) {
        return false;
    }
    stream->directory = context;
    stream->file = file;
    stream->expected_size = expected_size;
    stream->next_offset = 0U;
    stream->synced = false;
    return true;
}

bool eebadge_directory_blob_stream_append(
    eebadge_directory_blob_stream_t *stream, uint32_t offset,
    const uint8_t *bytes, size_t length)
{
    if (stream == NULL || stream->directory == NULL ||
        stream->file == NULL || bytes == NULL || length == 0U ||
        offset != stream->next_offset ||
        length > (size_t)(stream->expected_size - stream->next_offset)) {
        return false;
    }
    stream->directory->filesystem_calls++;
    if (fwrite(bytes, 1U, length, (FILE *)stream->file) != length) {
        return false;
    }
    stream->next_offset += (uint32_t)length;
    stream->synced = false;
    return true;
}

bool eebadge_directory_blob_stream_sync(
    eebadge_directory_blob_stream_t *stream)
{
    if (stream == NULL || stream->directory == NULL ||
        stream->file == NULL ||
        stream->next_offset != stream->expected_size) {
        return false;
    }
    FILE *file = (FILE *)stream->file;
    stream->directory->filesystem_calls++;
    const bool flushed = fflush(file) == 0;
    stream->directory->filesystem_calls++;
    const bool synced = flushed &&
#ifdef _WIN32
        _commit(_fileno(file)) == 0;
#else
        fsync(fileno(file)) == 0;
#endif
    stream->synced = synced;
    return synced;
}

bool eebadge_directory_blob_stream_read(
    eebadge_directory_blob_stream_t *stream, uint32_t offset,
    uint8_t *bytes, size_t length)
{
    if (stream == NULL || stream->directory == NULL ||
        stream->file == NULL || !stream->synced || bytes == NULL ||
        length == 0U || offset > stream->next_offset ||
        length > (size_t)(stream->next_offset - offset)) {
        return false;
    }
    FILE *file = (FILE *)stream->file;
    stream->directory->filesystem_calls++;
    if (fseek(file, (long)offset, SEEK_SET) != 0) {
        return false;
    }
    stream->directory->filesystem_calls++;
    return fread(bytes, 1U, length, file) == length;
}

bool eebadge_directory_blob_stream_close(
    eebadge_directory_blob_stream_t *stream)
{
    if (stream == NULL) {
        return false;
    }
    if (stream->file == NULL) {
        return true;
    }
    FILE *file = (FILE *)stream->file;
    eebadge_directory_context_t *directory = stream->directory;
    stream->directory = NULL;
    stream->file = NULL;
    stream->expected_size = 0U;
    stream->next_offset = 0U;
    stream->synced = false;
    if (directory != NULL) {
        directory->filesystem_calls++;
    }
    return fclose(file) == 0;
}

void eebadge_directory_context_set_sync_close(
    eebadge_directory_context_t *context,
    eebadge_directory_close_fn_t close_fn)
{
    if (context != NULL) {
        context->sync_close =
            close_fn == NULL ? default_sync_close : close_fn;
    }
}

void eebadge_directory_context_set_publish_ops(
    eebadge_directory_context_t *context,
    const eebadge_directory_publish_ops_t *ops)
{
    if (context == NULL) {
        return;
    }
    if (ops == NULL || ops->read == NULL || ops->write == NULL ||
        ops->sync == NULL || ops->close == NULL || ops->remove == NULL) {
        context->publish_ops = default_publish_ops();
        return;
    }
    context->publish_ops = *ops;
}

static bool directory_rename(void *ctx, const char *from, const char *to)
{
    if (!eebadge_storage_key_is_valid(from) ||
        !eebadge_storage_key_is_valid(to)) {
        return false;
    }
    eebadge_directory_context_t *context = ctx;
    char source[256];
    char target[256];
    if (!make_path(context, from, source, sizeof(source)) ||
        !make_path(context, to, target, sizeof(target))) {
        return false;
    }

    context->filesystem_calls++;
#ifdef _WIN32
    const int source_descriptor = _open(source, _O_RDONLY | _O_BINARY);
#else
    const int source_descriptor = open(source, O_RDONLY);
#endif
    if (source_descriptor < 0) {
        return false;
    }

    context->filesystem_calls++;
#ifdef _WIN32
    const int target_descriptor = _open(
        target, _O_CREAT | _O_EXCL | _O_WRONLY | _O_BINARY,
        _S_IREAD | _S_IWRITE);
#else
    const int target_descriptor = open(
        target, O_CREAT | O_EXCL | O_WRONLY, S_IRUSR | S_IWUSR);
#endif
    if (target_descriptor < 0) {
        context->filesystem_calls++;
        (void)context->publish_ops.close(
            context->publish_ops.ctx, source_descriptor);
        return false;
    }

    uint8_t buffer[EEBADGE_STORAGE_PUBLISH_COPY_CHUNK_BYTES];
    bool copied = true;
    for (;;) {
        context->filesystem_calls++;
        const int count = context->publish_ops.read(
            context->publish_ops.ctx, source_descriptor,
            buffer, (unsigned)sizeof(buffer));
        if (count < 0) {
            copied = false;
            break;
        }
        if (count == 0) {
            break;
        }
        int offset = 0;
        while (offset < count) {
            context->filesystem_calls++;
            const int written = context->publish_ops.write(
                context->publish_ops.ctx, target_descriptor,
                &buffer[offset], (unsigned)(count - offset));
            if (written <= 0) {
                copied = false;
                break;
            }
            offset += written;
        }
        if (!copied) {
            break;
        }
    }

    bool durable = false;
    if (copied) {
        context->filesystem_calls++;
        durable = context->publish_ops.sync(
            context->publish_ops.ctx, target_descriptor) == 0;
    }
    context->filesystem_calls++;
    const bool target_closed = context->publish_ops.close(
        context->publish_ops.ctx, target_descriptor) == 0;
    context->filesystem_calls++;
    const bool source_closed = context->publish_ops.close(
        context->publish_ops.ctx, source_descriptor) == 0;

    if (!copied || !durable || !target_closed || !source_closed) {
        context->filesystem_calls++;
        (void)context->publish_ops.remove(
            context->publish_ops.ctx, target);
        return false;
    }

    context->filesystem_calls++;
    return context->publish_ops.remove(
        context->publish_ops.ctx, source) == 0;
}

static bool directory_adopt(void *ctx, const char *from, const char *to)
{
    if (!eebadge_storage_key_is_valid(from) ||
        !eebadge_storage_key_is_valid(to)) {
        return false;
    }
    eebadge_directory_context_t *context = ctx;
    char source[256];
    char target[256];
    if (!make_path(context, from, source, sizeof(source)) ||
        !make_path(context, to, target, sizeof(target))) {
        return false;
    }
    struct stat target_status;
    context->filesystem_calls++;
    if (stat(target, &target_status) == 0 || errno != ENOENT) {
        return false;
    }
    context->filesystem_calls++;
    return rename(source, target) == 0;
}

static bool directory_remove(void *ctx, const char *key)
{
    if (!eebadge_storage_key_is_valid(key)) {
        return false;
    }
    eebadge_directory_context_t *context = ctx;
    char path[256];
    if (!make_path(context, key, path, sizeof(path))) {
        return false;
    }
    context->filesystem_calls++;
    if (unlink(path) == 0) {
        return true;
    }
    const int error = errno;
    return error == ENOENT;
}

static bool directory_list(
    void *ctx, eebadge_blob_visitor_t visitor, void *visitor_ctx)
{
    if (visitor == NULL) {
        return false;
    }
    eebadge_directory_context_t *context = ctx;
    context->filesystem_calls++;
    DIR *directory = opendir(context->base_path);
    if (directory == NULL) {
        return false;
    }
    bool ok = true;
    for (;;) {
        errno = 0;
        context->filesystem_calls++;
        struct dirent *entry = readdir(directory);
        if (entry == NULL) {
            if (errno != 0) {
                ok = false;
            }
            break;
        }
        if (strcmp(entry->d_name, ".") == 0 ||
            strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        if (!eebadge_storage_key_is_valid(entry->d_name)) {
            ok = false;
            break;
        }
        char path[256];
        struct stat status;
        if (!make_path(context, entry->d_name, path, sizeof(path))) {
            ok = false;
            break;
        }
        context->filesystem_calls++;
        if (stat(path, &status) != 0 || status.st_size < 0 ||
            (uint64_t)status.st_size > UINT32_MAX) {
            ok = false;
            break;
        }
        if (!visitor(visitor_ctx, entry->d_name, (uint32_t)status.st_size)) {
            ok = false;
            break;
        }
    }
    context->filesystem_calls++;
    if (closedir(directory) != 0) {
        ok = false;
    }
    return ok;
}

bool eebadge_directory_context_init(
    eebadge_directory_context_t *context, const char *base_path)
{
    size_t length = 0U;
    if (context == NULL ||
        !bounded_length(base_path, sizeof(context->base_path) - 1U, &length) ||
        length == 0U) {
        return false;
    }
    memset(context, 0, sizeof(*context));
    memcpy(context->base_path, base_path, length + 1U);
    context->sync_close = default_sync_close;
    context->publish_ops = default_publish_ops();
    return true;
}

eebadge_blob_store_t eebadge_directory_blob_store(
    eebadge_directory_context_t *context)
{
    return (eebadge_blob_store_t){
        .open_staging = directory_open,
        .append = directory_append,
        .read = directory_read,
        .read_sequential = directory_read_sequential,
        .sync = directory_sync,
        .rename = directory_rename,
        .adopt = directory_adopt,
        .remove = directory_remove,
        .list = directory_list,
        .directory = context == NULL ? NULL : context->base_path,
        .ctx = context,
    };
}

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_partition.h"
#include "esp_spiffs.h"

#define EEBADGE_SPIFFS_ERASE_SCAN_CHUNK_BYTES 4096U
#define EEBADGE_SPIFFS_ERASE_SCAN_DELAY_BYTES (64U * 1024U)

_Static_assert(
    EEBADGE_SPIFFS_ERASE_SCAN_DELAY_BYTES %
            EEBADGE_SPIFFS_ERASE_SCAN_CHUNK_BYTES ==
        0U,
    "SPIFFS erase scan delay budget must contain complete read chunks");

static bool spiffs_partition_is_fully_erased(const char *partition_label)
{
    const esp_partition_t *partition = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA,
        ESP_PARTITION_SUBTYPE_DATA_SPIFFS,
        partition_label);
    if (partition == NULL || partition->size == 0U) {
        return false;
    }

    uint8_t *buffer = heap_caps_malloc(
        EEBADGE_SPIFFS_ERASE_SCAN_CHUNK_BYTES, MALLOC_CAP_8BIT);
    if (buffer == NULL) {
        return false;
    }

    bool fully_erased = false;
    size_t offset = 0U;
    size_t bytes_since_delay = 0U;
    const size_t partition_size = (size_t)partition->size;
    while (offset < partition_size) {
        const size_t remaining = partition_size - offset;
        const size_t count =
            remaining < EEBADGE_SPIFFS_ERASE_SCAN_CHUNK_BYTES
                ? remaining
                : EEBADGE_SPIFFS_ERASE_SCAN_CHUNK_BYTES;
        if (esp_partition_read(partition, offset, buffer, count) != ESP_OK) {
            goto cleanup;
        }
        for (size_t index = 0U; index < count; ++index) {
            if (buffer[index] != 0xffU) {
                goto cleanup;
            }
        }
        offset += count;
        bytes_since_delay += count;
        if (offset < partition_size &&
            bytes_since_delay >= EEBADGE_SPIFFS_ERASE_SCAN_DELAY_BYTES) {
            vTaskDelay((TickType_t)1U);
            bytes_since_delay = 0U;
        }
    }
    fully_erased = true;

cleanup:
    heap_caps_free(buffer);
    return fully_erased;
}

bool eebadge_spiffs_mount(
    eebadge_spiffs_context_t *context, const char *base_path,
    const char *partition_label)
{
    if (context == NULL ||
        !eebadge_directory_context_init(&context->directory, base_path)) {
        return false;
    }
    const char *selected_partition =
        partition_label == NULL || partition_label[0] == '\0'
            ? NULL
            : partition_label;
    esp_vfs_spiffs_conf_t config = {
        .base_path = context->directory.base_path,
        .partition_label = selected_partition,
        .max_files = 8,
        .format_if_mount_failed = false,
    };
    if (esp_vfs_spiffs_register(&config) == ESP_OK) {
        return true;
    }
    if (!spiffs_partition_is_fully_erased(selected_partition)) {
        return false;
    }
    config.format_if_mount_failed = true;
    return esp_vfs_spiffs_register(&config) == ESP_OK;
}

eebadge_blob_store_t eebadge_spiffs_blob_store(
    eebadge_spiffs_context_t *context)
{
    return eebadge_directory_blob_store(
        context == NULL ? NULL : &context->directory);
}
#endif
