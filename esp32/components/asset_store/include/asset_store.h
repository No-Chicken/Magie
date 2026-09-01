/*
 * asset_store —— storage 分区里「有哪些素材」的目录。
 *
 * 和 gif_bank 是相邻而不是从属的两层：gif_bank 回答「offset 处那个 bank 长什么
 * 样」，asset_store 回答「有几个 bank、各自在哪个 offset」。分开是因为这两个问题
 * 的生命周期和依赖都不同 —— 目录在开机时读一次就够（16 个 slot 的表，共 1 KiB），
 * bank 是进播放页才 mmap、退出就 munmap 的；而这一层不需要任何解码器，收字节的
 * 一侧（蓝牙）正是只要目录不要解码。所以它是独立组件，不在 gif_player 里。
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

/**
 * @brief 开机读一次目录并记下来，之后 asset_store_get() 都拿这一份。
 *
 * 有这个单例是因为要用目录的地方不止一个（壁纸页、GIF 页，将来还有选择 UI 和
 * 蓝牙接收侧），而表只有 1 KiB、开机读一次就够。各自去 open 一份的话，
 * 「flash 上现在有什么」就有了好几个可能互相不一致的版本 —— 蓝牙传完一张图之后
 * 尤其明显。
 *
 * 返回值只表示这次读的结果，调用方不必据此中止：读不到就是出厂空盘，
 * asset_store_get() 之后返回一个 count = 0 的表，页面走占位路径。
 */
esp_err_t asset_store_init(void);

/**
 * @brief 拿 asset_store_init() 读到的那份目录。永不返回 NULL。
 *
 * 没调过 init（或 init 失败）时返回的是 count = 0 的空表，所以
 * asset_store_count_of_kind() 会得到 0、nth_of_kind() 会得到 NULL，
 * 调用方的占位路径自然生效，不需要额外判断。
 */
const asset_store_t *asset_store_get(void);

/* ── 容量 ─────────────────────────────────────────────────────────────────────
 *
 * 存在的理由是「手机传图传到一半才发现放不下」是最差的失败方式：编码在手机侧做，
 * 传输要几十秒，而失败的原因（满了）在第一个字节之前就已经确定了。所以接收侧
 * 必须能在 START 阶段就回绝，这两个函数是那个判断的输入。
 *
 * 三个上限，先撞到哪个取决于素材大小 —— 按 466² zlib 静态图约 90 KiB 实测值算：
 *
 *     flash（7 MB 分区）          还能放约 75 张
 *     slot 表（ASSET_STORE_MAX_SLOTS）  16 张
 *     常驻解码（UI_WALLPAPER_MAX）      当前 3 张，PSRAM 理论上限 13 张
 *
 * 所以 flash 几乎永远不是先撞到的那面墙。检查容量时必须两个都问，只看字节数会
 * 让「表满了但空间还很多」变成一次没有解释的失败。
 */

/** @brief storage 分区总字节数。 */
uint32_t asset_store_total_bytes(void);

/**
 * @brief 还能写多少字节。
 *
 * 算法是「分区尾 - 最后一个 bank 的末尾」，也就是把空间当作只能顺序追加。
 * 不做空洞合并是因为当前格式没有删除操作（见 asset_store_erase_all() 的注释）：
 * 目录只增不减，所以中间不会有洞。哪天真的支持单个删除了，这个函数的语义得跟着
 * 改成「最大可追加块」，而不是简单的总空闲量 —— 那两个数在有洞时不相等。
 */
uint32_t asset_store_free_bytes(void);

/** @brief 还有几个 slot 可用（ASSET_STORE_MAX_SLOTS - count）。 */
uint16_t asset_store_free_slots(void);

/**
 * @brief 一个新素材放不放得下。写入侧在收第一个字节之前调。
 *
 * @param bank_bytes 要写入的 bank 总字节数（含它自己的头）
 * @return ESP_OK 放得下；ESP_ERR_NO_MEM 空间不够；
 *         ESP_ERR_NOT_FINISHED slot 表满了（空间可能还很富裕）
 *
 * 两种「满」用不同的错误码，是因为用户能做的事不同：空间不够可以删大的留小的，
 * 表满了删任何一个都行。接收侧应该把这个区别透给手机，而不是笼统报一个失败。
 */
esp_err_t asset_store_can_fit(uint32_t bank_bytes);

/**
 * @brief 把目录抹掉，回到出厂空盘。
 *
 * 只擦 0 号扇区（magic 所在处），不动后面的 payload：判断「有没有素材」只看
 * magic，所以擦掉 4 个字节就等于全删，代价是一次扇区擦除而不是 7 MB。残留的
 * payload 会被下一次写入覆盖。
 *
 * 为什么没有「删除单个素材」：当前格式下删中间一个 slot 要把它后面所有 bank 在
 * flash 上往前搬（几百 KiB 的读-擦-写），而 slot 的 offset 是绝对偏移、搬完整张
 * 表都要重写。正确的做法是给 slot 的 flags 加一个「已删除」位、空间等整体重整时
 * 再回收 —— 那已经是 wear leveling 的雏形，也正是该换文件系统的信号（判据写在
 * 根 README 的「后续要做的框架改动」）。在那之前，「清空重传」是唯一的回收路径。
 *
 * 调用方注意：这个函数改的是 flash，内存里那份目录不会自动跟着变。要让 UI 也
 * 看到变化，调完之后再调一次 asset_store_init()。
 */
esp_err_t asset_store_erase_all(void);

#ifdef __cplusplus
}
#endif
