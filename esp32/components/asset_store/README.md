# asset_store

storage 分区里「有哪些素材」的目录。回答的是「有几个素材、各自在哪个 offset、
是图还是动画」，**不**回答「怎么解码」—— 那是 [gif_player](../gif_player/) 的事。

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
是读取侧，[tools/pack_assets.py](../../tools/pack_assets.py) 是写入侧，两边的常量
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
的倍数（`offset` 在 12，下一个 slot 的在 72），在 Xtensa 上会踩对齐异常 —— 这里连
「把缓冲区对齐」都救不了。

## magic 最后写，这是唯一的原子性保证

`asset_store_open()` 判断「盘里有没有素材」只看开头那 4 个字节。它**区分不出**
「完整的镜像」和「写了一半的镜像」—— 缺的字节也在分区范围内，长度校验看不出来。
一个只写了两个 slot 的表，count 却写着 4，读第 3 个 slot 就是读垃圾。

解法只能在写入侧，不是在读取侧加更多校验：**先写 payload，再写 slot 表的其余部分，
最后 4 个字节写 magic**。任何时刻断电/断连留下的都是「magic 不对」＝「没有素材」，
而不是「有素材但内容是垃圾」。

这和 `gif_bank_open()` 的盲区是同一个问题，只是高了一层。串口侧的
[tools/flash_assets.py](../../tools/flash_assets.py) 已经这么做（分两趟写，第二趟
只重写 0 号扇区），蓝牙 sink 必须照抄这个顺序。

## 容量：三个上限，flash 几乎从不是先撞到的那个

按 466² zlib 静态图约 90 KiB 的实测值算：

| 上限 | 数量 | 撞到之后 |
|---|---|---|
| flash（7 MB 分区） | 约 75 张 | `asset_store_can_fit()` 返回 `ESP_ERR_NO_MEM` |
| slot 表 `ASSET_STORE_MAX_SLOTS` | **16 张** | 返回 `ESP_ERR_NOT_FINISHED` |
| 常驻解码 `UI_WALLPAPER_MAX` | **当前 3 张**（PSRAM 理论 13 张） | 静默：多的图存着但显示不出来 |

两种「满」用不同错误码，因为用户能做的事不同：空间不够可以删大的留小的，表满了删
任何一个都行。接收侧应该把这个区别透给手机，别笼统报一个失败。

**第三行是当前唯一的静默失败**：传第 4 张壁纸会「传成功但看不到」。要么把上限提到
和 slot 一致并改成按需解码（代价是滑动时约 34 ms 的卡顿），要么保持常驻并在 UI 上
明确显示「壁纸位已满」。这是产品取舍，还没定。

容量查询必须在收第一个字节**之前**做完：编码在手机侧，传输要几十秒，而失败的原因
（满了）在开始之前就已经确定了。传到一半才发现放不下是最差的失败方式。

## 为什么没有「删除单个素材」

当前格式下删中间一个 slot 要把它后面所有 bank 在 flash 上往前搬（几百 KiB 的
读-擦-写），而 slot 的 offset 是绝对偏移，搬完整张表都要重写。

正确的做法是给 slot 的 `flags` 加一个「已删除」位、空间等整体重整时再回收 —— 那已
经是 wear leveling 的雏形，也正是该换文件系统的信号（判据写在根 README 的「后续要做
的框架改动」）。在那之前，`asset_store_erase_all()` + 重传是唯一的回收路径，它只擦
0 号扇区，代价是一次扇区擦除而不是 7 MB。

注意它改的是 flash，内存里那份目录不会自动跟着变 —— 要让 UI 也看到，调完再调一次
`asset_store_init()`。

## 空盘是正常状态

出厂设备的 storage 就是空的。`asset_store_open()` 返回 `ESP_ERR_NOT_FOUND`，
`asset_store_get()` 之后给出一张 `count = 0` 的空表，于是
`asset_store_count_of_kind()` 得 0、`asset_store_nth_of_kind()` 得 NULL，调用方的
占位路径自然生效 —— 不需要区分「没调过 init」和「盘是空的」。

日志用 INFO 而不是 WARN/ERROR，免得正常状态在日志里挂一条看着像坏了的红字。
