# asset_store

storage 分区里「有哪些素材」的目录。回答的是「有几个素材、各自在哪个 offset、
是图还是动画」，**不**回答「怎么解码」—— 那是 [gif_player](../gif_player) 的事。

两层是相邻关系，不是从属关系。这个组件原来在 `gif_player` 里，拆出来的理由是写入
侧：蓝牙接收要往目录里写，它需要这张表，但完全不需要解码器。留在一起的话，一个只
管收字节的模块会被迫拖进 `esp_new_jpeg` + `zlib` 整条依赖树。

壁纸能走 `gif_player` 的解码路径，是因为静态图在**格式**上是 `frames = 1` 的
bank —— 那是格式复用，不构成职责归属。

依赖方向是 `gif_player → asset_store`（`slot->offset` 直接喂给 `gif_bank_open()`），
反过来不成立：这一层不认识 bank 的内部结构，也不该认识。

## 最小用法

```c
#include "asset_store.h"

/* 开机一次（main.c 里，必须在 ui_init() 之前 —— 壁纸页 build() 就要按 slot 解图）。
   返回非 OK 不必中止：出厂空盘就是这个结果，页面各自有占位路径。 */
asset_store_init();

/* 之后任何地方都拿同一份，永不返回 NULL */
const asset_store_t *store = asset_store_get();

/* 「第 n 张图片」而不是「第 n 个 slot」：图片和动画混在同一张表里 */
uint16_t n = asset_store_count_of_kind(store, ASSET_KIND_IMAGE);
const asset_slot_t *slot = asset_store_nth_of_kind(store, ASSET_KIND_IMAGE, 0);
if (slot) {
    gif_player_open(&player, slot->offset);   /* offset 是分区内绝对偏移，直接用 */
}
```

## 格式（EEAS，version 1）

分区头 1 KB 是一张定长目录表，说明后面每个 bank 在哪、是什么。`asset_store.c`
是读取侧，[tools/internal/pack_assets.py](../../tools/internal/pack_assets.py) 是写入侧，两边的常量
必须逐字节对上。

```
offset  0   magic     "EEAS"
        4   version   u16 = 1
        6   count     u16   slot 数量，最多 16
        8   reserved  u32   = 0，给将来的整体校验和留位置
       12   slot[0]   60 字节
       72   slot[1]
            ...
            (整张表固定占 1024 字节，其余填零)
     1024   第一个 bank（各 slot 的 bank 依次排布，各自 64 对齐）

slot   +0   offset    u32   相对分区起点的绝对偏移
       +4   length    u32   bank 字节数
       +8   kind      u8    1 = 静态图, 2 = 动画
       +9   flags     u8    = 0，预留给「已删除」位
      +10   name      char[48]   UTF-8，补零；给日志和将来的选择 UI 看
      +58   pad       u16
```

四条设计约定：

- **表定长 1024 字节**，不按 count 算长度。这样第一个 bank 的偏移是个常数，写入侧
  可以先把 payload 全写完再回头填表，不必先知道有几个素材。
- **slot 里的 offset 是分区内绝对偏移**，不是「相对表尾」。`gif_bank_open(slot->offset)`
  可以直接调，没人需要记得再加 1024，表的大小因此变成纯内部细节 —— 将来扩到 2 KiB
  也不影响已经烧进去的 slot。
- **bank 按 64 对齐**，和 bank 内部的帧对齐粒度一致。
- **magic 必须最后写**（见下）。

取字段必须走 `memcpy`，不能往结构体上强转：slot 里的 u32 字段相对表头的偏移不是 4
的倍数（`offset` 在 12，下一个 slot 的在 72），直接解引用未对齐的结构指针会产生未定义行为 —— 这里连
「把缓冲区对齐」都救不了。

## magic 最后写，这是唯一的原子性保证

`asset_store_open()` 判断「盘里有没有素材」只看开头那 4 个字节。它**区分不出**
「完整的镜像」和「写了一半的镜像」—— 缺的字节也在分区范围内，长度校验看不出来。
一个只写了两个 slot 的表，count 却写着 4，读第 3 个 slot 就是读垃圾。

解法只能在写入侧，不是在读取侧加更多校验：**先写 payload，再写 slot 表的其余部分，
最后 4 个字节写 magic**。任何时刻断电/断连留下的都是「magic 不对」＝「没有素材」，
而不是「有素材但内容是垃圾」。

