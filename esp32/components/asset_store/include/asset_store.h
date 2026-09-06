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
 * **表里的顺序和 flash 上的地址顺序没有绑定。** pack_assets.py 恰好是顺序写的，
 * 但 asset_store_delete() 之后就不再成立：删掉中间一行会留下一个洞，而下一次
 * asset_store_alloc() 会把新 bank 放进那个洞里，于是它在表里排在最后、地址上却在
 * 前面。任何「按 offset 递增」的假设都必须自己先排序（见 asset_store.c 的
 * collect_extents）。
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
 * @brief 「第 n 个某类型」在表里的下标，给 asset_store_delete() 用。
 *
 * UI 的坐标系是「第 2 张壁纸」，而删除的坐标系是表下标 —— 两者在混排的表里
 * 不相等。找不到返回 UINT16_MAX。
 */
uint16_t asset_store_index_of_kind(const asset_store_t *store,
                                   asset_kind_t kind, uint16_t n);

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

/* ── 容量与分配 ───────────────────────────────────────────────────────────────
 *
 * 存在的理由是「手机传图传到一半才发现放不下」是最差的失败方式：编码在手机侧做，
 * 传输要几十秒，而失败的原因（满了）在第一个字节之前就已经确定了。所以接收侧
 * 必须能在 START 阶段就回绝，这几个函数是那个判断的输入。
 *
 * 三个上限，先撞到哪个取决于素材大小 —— 按 466² zlib 静态图约 90 KiB 实测值算：
 *
 *     flash（9 MiB 分区）               还能放约 100 张
 *     slot 表（ASSET_STORE_MAX_SLOTS）  16 张   <- 现在一定是这个先满
 *
 * 所以上述普通壁纸通常先达到 slot 上限；大动画仍可能先耗尽 flash。检查容量时必须两个
 * 都问，只看字节数会让「表满了但空间还很多」变成一次没有解释的失败。
 *
 * 曾经还有第三个上限（壁纸「全部常驻解码」的张数），它已经不存在了：ui_wallpaper
 * 换成了滑动窗口缓存，目录里有多少张就能显示多少张，常驻的固定是 3 张。
 *
 * ── 有洞之后：两个「空闲」不再是一个数 ──────────────────────────────────────
 * asset_store_delete() 之后中间会留下空洞，于是「总共还空着多少」和「最大的一块
 * 连续空闲有多大」不再相等。能不能收下一个 bank 只由后者决定 —— 一个 bank 必须
 * 连续存放（gif_bank 是 mmap 一整段），不能拆开塞进两个洞。所以：
 *
 *     asset_store_free_bytes()          给 UI 显示「还剩多少」
 *     asset_store_largest_free_block()  决定「这张图收不收」
 *
 * 前者永远 >= 后者。两者差得多就说明碎片化了，UI 可以据此提示「整理」。
 */

/** @brief storage 分区总字节数。 */
uint32_t asset_store_total_bytes(void);

/**
 * @brief 所有空洞加上尾部剩余，总共还空着多少字节。
 *
 * 给 UI 显示用。**不要**用它判断一个 bank 放不放得下 —— 碎片化时这个数会比任何
 * 单个洞都大，用它做判断的结果是「说放得下，然后写到一半发现挤不进去」。
 * 那个判断用 asset_store_largest_free_block() 或 asset_store_can_fit()。
 */
uint32_t asset_store_free_bytes(void);

/**
 * @brief 最大的一块连续空闲有多大，也就是「现在最多能收多大的 bank」。
 *
 * 已经扣掉了扇区对齐的损耗（见 asset_store_alloc()），所以这个数可以直接和
 * bank 字节数比较，不需要调用方再留余量。
 */
uint32_t asset_store_largest_free_block(void);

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
 * @brief 给一个新 bank 挑落点，返回可以直接擦写的区间。
 *
 * 这是空洞回收的全部实现。策略是 **best-fit**：在所有空洞里挑最小的那个装得下的，
 * 都装不下就用尾部剩余。挑最小而不是第一个（first-fit）的理由是 slot 只有 16 个 ——
 * 洞的数量本来就很少，遍历的代价可以忽略，而 best-fit 会把大洞留给大素材，
 * 让「删掉一张壁纸、换一个动画进去」这种真实操作更容易成功。
 *
 * @param bank_bytes 要写入的字节数
 * @param out_offset 落点（分区内绝对偏移），已按 4 KiB 对齐
 * @param out_limit  可安全擦除到哪（不含）。调用方擦 [offset, limit) 里够用的
 *                   部分，绝不会碰到别的 bank 或目录表
 * @return ESP_OK；ESP_ERR_NO_MEM 没有一块连续空闲装得下；
 *         ESP_ERR_NOT_FINISHED slot 表满了；ESP_ERR_NOT_FOUND 找不到分区
 *
 * **落点按扇区（4 KiB）而不是 ASSET_STORE_ALIGN（64）对齐。** 代价是每个素材最多
 * 浪费 4 KiB（16 个 slot 满打满算 64 KiB，占 9 MiB 的约 0.7%），换到的是「擦除一个
 * bank 的区域永远不会碰到邻居」这个不变量 —— 没有它，删除和写入都要做读-改-写
 * 才能保住同扇区里别人的字节，而那正是实测踩过的一类 bug（见 svc_assets.c 里
 * sink_finish 关于 0 号扇区的注释）。64 对齐仍然成立，因为 4096 是 64 的倍数。
 *
 * 串口烧进去的旧布局（pack_assets.py 把第一个 bank 放在 1024）不受影响：本函数
 * 只决定**新** bank 放哪，已有的 bank 一个字节都不动。它挑洞时会把洞的两端分别
 * 向上/向下取到扇区边界，所以即使邻居没对齐也不会被擦到。
 */
