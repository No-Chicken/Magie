#include "wallpaper_asset_registry.h"

#include <stddef.h>
#include <string.h>

#include "ui_images.h"
#include "wallpaper_assets.h"

typedef struct {
    const char *asset_key;
    const lv_image_dsc_t *descriptor;
} wallpaper_asset_registry_entry_t;

static const wallpaper_asset_registry_entry_t k_registry[] = {
    {"builtin/eepaki", &wallpaper_asset_eepaki},
    {"builtin/home-1", &img_wallpaper_1},
    {"builtin/home-2", &img_wallpaper_2},
    {"builtin/home-3", &img_wallpaper_3},
};

const lv_image_dsc_t *wallpaper_asset_registry_find(
    const char *asset_key)
{
    if (asset_key == NULL) {
        return NULL;
    }
    for (size_t index = 0U;
         index < sizeof(k_registry) / sizeof(k_registry[0]); ++index) {
        if (strcmp(asset_key, k_registry[index].asset_key) == 0) {
            return k_registry[index].descriptor;
        }
    }
    return NULL;
}
