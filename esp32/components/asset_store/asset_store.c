#include <stdlib.h>
#include <string.h>

#include "asset_store.h"
#include "esp_log.h"
#include "esp_partition.h"

static const char *TAG = "asset_store";

/* 表的字段用 memcpy 逐个取，理由和 gif_bank.c 一样：flash 上的布局是紧凑的
   （u8 后面紧跟 char[48]，再往后 slot 之间没有为 u32 对齐留空），往结构体上
   强转在 Xtensa 上会踩对齐异常。缓冲区本身对齐也救不了：slot 里的 u32 字段
   相对表头的偏移就不是 4 的倍数。 */
esp_err_t asset_store_open(asset_store_t *out)
{
    if (!out) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));

    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "storage");
    if (!part) {
        ESP_LOGE(TAG, "no storage partition");
        return ESP_ERR_NOT_FOUND;
    }

    /* 1 KiB 走堆而不是栈：调用点在 app_main 里，而 CONFIG_ESP_MAIN_TASK_STACK_SIZE
       是 3584 —— 一个 1 KiB 的局部数组就占掉 29%，再叠上 esp_partition_read 和
       下面那些 ESP_LOGI 的 vsnprintf 就没什么余量了。这个函数开机只调一次，
       malloc/free 的代价无所谓，换掉一整类「开机偶发爆栈」的可能。 */
    uint8_t *hdr = malloc(ASSET_STORE_HDR_SIZE);
    if (!hdr) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = esp_partition_read(part, 0, hdr, ASSET_STORE_HDR_SIZE);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "read failed: %s", esp_err_to_name(err));
        free(hdr);
        return err;
    }

    uint32_t magic;
    memcpy(&magic, hdr, 4);
    if (magic != ASSET_STORE_MAGIC) {
        /* 出厂状态，不是故障 —— 和 gif_bank_open() 一样用 INFO，免得日志里挂
           一条看着像坏了的红字。 */
        ESP_LOGI(TAG, "no asset table (magic 0x%08x)", (unsigned)magic);
        err = ESP_ERR_NOT_FOUND;
        goto out_free;
    }

    uint16_t ver, count;
    memcpy(&ver,   hdr + 4, 2);
    memcpy(&count, hdr + 6, 2);

    if (ver != ASSET_STORE_VERSION) {
        ESP_LOGE(TAG, "table v%u, expected v%u", ver, ASSET_STORE_VERSION);
        err = ESP_ERR_INVALID_VERSION;
        goto out_free;
    }
    if (count == 0 || count > ASSET_STORE_MAX_SLOTS) {
        ESP_LOGE(TAG, "bad slot count %u", count);
        err = ESP_ERR_INVALID_VERSION;
        goto out_free;
    }

    for (uint16_t i = 0; i < count; i++) {
        const uint8_t *s = hdr + 12 + (uint32_t)i * ASSET_STORE_SLOT_SIZE;
        asset_slot_t *dst = &out->slots[i];

        memcpy(&dst->offset, s + 0, 4);
        memcpy(&dst->length, s + 4, 4);
        dst->kind = s[8];
        memcpy(dst->name, s + 10, ASSET_STORE_NAME_LEN);
        /* 表里的 name 理论上是 NUL 结尾的，但那是写入侧的承诺，而这块 flash
           可能是别人写的。强制截断，免得后面每个 %s 都成了越界读。 */
        dst->name[ASSET_STORE_NAME_LEN - 1] = '\0';

        /* 每个 slot 自己的范围检查。放这里而不是留给 gif_bank_open()：一个
           offset 越界的 slot 会让 gif_bank_open() 去 mmap 分区外的地址，那时
           报出来的错是 mmap 失败，离真正的原因（表坏了）很远。 */
        if (dst->length == 0 ||
            dst->offset < ASSET_STORE_HDR_SIZE ||
            dst->offset > part->size ||
            dst->length > part->size - dst->offset) {
            ESP_LOGE(TAG, "slot %u out of range: off %u len %u (part %u)",
                     i, (unsigned)dst->offset, (unsigned)dst->length,
                     (unsigned)part->size);
            memset(out, 0, sizeof(*out));
            err = ESP_ERR_INVALID_SIZE;
            goto out_free;
        }
        if (dst->kind != ASSET_KIND_IMAGE && dst->kind != ASSET_KIND_ANIM) {
            ESP_LOGE(TAG, "slot %u unknown kind %u", i, dst->kind);
            memset(out, 0, sizeof(*out));
            err = ESP_ERR_INVALID_VERSION;
            goto out_free;
        }
    }

    out->count = count;

    ESP_LOGI(TAG, "%u assets:", count);
    for (uint16_t i = 0; i < count; i++) {
        const asset_slot_t *s = &out->slots[i];
        ESP_LOGI(TAG, "  [%u] %-20s %s +0x%06x %u KiB", i, s->name,
                 s->kind == ASSET_KIND_IMAGE ? "img " : "anim",
                 (unsigned)s->offset, (unsigned)(s->length / 1024));
    }

