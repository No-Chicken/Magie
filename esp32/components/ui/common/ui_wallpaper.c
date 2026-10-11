#include <string.h>

#include "ui_wallpaper.h"

#include "asset_store.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "gif_player.h"

static const char *TAG = "ui_wallpaper";

/* 缓存里的一张 = 一块 PSRAM 里的 RGB565 + 一个描述它的 lv_image_dsc_t。
   dsc 的 data 指向 buf，所以两者必须一起活、一起释放。 */
typedef struct {
    uint8_t        *buf;
    lv_image_dsc_t  dsc;
    uint16_t        idx;    /*!< 这一格装的是第几张（buf != NULL 时有效） */
} entry_t;

static entry_t  s_cache[UI_WALLPAPER_CACHE];
static uint16_t s_count;    /*!< 目录里有几张，和缓存里有几张无关 */

/* 解一张：借 gif_player 走「打开 bank + 解第一帧」这条路，而不是自己调 zlib。
   静态图在格式上就是 frames = 1 的 bank（见 tools/internal/eegf.py 的 bank_from_image），
   共用同一条解码路径意味着以后改了压缩格式，壁纸和 GIF 会一起跟上，不会有一边
   忘了改。

   代价是解完要把帧缓冲搬出来：gif_player_close() 会把它释放掉，而缓存要留着。
   一次 424 KiB 的 memcpy 约 1 ms 量级，相对 50 ms 的解码可以忽略；换成让 player
   交出缓冲所有权会把「谁负责 free」变成两条路，不值得。 */
static bool load_one(const asset_slot_t *slot, entry_t *out)
{
    gif_player_t p;
    esp_err_t err = gif_player_open(&p, slot->offset);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "%s: open failed (%s)", slot->name, esp_err_to_name(err));
        return false;
    }

    /* 一帧的静态图。多帧的东西不该被打成 ASSET_KIND_IMAGE，但表是别人写的
       （手机），所以这里当数据校验而不是断言。 */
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

static entry_t *cache_find(uint16_t idx)
{
    for (uint16_t i = 0; i < UI_WALLPAPER_CACHE; i++) {
        if (s_cache[i].buf && s_cache[i].idx == idx) {
            return &s_cache[i];
        }
    }
    return NULL;
}

/*
 * 挑一格给 idx 用。空格优先；满了就挤掉「环形距离 idx 最远」的那一格。
 *
 * 用环形距离而不是简单的 |a - b|：轮播是首尾相接的，从最后一张往右划回到第 0 张
 * 时，编号差最大的那一格恰好是马上要用的邻居。按线性距离挤会把它扔掉，于是每次
 * 绕圈都多一次解码。
 *
 * 「最远」这个标准同时也保证了正在被 lv_image 绑着的那两张不会被挤掉：A/B 绑的
 * 是当前和相邻，它们的距离是 0 和 1，而缓存有 3 格 —— 被挤的那一格距离至少是 1
 * 且是三者中最大，只会是没人绑的那张。
 */
static uint16_t ring_dist(uint16_t a, uint16_t b)
{
    uint16_t d = (a > b) ? (uint16_t)(a - b) : (uint16_t)(b - a);
    uint16_t wrapped = (uint16_t)(s_count - d);
    return d < wrapped ? d : wrapped;
}

static entry_t *cache_slot_for(uint16_t idx)
{
    entry_t *victim = NULL;
    uint16_t worst = 0;
    for (uint16_t i = 0; i < UI_WALLPAPER_CACHE; i++) {
        if (!s_cache[i].buf) {
            return &s_cache[i];
        }
        uint16_t d = ring_dist(s_cache[i].idx, idx);
        if (d >= worst) {
            worst = d;
            victim = &s_cache[i];
        }
    }
    heap_caps_free(victim->buf);
    memset(victim, 0, sizeof(*victim));
    return victim;
}

/* 缓存未命中时的公共路径。解不出来返回 NULL 且不占格子。 */
static entry_t *cache_fill(uint16_t idx)
{
    const asset_slot_t *slot =
        asset_store_nth_of_kind(asset_store_get(), ASSET_KIND_IMAGE, idx);
    if (!slot) {
        return NULL;
    }
    entry_t *e = cache_slot_for(idx);
    if (!load_one(slot, e)) {
        memset(e, 0, sizeof(*e));
        return NULL;
    }
    e->idx = idx;
    return e;
}

uint16_t ui_wallpaper_load(void)
{
    /* 只数目录，不解码 —— 首页每次重建都会调这里，而解码是 at() 的事。 */
    s_count = asset_store_count_of_kind(asset_store_get(), ASSET_KIND_IMAGE);
    if (s_count == 0) {
        ESP_LOGI(TAG, "no stills in storage");
    }
    return s_count;
}

void ui_wallpaper_unload(void)
{
    for (uint16_t i = 0; i < UI_WALLPAPER_CACHE; i++) {
        if (s_cache[i].buf) {
            heap_caps_free(s_cache[i].buf);
        }
    }
    memset(s_cache, 0, sizeof(s_cache));
    s_count = 0;
}

uint16_t ui_wallpaper_invalidate(void)
{
    /* 缓存必须整个丢掉而不是只丢变化的那张：缓存按「第 n 张图片」索引，而删掉
       中间一张会让它后面所有的编号往前挪一位，于是每一格装的都可能是别人的内容。 */
    ui_wallpaper_unload();
    return ui_wallpaper_load();
}

uint16_t ui_wallpaper_count(void)
{
    return s_count;
}

const lv_image_dsc_t *ui_wallpaper_at(uint16_t idx)
{
    if (idx >= s_count) {
        return NULL;
    }
    entry_t *e = cache_find(idx);
    if (!e) {
        e = cache_fill(idx);
    }
    return e ? &e->dsc : NULL;
}

void ui_wallpaper_prefetch(uint16_t idx)
{
    if (idx >= s_count || cache_find(idx)) {
        return;
    }
    cache_fill(idx);
}
