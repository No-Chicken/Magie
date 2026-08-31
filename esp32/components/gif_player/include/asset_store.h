/*
 * asset_store —— storage 分区里「有哪些素材」的目录。
 *
 * 在 gif_bank 之上薄薄一层：gif_bank 回答「offset 处那个 bank 长什么样」，
 * asset_store 回答「有几个 bank、各自在哪个 offset」。分成两层是因为这两个
 * 问题的生命周期不同 —— 目录在开机时读一次就够（16 个 slot 的表，共 1 KiB），
 * 而 bank 是进播放页才 mmap、退出就 munmap 的。
 *
 * ── 为什么需要目录 ──────────────────────────────────────────────────────────
 * 原来 storage 里只有一个 bank，固定在 offset 0，ui_page_gif.c 里一个
 * GIF_BANK_OFFSET 常量就够了。加壁纸之后不行了：三张静态图加动画是四个独立的
 * 素材，而它们的大小都不固定（zlib 压缩率随图变，实测 45~95 KiB），所以
 * 「第 n 个素材在哪」这个问题没法用乘法回答，必须有表。
 *
 * 表放在分区最前面而不是末尾：写入侧（串口烧录，将来是蓝牙）是顺序往前写的，
 * 表在前面才能做到「payload 全写完之后最后回头写 magic」—— 见下面的原子性一节。
 *
 * ── 格式（version 1）────────────────────────────────────────────────────────
 *
 *     offset  0   magic    "EEAS"
 *             4   version  u16 = 1
 *             6   count    u16   实际有几个 slot（<= ASSET_STORE_MAX_SLOTS）
 *             8   reserved u32   = 0，给将来的整体校验和留位置
 *            12   slot[0]        每个 slot 60 字节，见下
 *            72   slot[1]
 *                 ...
 *          (表整体补齐到 ASSET_STORE_HDR_SIZE = 1024)
 *          1024   第一个 bank 的字节（各 slot 的 bank 依次排布，各自 64 对齐）
 *
 *     slot（60 字节）：
 *         +0   offset  u32   bank 在分区内的绝对偏移（不是相对表尾）
 *         +4   length  u32   bank 总字节数
 *         +8   kind    u8    asset_kind_t
 *         +9   flags   u8    = 0
 *        +10   name    char[48]  UTF-8，末尾补 0；给日志和将来的选择 UI 看
 *        +58   pad     u16   = 0
 *
 * slot 里的 offset 是**分区内绝对偏移**而不是「相对表尾」：这样
 * gif_bank_open(slot->offset) 可以直接调，不需要谁记得再加 1024。表本身的大小
 * 因此变成了纯粹的内部细节，将来把表扩到 2 KiB 也不影响已经烧进去的 slot。
 *
 * ── 原子性：magic 必须最后写 ────────────────────────────────────────────────
 * gif_bank_open() 的注释里已经点明它挡不住「头完整、payload 残缺」的 bank ——
 * 残缺部分仍在分区范围内，长度校验看不出来。asset_store 是同一个问题的上一层：
 * 一个只写了两个 slot 的表，count 却写着 4，读第 3 个 slot 就是读垃圾。
 *
 * 唯一可靠的解法在写入侧，而不是读取侧加更多校验：**先写 payload，再写 slot 表
 * 的其余部分，最后 4 个字节写 magic**。任何时刻断电/断连留下的都是
 * 「magic 不对」＝「没有素材」，而不是「有素材但内容是垃圾」。
 * tools/pack_assets.py 和将来的蓝牙 sink 都必须遵守这个顺序。
 *
 * 「分区里没有目录」是正常状态，不是错误：出厂设备就是这样。
 * asset_store_open() 返回 ESP_ERR_NOT_FOUND，调用方画占位。
 */
#pragma once

#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ASSET_STORE_MAGIC       (0x53414545u)   /* "EEAS" 小端 */
#define ASSET_STORE_VERSION     (1u)

/* 表的固定大小。16 个 slot 用掉 12 + 16*60 = 972 字节，补齐到 1 KiB。
   固定而不是按 count 算长度，是为了让第一个 bank 的偏移是个常数：写入侧可以
   先把 payload 全写完再回头填表，不必先知道有几个素材。 */
#define ASSET_STORE_HDR_SIZE    (1024u)
#define ASSET_STORE_MAX_SLOTS   (16u)
#define ASSET_STORE_SLOT_SIZE   (60u)
#define ASSET_STORE_NAME_LEN    (48u)

/* bank 之间的对齐，和 GIF_BANK_ALIGN 一致。 */
#define ASSET_STORE_ALIGN       (64u)

typedef enum {
    ASSET_KIND_NONE   = 0,
    ASSET_KIND_IMAGE  = 1,  /*!< 静态图：frames=1 的 zlib(RGB565) bank */
    ASSET_KIND_ANIM   = 2,  /*!< 动画：多帧 bank，MJPEG 或 zlib */
} asset_kind_t;

typedef struct {
    uint32_t offset;                        /*!< 分区内绝对偏移，可直接给 gif_bank_open() */
    uint32_t length;
    uint8_t  kind;                          /*!< asset_kind_t */
    char     name[ASSET_STORE_NAME_LEN];    /*!< 已保证 NUL 结尾 */
} asset_slot_t;

typedef struct {
    uint16_t     count;
    asset_slot_t slots[ASSET_STORE_MAX_SLOTS];
} asset_store_t;

/**
 * @brief 读 storage 分区最前面的素材目录。
 *
 * 只读 1 KiB 的表（走 esp_partition_read，不 mmap —— 表读完就不再需要，
 * 而 mmap 的地址空间应该留给播放时的 bank）。不校验各个 bank 本身，那是
 * gif_bank_open() 的事。
 *
 * @return ESP_OK；ESP_ERR_NOT_FOUND = magic 不对（含「出厂还没传过素材」的正常
 *         情况）；ESP_ERR_INVALID_VERSION = 版本不对或 count 越界；
 *         ESP_ERR_INVALID_SIZE = 某个 slot 的 offset+length 超出分区
 */
esp_err_t asset_store_open(asset_store_t *out);

/**
 * @brief 按类型取第 n 个素材（n 从 0 数）。
 *
 * 壁纸页要的是「第 2 张图片」而不是「第 2 个 slot」，因为图片和动画混在同一张
 * 表里。找不到返回 NULL。
 */
const asset_slot_t *asset_store_nth_of_kind(const asset_store_t *store,
                                            asset_kind_t kind, uint16_t n);

/** @brief 某类型有几个。用来定壁纸轮播的循环长度。 */
uint16_t asset_store_count_of_kind(const asset_store_t *store,
                                   asset_kind_t kind);

#ifdef __cplusplus
}
#endif