out_free:
    free(hdr);
    return err;
}

const asset_slot_t *asset_store_nth_of_kind(const asset_store_t *store,
                                            asset_kind_t kind, uint16_t n)
{
    if (!store) {
        return NULL;
    }
    uint16_t seen = 0;
    for (uint16_t i = 0; i < store->count; i++) {
        if (store->slots[i].kind != (uint8_t)kind) {
            continue;
        }
        if (seen == n) {
            return &store->slots[i];
        }
        seen++;
    }
    return NULL;
}

uint16_t asset_store_count_of_kind(const asset_store_t *store,
                                   asset_kind_t kind)
{
    if (!store) {
        return 0;
    }
    uint16_t n = 0;
    for (uint16_t i = 0; i < store->count; i++) {
        if (store->slots[i].kind == (uint8_t)kind) {
            n++;
        }
    }
    return n;
}

uint16_t asset_store_index_of_kind(const asset_store_t *store,
                                   asset_kind_t kind, uint16_t n)
{
    if (!store) {
        return UINT16_MAX;
    }
    uint16_t seen = 0;
    for (uint16_t i = 0; i < store->count; i++) {
        if (store->slots[i].kind != (uint8_t)kind) {
            continue;
        }
        if (seen == n) {
            return i;
        }
        seen++;
    }
    return UINT16_MAX;
}

/* 单例。open 失败时它就保持全零（count = 0），所有查询函数对空表的行为已经是
   「什么都没有」，所以 get() 的调用方不需要区分「没调过 init」和「盘是空的」。 */
static asset_store_t s_store;

esp_err_t asset_store_init(void)
{
    return asset_store_open(&s_store);
}

const asset_store_t *asset_store_get(void)
{
    return &s_store;
}

/* 分区句柄查一次记下来。asset_store_open() 里没这么做是因为它开机只跑一次，
   而下面这些容量查询在蓝牙传输的 START 阶段会被调到，没必要每次都遍历分区表。 */
static const esp_partition_t *storage_part(void)
{
    static const esp_partition_t *s_part;
    if (!s_part) {
        s_part = esp_partition_find_first(
            ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "storage");
    }
    return s_part;
}

/* ── 空闲空间：按「洞」算，不再假设只能追加 ──────────────────────────────────
 *
 * asset_store_delete() 只重写目录、不搬 bank，所以中间会留下空洞。下面这一组
 * 函数是把那些洞找出来并用起来的全部实现。
 *
 * 擦除粒度是 4 KiB，而 bank 之间只保证 64 对齐，所以「一个洞里真正能写的范围」
 * 要比洞本身窄：起点向上取到扇区边界、终点向下取到扇区边界。这样擦一个洞永远
 * 碰不到它两边的邻居，写入侧就不需要为了保住邻居的字节去做读-改-写。
 *
 * 扇区大小写死 4096 而不是引 SPI_FLASH_SEC_SIZE：那个宏在 spi_flash 组件的头里，
 * 为一个常数把整个 spi_flash 加进 REQUIRES 不值得，而 esp_partition 的擦除粒度
 * 本来就是架构固定的 4 KiB。
 */
#define ASSET_STORE_SECTOR      (4096u)

#define ALIGN_UP_SEC(x)     (((x) + ASSET_STORE_SECTOR - 1u) & ~(ASSET_STORE_SECTOR - 1u))
#define ALIGN_DOWN_SEC(x)   ((x) & ~(ASSET_STORE_SECTOR - 1u))

/* 已占用区间，按 offset 升序。表里的顺序和地址顺序无关（删除+复用之后尤其如此），
   所以必须自己排一遍才能找洞。16 个元素，插入排序足够。 */
typedef struct {
    uint32_t start;
    uint32_t end;
} extent_t;