这和 `gif_bank_open()` 的盲区是同一个问题，只是高了一层。串口侧的
[tools/internal/flash_assets.py](../../tools/internal/flash_assets.py) 已经这么做（分两趟写，第二趟
只重写 0 号扇区），蓝牙 sink 必须照抄这个顺序。

## 容量：三个上限，flash 几乎从不是先撞到的那个

按 466² zlib 静态图约 90 KiB 的实测值算：

| 上限 | 数量 | 撞到之后 |
|---|---|---|
| flash（5 MiB 分区） | 约 50 张 | `asset_store_can_fit()` 返回 `ESP_ERR_NO_MEM` |
| slot 表 `ASSET_STORE_MAX_SLOTS` | **16 张** | 返回 `ESP_ERR_NOT_FINISHED` |
| 解码缓存 `UI_WALLPAPER_CACHE` | 不是上限（见下） | — |

两种「满」用不同错误码，因为用户能做的事不同：空间不够可以删大的留小的，表满了删
任何一个都行。接收侧应该把这个区别透给手机，别笼统报一个失败。

**上述普通壁纸通常先撞到 slot 表那一行。** 当前 5 MiB 分区约能放 50
张，而表只有 16 个格子；大动画仍可能先耗尽字节容量。放宽要改 `ASSET_STORE_HDR_SIZE`，那
是 flash 上的格式变更（连带 bump version + 重烧素材），留到确实要超过 16 个素材时再做。

**第三行不再是上限了。** 曾经壁纸是「全部常驻解码」，所以第 4 张会「传成功但看不到」
—— 那是当时唯一的静默失败。现在 `ui_wallpaper` 是滑动窗口缓存：目录里有多少张就能
显示多少张，常驻的只有 3 张（当前 + 前后邻居），内存预算固定 1.27 MB 与总张数无关。
代价是「跳着看」会付一次约 50 ms 的解码，相邻滑动仍然零解码。

容量查询必须在收第一个字节**之前**做完：编码在手机侧，传输要几十秒，而失败的原因
（满了）在开始之前就已经确定了。传到一半才发现放不下是最差的失败方式。

## 删除单个素材：标记位 + first-fit 回收

`asset_store_delete()` **一个字节都不搬**：只把 slot 的 `flags` 置上
`ASSET_SLOT_FLAGS_DELETED`、`count` 减一，然后重写 0 号扇区。代价是一次扇区擦除，
而不是把后面几百 KiB 的 bank 全往前挪（那才是「搬」，而且 slot 的 offset 是绝对
偏移，搬完整张表都要重写）。

空间在**下一次写入**时被用回来：`asset_store_alloc()` 先扫一遍已删除的 slot，挑
第一个装得下的洞用（first-fit），都装不下才追加到末尾。所以「删掉第一张，再传一张」
不会浪费前面那块 —— 这正是加删除功能时必须一起做的那半，否则删除只会把分区打成
一堆用不上的洞。

三点值得记住：

- **被删的 slot 不参与编号**。`asset_store_nth_of_kind()` 跳过它们，所以删掉中间
  一张会让后面所有编号往前挪一位。任何按编号做的缓存（`ui_wallpaper` 就是）必须在
  目录变化后整个作废，不能只丢变化的那一张。
- **first-fit 不做碎片整理**。一串「删大图、传小图」之后会剩下若干太小而用不上的
  洞，`asset_store_free_bytes()`（总空闲）和 `asset_store_largest_free_block()`
  （最大可用块）因此会差很多 —— 判断「这张放不放得下」要看后者。真碎到不能用时的
  出路仍然是 `asset_store_erase_all()` + 重传。
- **改的是 flash，内存里那份目录不会自动跟着变**。`asset_store_delete()` 自己更新
  了内存副本，但 `asset_store_erase_all()` 没有 —— 调完它要再调一次
  `asset_store_init()`，否则 UI 还会显示已经不存在的素材。

写回是原子的：和写入侧一样，整张表在一个 4 KiB 扇区里，一次写要么全落地要么全不落
地，掉电不会留下「一半旧一半新」的表。

## 空盘是正常状态

出厂设备的 storage 就是空的。`asset_store_open()` 返回 `ESP_ERR_NOT_FOUND`，
`asset_store_get()` 之后给出一张 `count = 0` 的空表，于是
`asset_store_count_of_kind()` 得 0、`asset_store_nth_of_kind()` 得 NULL，调用方的
占位路径自然生效 —— 不需要区分「没调过 init」和「盘是空的」。

日志用 INFO 而不是 WARN/ERROR，免得正常状态在日志里挂一条看着像坏了的红字。
