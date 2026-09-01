#include <string.h>

#include "ui_wallpaper.h"

#include "asset_store.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "gif_player.h"

static const char *TAG = "ui_wallpaper";

/* 每张壁纸 = 一块 PSRAM 里的 RGB565 + 一个描述它的 lv_image_dsc_t。
   dsc 的 data 指向 buf，所以两者必须一起活、一起释放。 */
typedef struct {
    uint8_t        *buf;
    lv_image_dsc_t  dsc;
} wallpaper_t;

static wallpaper_t s_wp[UI_WALLPAPER_MAX];
static uint16_t    s_count;

/* 解一张：借 gif_player 走「打开 bank + 解第一帧」这条路，而不是自己调 zlib。
   静态图在格式上就是 frames = 1 的 bank（见 tools/eegf.py 的 bank_from_image），
   共用同一条解码路径意味着以后改了压缩格式，壁纸和 GIF 会一起跟上，不会有一边
   忘了改。

   代价是解完要把帧缓冲搬出来：gif_player_close() 会把它释放掉，而壁纸要常驻。
   一次 424 KiB 的 memcpy 在开机路径上约 1 ms 量级，可以接受；换成让 player
   交出缓冲所有权会把「谁负责 free」变成两条路，不值得。 */
static bool load_one(const asset_slot_t *slot, wallpaper_t *out)
{
    gif_player_t p;
    esp_err_t err = gif_player_open(&p, slot->offset);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "%s: open failed (%s)", slot->name, esp_err_to_name(err));
        return false;
    }

    /* 一帧的静态图。多帧的东西不该被打成 ASSET_KIND_IMAGE，但表是别人写的
       （将来是手机），所以这里当数据校验而不是断言。 */
    if (gif_player_frame_count(&p) != 1) {
        ESP_LOGW(TAG, "%s: %u frames, not a still", slot->name,
                 gif_player_frame_count(&p));
        gif_player_close(&p);
        return false;
    }

    err = gif_player_decode_next(&p, NULL);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "%s: decode failed (%s)", slot->name, esp_err_to_name(err));
        gif_player_close(&p);
        return false;
    }

    uint16_t w = gif_player_width(&p);
    uint16_t h = gif_player_height(&p);
    uint32_t bytes = p.bank.frame_bytes;

    out->buf = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM);
    if (!out->buf) {
        ESP_LOGW(TAG, "%s: no PSRAM for %u KiB", slot->name,
                 (unsigned)(bytes / 1024));
        gif_player_close(&p);
        return false;
    }
    memcpy(out->buf, gif_player_frame_buf(&p), bytes);
    gif_player_close(&p);

    out->dsc = (lv_image_dsc_t){
        .header = {
            .magic  = LV_IMAGE_HEADER_MAGIC,
            .cf     = LV_COLOR_FORMAT_RGB565,
            .w      = w,
            .h      = h,
            .stride = (uint32_t)w * 2,
        },
        .data_size = bytes,
        .data      = out->buf,
    };
    return true;
}

uint16_t ui_wallpaper_load(void)
{
    /* 已经在内存里就直接用。首页每次重建都会调这里，而重解一遍要约 150 ms
       且结果完全一样 —— 那就是每次从 GIF 页返回都卡一下。 */
    if (s_count) {
        return s_count;
    }

    const asset_store_t *store = asset_store_get();
    uint16_t avail = asset_store_count_of_kind(store, ASSET_KIND_IMAGE);
    if (avail == 0) {
        ESP_LOGI(TAG, "no stills in storage");
        return 0;
    }
    if (avail > UI_WALLPAPER_MAX) {
        ESP_LOGW(TAG, "%u stills, using the first %u", avail, UI_WALLPAPER_MAX);
        avail = UI_WALLPAPER_MAX;
    }

    for (uint16_t i = 0; i < avail; i++) {
        const asset_slot_t *slot =
            asset_store_nth_of_kind(store, ASSET_KIND_IMAGE, i);
        /* 一张解不出来就跳过，不整批放弃：三张里坏一张的时候，剩下两张仍然
           能轮播，比整个页面退化成纯色底好。 */
        if (load_one(slot, &s_wp[s_count])) {
            s_count++;
        }
    }

    ESP_LOGI(TAG, "%u/%u wallpapers resident (%u KiB)", s_count, avail,
             (unsigned)(s_count ? s_wp[0].dsc.data_size * s_count / 1024 : 0));
    return s_count;
}

void ui_wallpaper_unload(void)
{
    for (uint16_t i = 0; i < s_count; i++) {
        heap_caps_free(s_wp[i].buf);
    }
    memset(s_wp, 0, sizeof(s_wp));
    s_count = 0;
}

uint16_t ui_wallpaper_count(void)
{
    return s_count;
}

const lv_image_dsc_t *ui_wallpaper_at(uint16_t idx)
{
    return idx < s_count ? &s_wp[idx].dsc : NULL;
}