static uint16_t collect_extents(extent_t *out)
{
    uint16_t n = 0;
    for (uint16_t i = 0; i < s_store.count; i++) {
        extent_t e = {
            .start = s_store.slots[i].offset,
            .end   = s_store.slots[i].offset + s_store.slots[i].length,
        };
        uint16_t j = n;
        while (j > 0 && out[j - 1].start > e.start) {
            out[j] = out[j - 1];
            j--;
        }
        out[j] = e;
        n++;
    }
    return n;
}

/*
 * 遍历所有洞，对每个洞调一次 visit。
 *
 * 洞的范围已经按扇区收窄过，也就是 visit 拿到的 [start, end) 是可以直接擦的。
 * end <= start 的洞（小于一个扇区，或者被对齐吃光了）不会送出去。
 */
typedef void (*gap_fn)(uint32_t start, uint32_t end, void *ctx);

static void for_each_gap(gap_fn visit, void *ctx)
{
    uint32_t total = asset_store_total_bytes();
    if (!total) {
        return;
    }

    extent_t ex[ASSET_STORE_MAX_SLOTS];
    uint16_t n = collect_extents(ex);

    /* 表尾（1 KiB）到第一个 bank 之间也算一个洞：串口烧的旧布局里它是 0，但
       删掉「地址最靠前的那个素材」之后它就不是了。 */
    uint32_t cursor = ASSET_STORE_HDR_SIZE;
    for (uint16_t i = 0; i < n; i++) {
        if (ex[i].start > cursor) {
            uint32_t s = ALIGN_UP_SEC(cursor);
            uint32_t e = ALIGN_DOWN_SEC(ex[i].start);
            if (e > s) {
                visit(s, e, ctx);
            }
        }
        /* 重叠的表（不该出现，asset_store_open 会挡）用 max 兜一下，免得 cursor
           倒退把后面的洞算错。 */
        if (ex[i].end > cursor) {
            cursor = ex[i].end;
        }
    }

    /* 尾部剩余。分区大小一定是扇区的整数倍，所以这一头不用向下取整。 */
    uint32_t s = ALIGN_UP_SEC(cursor);
    if (total > s) {
        visit(s, total, ctx);
    }
}

static void gap_sum(uint32_t start, uint32_t end, void *ctx)
{
    *(uint32_t *)ctx += end - start;
}

static void gap_max(uint32_t start, uint32_t end, void *ctx)
{
    uint32_t size = end - start;
    if (size > *(uint32_t *)ctx) {
        *(uint32_t *)ctx = size;
    }
}

uint32_t asset_store_total_bytes(void)
{
    const esp_partition_t *part = storage_part();
    return part ? part->size : 0;
}

uint32_t asset_store_free_bytes(void)
{
    uint32_t sum = 0;
    for_each_gap(gap_sum, &sum);
    return sum;
}

uint32_t asset_store_largest_free_block(void)
{
    uint32_t max = 0;
    for_each_gap(gap_max, &max);
    return max;
}

uint16_t asset_store_free_slots(void)
{
    return s_store.count >= ASSET_STORE_MAX_SLOTS
               ? 0 : (uint16_t)(ASSET_STORE_MAX_SLOTS - s_store.count);
}