esp_err_t asset_store_alloc(uint32_t bank_bytes, uint32_t *out_offset,
                            uint32_t *out_limit);

/**
 * @brief 把一个已经写好的 bank 登记进目录，并落 flash。
 *
 * 调用前 [offset, offset+length) 里必须已经是完整的 bank 字节 —— 本函数只改目录表，
 * 不搬也不校验 payload。offset 应当来自 asset_store_alloc()。
 *
 * 写入顺序是 magic 最后落地（见文件头「原子性」），所以这个函数被打断的结果是
 * 「回到出厂空盘」而不是「表有效但内容是垃圾」。代价是会丢掉**之前**已登记的素材，
 * 这是刻意接受的：素材不是启动必需品，重传一次就回来了，而消掉这个窗口要做
 * 双份表 + 序号（otadata 那套），不值这个复杂度。
 *
 * 成功后内存里那份目录已经同步更新，不需要再调 asset_store_init()。
 *
 * @return ESP_OK；ESP_ERR_NOT_FINISHED 表满；ESP_ERR_INVALID_ARG 参数越界或
 *         kind 不认识；ESP_ERR_INVALID_SIZE 和已有的 bank 重叠
 */
esp_err_t asset_store_commit(uint32_t offset, uint32_t length,
                             asset_kind_t kind, const char *name);

/**
 * @brief 删掉第 index 个素材（表下标，不是「第 n 张图」）。
 *
 * 只重写目录表：那一行从表里去掉，后面的行往前挪一格，count 减一。**flash 上的
 * bank 字节一个都不搬。** 于是它变成一个空洞，下一次 asset_store_alloc() 会优先
 * 把新素材放进去 —— 这就是碎片回收，没有单独的「整理」步骤，也就没有那几百 KiB
 * 的读-擦-写和它带来的掉电窗口。
 *
 * 为什么不搬：搬一次是「读 flash + 擦 flash + 写 flash」各几百 KiB，在 240 MHz
 * 上要几百毫秒到几秒，期间掉电会同时丢掉源和目标；而不搬的唯一代价是
 * asset_store_free_bytes() 和 largest_free_block() 不再相等。用一个数值上的不便
 * 换掉一整类掉电风险，是划算的。
 *
 * 真正会卡住的情况是「总共空着 3 MB，但最大的洞只有 200 KiB」。16 个 slot 的规模
 * 下这需要刻意构造；真撞上了，用户可见的动作是「全部清空重传」，而那本来就存在
 * （svc_assets_erase_all）。哪天素材数量上到几十个，该做的是换文件系统而不是在
 * 这里加一个搬运器（判据写在根 README 的「后续要做的框架改动」）。
 *
 * 成功后内存里那份目录已经同步更新，UI 立刻能看到变化。
 *
 * @return ESP_OK；ESP_ERR_INVALID_ARG index 越界；ESP_ERR_NOT_FOUND 没有分区
 */
esp_err_t asset_store_delete(uint16_t index);


/**
 * @brief 把目录抹掉，回到出厂空盘。
 *
 * 只擦 0 号扇区（magic 所在处），不动后面的 payload：判断「有没有素材」只看
 * magic，所以擦掉 4 个字节就等于全删，代价是一次扇区擦除而不是整个素材分区。残留的
 * payload 会被下一次写入覆盖。
 *
 * 和 asset_store_delete() 的分工：删单个是常规操作（表重写一行），这个是
 * 「重来」—— 碎片化到装不下任何东西时唯一的出路，也是换整套素材时最省的做法
 * （见 tools/assets_push.py 的 --erase）。
 *
 * 调用方注意：这个函数改的是 flash，内存里那份目录不会自动跟着变。要让 UI 也
 * 看到变化，调完之后再调一次 asset_store_init()。（delete/commit 不需要，
 * 它们自己同步了内存那份。）
 */
esp_err_t asset_store_erase_all(void);

#ifdef __cplusplus
}
#endif
