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

## 写入顺序

写入方先把完整的素材 bank 写入 flash，再公布 EEAS 目录。目录能检查槽位范围，无法
验证落在范围内的素材字节是否已写完。固件更新目录时先提交日志镜像，写回 0 号扇区时
最后落地 EEAS magic。

串口烧录工具先作废目录日志，再写入不含 magic 的完整镜像，最后重写包含 magic 的
0 号扇区。串口工具在最后一趟写入中断后需要重新烧录素材镜像。

## 容量：三个上限，flash 几乎从不是先撞到的那个

按 466² zlib 静态图约 90 KiB 的实测值算：

| 上限 | 数量 | 撞到之后 |
|---|---|---|
| flash（4.875 MiB 分区） | 约 50 张 | `asset_store_can_fit()` 返回 `ESP_ERR_NO_MEM` |
| slot 表 `ASSET_STORE_MAX_SLOTS` | **16 张** | 返回 `ESP_ERR_NOT_FINISHED` |
| 解码缓存 `UI_WALLPAPER_CACHE` | 不是上限（见下） | — |

两种「满」用不同错误码，因为用户能做的事不同：空间不够可以删大的留小的，表满了删
任何一个都行。接收侧应该把这个区别透给手机，别笼统报一个失败。

**上述普通壁纸通常先撞到 slot 表那一行。** 当前 4.875 MiB 分区约能放 50
张，而表只有 16 个格子；大动画仍可能先耗尽字节容量。放宽要改 `ASSET_STORE_HDR_SIZE`，那
是 flash 上的格式变更（连带 bump version + 重烧素材），留到确实要超过 16 个素材时再做。

**第三行不再是上限了。** 曾经壁纸是「全部常驻解码」，所以第 4 张会「传成功但看不到」
—— 那是当时唯一的静默失败。现在 `ui_wallpaper` 是滑动窗口缓存：目录里有多少张就能
显示多少张，常驻的只有 3 张（当前 + 前后邻居），内存预算固定 1.27 MB 与总张数无关。
代价是「跳着看」会付一次约 50 ms 的解码，相邻滑动仍然零解码。

容量查询必须在收第一个字节**之前**做完：编码在手机侧，传输要几十秒，而失败的原因
（满了）在开始之前就已经确定了。传到一半才发现放不下是最差的失败方式。

## 删除单个素材与 best-fit 回收

`asset_store_delete()` 从目录中移除指定 slot，后续条目前移，再重写目录扇区；
已有 bank 的字节和 offset 不变。删除留下的空洞可供后续写入复用。

`asset_store_alloc()` 按现存 bank 的位置计算所有空洞（含尾部剩余），将可用范围收窄到
4 KiB 扇区边界，再选择能容纳新 bank 的最小区间（best-fit）。没有可用的连续区间时
返回空间不足；总空闲字节数足够也不保证单个 bank 放得下。

- **删除会改变素材编号**。按编号做的缓存必须在目录变化后失效并重新读取目录。
- **不做碎片整理**。单个 bank 必须连续存放；写入前用 `asset_store_can_fit()` 或
  `asset_store_largest_free_block()` 判断容量。严重碎片化时可清空目录并重新传入素材。
- **内存目录需要同步**。删除成功后会重新加载目录；直接调用 `asset_store_erase_all()`
  后仍需调用 `asset_store_init()`，以清除内存中的旧目录。

## 目录日志：分区最后 8 KiB

0 号扇区只有一份，原地「擦除 → 写回」期间掉电会丢掉整张目录，串口镜像布局下还会
带走与目录同扇区的首个 bank 头 3 KiB。所以新增、删除和清空素材时，新的 0 号扇区先写进
分区末尾的日志并提交，再改 0 号扇区，最后作废日志：

| 位置 | 内容 |
|---|---|
| `size - 8 KiB` | J_IMG：新 0 号扇区的完整 4 KiB（含 magic） |
| `size - 4 KiB` | J_REC：`"EEAJ"` · version=1 · crc32(J_IMG) · commit（u32，0 = 已提交，最后写） |

`asset_store_init()` 先检查日志：J_REC 已提交、CRC 对得上而 0 号扇区与 J_IMG 不同，
就用 J_IMG 重写 0 号扇区，然后作废日志。掉电发生在日志提交前，开机看到完整的旧目录；
发生在提交后，开机补完新目录。清空操作提交全为 `0xFF` 的扇区镜像，重放时擦除
0 号扇区。日志提交或写回失败、结果还待确认时，本次运行暂停新的素材修改和分配，
直到再次初始化目录。

- 这 8 KiB 不参与分配：`free_bytes()`、`largest_free_block()`、`alloc()`、`commit()`
  都止于日志区之前；`total_bytes()` 仍是分区大小。
- 旧固件可能已把素材放在分区尾部。目录里还有 bank 伸进日志区时直接改写目录，
  保留这些素材；最后一份占用尾部的素材被删除后，后续更新自动使用日志。
- 串口工具 `flash_assets.py` 写镜像前作废日志，并拒绝伸进最后 8 KiB 的镜像。整个
  写入过程中设备保持在下载模式，最终写入完成后复位。

## 空盘是正常状态

出厂设备的 storage 就是空的。`asset_store_open()` 返回 `ESP_ERR_NOT_FOUND`，
`asset_store_get()` 之后给出一张 `count = 0` 的空表，于是
`asset_store_count_of_kind()` 得 0、`asset_store_nth_of_kind()` 得 NULL，调用方的
占位路径自然生效 —— 不需要区分「没调过 init」和「盘是空的」。

日志用 INFO 而不是 WARN/ERROR，免得正常状态在日志里挂一条看着像坏了的红字。