esp_err_t asset_store_can_fit(uint32_t bank_bytes)
{
    if (asset_store_free_slots() == 0) {
        ESP_LOGW(TAG, "slot table full (%u/%u)", s_store.count,
                 ASSET_STORE_MAX_SLOTS);
        return ESP_ERR_NOT_FINISHED;
    }
    /* 比的是最大连续块而不是总空闲：一个 bank 必须连续存放（播放时 mmap 一整段），
       拆不开塞进两个洞。用总空闲判断会得到「说放得下、写到一半挤不进去」。 */
    uint32_t avail = asset_store_largest_free_block();
    if (bank_bytes > avail) {
        uint32_t total_free = asset_store_free_bytes();
        ESP_LOGW(TAG, "need %u KiB, largest block %u KiB (total free %u KiB)",
                 (unsigned)(bank_bytes / 1024), (unsigned)(avail / 1024),
                 (unsigned)(total_free / 1024));
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

/* best-fit 的累加器：记下「装得下 want 的最小的那个洞」。 */
typedef struct {
    uint32_t want;
    uint32_t best_start;
    uint32_t best_end;
    uint32_t best_size;     /*!< 0 = 还没找到 */
} fit_t;

static void gap_fit(uint32_t start, uint32_t end, void *ctx)
{
    fit_t *f = ctx;
    uint32_t size = end - start;
    if (size < f->want) {
        return;
    }
    if (f->best_size == 0 || size < f->best_size) {
        f->best_start = start;
        f->best_end   = end;
        f->best_size  = size;
    }
}

esp_err_t asset_store_alloc(uint32_t bank_bytes, uint32_t *out_offset,
                            uint32_t *out_limit)
{
    if (!out_offset || !out_limit || bank_bytes == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!storage_part()) {
        return ESP_ERR_NOT_FOUND;
    }
    if (asset_store_free_slots() == 0) {
        return ESP_ERR_NOT_FINISHED;
    }

    fit_t f = { .want = bank_bytes };
    for_each_gap(gap_fit, &f);
    if (f.best_size == 0) {
        ESP_LOGW(TAG, "no contiguous %u KiB (total free %u KiB, fragmented)",
                 (unsigned)(bank_bytes / 1024),
                 (unsigned)(asset_store_free_bytes() / 1024));
        return ESP_ERR_NO_MEM;
    }

    *out_offset = f.best_start;
    *out_limit  = f.best_end;
    ESP_LOGI(TAG, "alloc %u KiB -> +0x%06x (hole %u KiB)",
             (unsigned)(bank_bytes / 1024), (unsigned)f.best_start,
             (unsigned)(f.best_size / 1024));
    return ESP_OK;
}

/* ── 目录表的写回 ────────────────────────────────────────────────────────────
 *
 * commit 和 delete 走的是同一条路：在内存里拼出整张新表，然后落 flash。顺序是
 * 全部要点，见头文件「原子性」—— 先写除 magic 之外的部分，最后单独写那 4 个字节。
 *
 * 为什么读**整个扇区**再写回去而不只写那 1024 字节的表：擦除粒度是 4 KiB，而串口
 * 烧进去的旧布局把第一个 bank 放在偏移 1024，它的前 3 KiB 和表同住 0 号扇区。
 * 只擦不还原的话，每加/删一个素材都会顺手抹掉第一个素材的开头（包括 EEGF magic），
 * 症状是「改过素材之后第一张图打不开」。这是实测踩到的，不是假想。
 * 蓝牙写进来的 bank 现在按扇区对齐，不会落在 0 号扇区里，但旧布局仍在设备上。
 */
static esp_err_t table_write(const asset_slot_t *slots, uint16_t count)
{
    const esp_partition_t *part = storage_part();
    if (!part) {
        return ESP_ERR_NOT_FOUND;
    }

    /* 一个都不剩：表里 count = 0 是 asset_store_open() 判为「坏表」的情况
       （它和「出厂空盘」在语义上没有区别），所以退回真正的出厂状态 —— 擦掉
       magic 就完事，不用写表。 */
    if (count == 0) {
        return asset_store_erase_all();
    }

    /* 4 KiB 走堆：这个函数会在 NimBLE host 任务里跑（蓝牙 finish），那条栈上
       固件验签还要用 8 KB。 */
    uint8_t *sec = malloc(ASSET_STORE_SECTOR);
    if (!sec) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = esp_partition_read(part, 0, sec, ASSET_STORE_SECTOR);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "sector read failed: %s", esp_err_to_name(err));
        free(sec);
        return err;
    }

    /* 表那 1024 字节整段重建，扇区剩下的 3 KiB 保持刚读出来的原样。 */
    memset(sec, 0, ASSET_STORE_HDR_SIZE);
    uint16_t ver = ASSET_STORE_VERSION;
    memcpy(sec + 4, &ver,   sizeof(ver));       /* magic 留空，最后单独写 */
    memcpy(sec + 6, &count, sizeof(count));
    for (uint16_t i = 0; i < count; i++) {
        uint8_t *sl = sec + 12 + (size_t)i * ASSET_STORE_SLOT_SIZE;
        memcpy(sl + 0, &slots[i].offset, sizeof(uint32_t));
        memcpy(sl + 4, &slots[i].length, sizeof(uint32_t));
        sl[8] = slots[i].kind;
        memcpy(sl + 10, slots[i].name, ASSET_STORE_NAME_LEN);
        sl[10 + ASSET_STORE_NAME_LEN - 1] = '\0';
    }

    err = esp_partition_erase_range(part, 0, ASSET_STORE_SECTOR);
    if (err == ESP_OK) {
        err = esp_partition_write(part, 4, sec + 4, ASSET_STORE_SECTOR - 4);
    }
    if (err == ESP_OK) {
        uint32_t magic = ASSET_STORE_MAGIC;
        err = esp_partition_write(part, 0, &magic, sizeof(magic));
    }
    free(sec);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "table commit failed: %s", esp_err_to_name(err));
        return err;
    }

    /* 重读一遍而不是直接改内存里那份：读回来会顺便过一次 asset_store_open() 的
       全部校验，所以「写出去的表自己都读不回来」不会静悄悄地留到下次开机。 */
    return asset_store_init();
}

