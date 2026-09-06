#include "bsp_wallpaper_image.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "eebadge/storage.h"

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#else
extern const char *bsp_wallpaper_host_directory(void);
extern void *bsp_wallpaper_host_alloc(size_t bytes);
extern void bsp_wallpaper_host_free(void *pixels);
#endif

#define BSP_WALLPAPER_DIRECTORY "/wallpapers"

typedef struct {
    const char *key;
    uint32_t reported_size;
    bool found;
} wallpaper_blob_lookup_t;

static bool canonical_blob_key(const char *blob_key)
{
    static const char prefix[] = "wp_";
    static const char suffix[] = ".bin";
    size_t length = 0U;
    if (blob_key == NULL) {
        return false;
    }
    while (length < BSP_WALLPAPER_BLOB_KEY_BYTES &&
           blob_key[length] != '\0') {
        ++length;
    }
    if (length != 15U ||
        memcmp(blob_key, prefix, sizeof(prefix) - 1U) != 0 ||
        memcmp(
            &blob_key[length - (sizeof(suffix) - 1U)],
            suffix, sizeof(suffix) - 1U) != 0) {
        return false;
    }
    bool nonzero = false;
    for (size_t index = sizeof(prefix) - 1U;
         index < length - (sizeof(suffix) - 1U); ++index) {
        if (blob_key[index] < '0' || blob_key[index] > '9') {
            return false;
        }
        nonzero = nonzero || blob_key[index] != '0';
    }
    return nonzero;
}

static bool find_blob(
    void *context, const char *key, uint32_t size)
{
    wallpaper_blob_lookup_t *lookup = context;
    if (strcmp(key, lookup->key) == 0) {
        lookup->reported_size = size;
        lookup->found = true;
    }
    return true;
}

static const char *wallpaper_directory(void)
{
#ifdef ESP_PLATFORM
    return BSP_WALLPAPER_DIRECTORY;
#else
    return bsp_wallpaper_host_directory();
#endif
}

static void *allocate_pixels(void)
{
#ifdef ESP_PLATFORM
    return heap_caps_malloc(
        BSP_WALLPAPER_RGB565_BYTES,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return bsp_wallpaper_host_alloc(
        BSP_WALLPAPER_RGB565_BYTES);
#endif
}

static void free_pixels(void *pixels)
{
#ifdef ESP_PLATFORM
    heap_caps_free(pixels);
#else
    bsp_wallpaper_host_free(pixels);
#endif
}

void bsp_wallpaper_image_init_rgb565_descriptor(
    lv_image_dsc_t *descriptor, const void *pixels)
{
    if (descriptor == NULL) {
        return;
    }
    memset(descriptor, 0, sizeof(*descriptor));
#ifdef ESP_PLATFORM
    *descriptor = (lv_image_dsc_t){
        .header = {
            .magic = LV_IMAGE_HEADER_MAGIC,
            .cf = LV_COLOR_FORMAT_RGB565,
            .flags = LV_IMAGE_FLAGS_USER1,
            .w = BSP_WALLPAPER_WIDTH,
            .h = BSP_WALLPAPER_HEIGHT,
            .stride = BSP_WALLPAPER_WIDTH * 2U,
        },
        .data_size = BSP_WALLPAPER_RGB565_BYTES,
        .data = pixels,
        .reserved = NULL,
    };
#else
    descriptor->reserved = 1U;
    descriptor->data = pixels;
    descriptor->data_size = BSP_WALLPAPER_RGB565_BYTES;
#endif
}

esp_err_t bsp_wallpaper_image_load_rgb565(
    const char *blob_key, bsp_wallpaper_image_t *image)
{
    if (image == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(image, 0, sizeof(*image));
    if (!canonical_blob_key(blob_key)) {
        return ESP_ERR_INVALID_ARG;
    }

    eebadge_directory_context_t directory;
    if (!eebadge_directory_context_init(
            &directory, wallpaper_directory())) {
        return ESP_FAIL;
    }
    const eebadge_blob_store_t blobs =
        eebadge_directory_blob_store(&directory);
    wallpaper_blob_lookup_t lookup = {.key = blob_key};
    if (!eebadge_blob_list(&blobs, find_blob, &lookup)) {
        return ESP_FAIL;
    }
    if (!lookup.found) {
        return ESP_ERR_NOT_FOUND;
    }
    const uint32_t reported_size = lookup.reported_size;
    if (reported_size != BSP_WALLPAPER_RGB565_BYTES) {
        return ESP_FAIL;
    }

    void *pixels = allocate_pixels();
    if (pixels == NULL) {
        return ESP_ERR_NO_MEM;
    }
    if (!eebadge_blob_read(
            &blobs, blob_key, 0U, pixels,
            BSP_WALLPAPER_RGB565_BYTES)) {
        free_pixels(pixels);
        return ESP_FAIL;
    }
    image->pixels = pixels;
    image->bytes = BSP_WALLPAPER_RGB565_BYTES;
    bsp_wallpaper_image_init_rgb565_descriptor(
        &image->descriptor, pixels);
    return ESP_OK;
}

void bsp_wallpaper_image_release(bsp_wallpaper_image_t *image)
{
    if (image == NULL) {
        return;
    }
    if (image->pixels != NULL) {
        free_pixels(image->pixels);
    }
    memset(image, 0, sizeof(*image));
}