esp_err_t asset_store_commit(uint32_t offset, uint32_t length,
                             asset_kind_t kind, const char *name)
{
    const esp_partition_t *part = storage_part();
    if (!part) {
        return ESP_ERR_NOT_FOUND;
    }
    if (length == 0 || offset < ASSET_STORE_HDR_SIZE ||
        offset > part->size || length > part->size - offset) {
        ESP_LOGE(TAG, "commit out of range: off %u len %u",
                 (unsigned)offset, (unsigned)length);
        return ESP_ERR_INVALID_ARG;
    }
    if (kind != ASSET_KIND_IMAGE && kind != ASSET_KIND_ANIM) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_store.count >= ASSET_STORE_MAX_SLOTS) {
        return ESP_ERR_NOT_FINISHED;
    }

    /* 和已有的 bank 撞了就拒。alloc() 本来就不会给出这样的落点，所以这条只在
       调用方自己算 offset 时才会触发 —— 但它挡住的是「新素材覆盖了旧素材的
       后半段」，那种损坏在播放时才暴露，离原因很远。 */
    for (uint16_t i = 0; i < s_store.count; i++) {
        uint32_t s = s_store.slots[i].offset;
        uint32_t e = s + s_store.slots[i].length;
        if (offset < e && s < offset + length) {
            ESP_LOGE(TAG, "commit overlaps slot %u ('%s')", i,
                     s_store.slots[i].name);
            return ESP_ERR_INVALID_SIZE;
        }
    }

    asset_slot_t slots[ASSET_STORE_MAX_SLOTS];
    uint16_t count = s_store.count;
    memcpy(slots, s_store.slots, sizeof(asset_slot_t) * count);

    slots[count] = (asset_slot_t){
        .offset = offset,
        .length = length,
        .kind   = (uint8_t)kind,
    };
    if (name) {
        strncpy(slots[count].name, name, ASSET_STORE_NAME_LEN - 1);
    }
    slots[count].name[ASSET_STORE_NAME_LEN - 1] = '\0';

    esp_err_t err = table_write(slots, (uint16_t)(count + 1));
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "committed slot %u: '%s' %u KiB at +0x%06x", count,
                 slots[count].name, (unsigned)(length / 1024), (unsigned)offset);
    }
    return err;
}

esp_err_t asset_store_delete(uint16_t index)
{
    if (index >= s_store.count) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!storage_part()) {
        return ESP_ERR_NOT_FOUND;
    }

    /* 名字先抄一份：table_write 成功后会重读目录，s_store 那一行已经不在了。 */
    char gone[ASSET_STORE_NAME_LEN];
    strncpy(gone, s_store.slots[index].name, sizeof(gone) - 1);
    gone[sizeof(gone) - 1] = '\0';
    uint32_t freed = s_store.slots[index].length;

    asset_slot_t slots[ASSET_STORE_MAX_SLOTS];
    uint16_t n = 0;
    for (uint16_t i = 0; i < s_store.count; i++) {
        if (i != index) {
            slots[n++] = s_store.slots[i];
        }
    }

    esp_err_t err = table_write(slots, n);
    if (err == ESP_OK) {
        /* bank 的字节还躺在 flash 上，只是没人引用了 —— 下一次 alloc() 会优先
           把新素材放进这个洞。这就是碎片回收，没有单独的整理步骤。 */
        ESP_LOGI(TAG, "deleted slot %u ('%s'), %u KiB now a hole; %u left",
                 index, gone, (unsigned)(freed / 1024), n);
    }
    return err;
}

esp_err_t asset_store_erase_all(void)
{
    const esp_partition_t *part = storage_part();
    if (!part) {
        return ESP_ERR_NOT_FOUND;
    }
    /* 一个扇区就够：magic 在最前面，它不对就等于「没有素材」。后面的 payload
       留着不管，下次写入会覆盖 —— 擦 11 MB 要好几秒，而且毫无必要。 */
    esp_err_t err = esp_partition_erase_range(part, 0, ASSET_STORE_SECTOR);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "erase failed: %s", esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "asset table erased (back to factory-empty)");
    return ESP_OK;
}
