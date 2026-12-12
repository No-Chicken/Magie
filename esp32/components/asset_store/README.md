# asset_store

`asset_store` 管理 `storage` 分区里的 EEAS 目录，记录每份素材的类型、名称、长度和位置。[`gif_player`](../gif_player/README.md) 负责解码。两个组件各自独立，页面查到目录项后，把 `slot->offset` 传给播放器。

## 最小用法

开机时 [`app_main()`](../../main/main.c) 在创建 UI 前调用 `asset_store_init()`。运行期间，页面可通过 `svc_assets_directory_get()` 在服务锁内复制一份目录，避免传输或删除改变正在使用的表。

```c
#include "asset_store.h"
#include "svc_assets.h"

static esp_err_t first_image(asset_slot_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    asset_store_t directory;
    esp_err_t err = svc_assets_directory_get(&directory);
    if (err != ESP_OK) return err;
    const asset_slot_t *slot =
        asset_store_nth_of_kind(&directory, ASSET_KIND_IMAGE, 0);
    if (!slot) return ESP_ERR_NOT_FOUND;
    *out = *slot;
    return ESP_OK;
}
```

图片和动画共用一张表。按类型查找时编号从 0 开始，和目录下标可能不同。删除确认框打开期间目录可能变化，保留选中项的副本并用 `svc_assets_delete_slot()` 核对后删除。

## 格式（EEAS，version 1）

分区开头的 1 KiB 是固定大小的目录。固件通过 [`asset_store.c`](asset_store.c) 读写它。电脑端的 [`pack_assets.py`](../../tools/internal/pack_assets.py) 使用相同的小端格式生成分区镜像。

```
offset  0   magic     "EEAS"
        4   version   u16 = 1
        6   count     u16   slot 数量，最多 16
        8   reserved  u32   = 0
       12   slot[0]   60 字节
       72   slot[1]
            ...
            (整张表固定占 1024 字节，其余填零)
     1024   pack_assets.py 生成的镜像中第一个 bank 的起点

slot   +0   offset    u32   相对分区起点的绝对偏移
       +4   length    u32   bank 字节数
       +8   kind      u8    1 = 静态图, 2 = 动画
       +9   flags     u8    = 0
      +10   name      char[48]   UTF-8，末尾补零
      +58   pad       u16
```

- `offset` 从 `storage` 的起点算，已包含目录占用的空间，无需再加 1024。读取时用 `memcpy` 按格式取字段，避免依赖 C 结构体的填充布局和输入指针的对齐。
- 电脑打包时，首个 bank 从 1024 开始，各 bank 按 64 字节对齐。设备通过 BLE 或 USB 追加时，按 4 KiB 擦除扇区分配。删除后可以复用空洞，目录顺序与物理地址顺序可能不同。

## 写入顺序

写入方先把完整的素材 bank 写入 flash，再公布 EEAS 目录。目录能检查槽位范围，无法
验证落在范围内的素材字节是否已写完。固件更新目录时先提交日志镜像，写回 0 号扇区时
最后落地 EEAS magic。

串口烧录工具先作废目录日志，再写入不含 magic 的完整镜像，最后重写包含 magic 的
0 号扇区。串口工具在最后一趟写入中断后需要重新烧录素材镜像。

## 容量

[`svc_assets.c`](../svc/transfer/svc_assets.c) 在传输开始时扣除 EENV 信封的长度，再用 `asset_store_can_fit()` 检查剩余槽位和连续空间。

| 失败原因 | 错误码 | 处理方式 |
|---|---|---|
| 图片和动画合计达到 16 项 | `ESP_ERR_NOT_FINISHED` | 删除任意一项，腾出目录槽位 |
| 没有足够大的连续空间 | `ESP_ERR_NO_MEM` | 比较 bank 大小和 `asset_store_largest_free_block()`，删除合适的素材或减小新素材 |

`asset_store_free_bytes()` 是空闲总量，可能分散在多个空洞中。首页的 [壁纸缓存](../ui/common/ui_wallpaper.c) 只影响同时保留多少张解码结果，不限制目录容量。

## 删除单个素材与 best-fit 回收

`asset_store_delete()` 从目录中移除指定 slot，后续条目前移，再重写目录扇区；
保留的 bank 不搬移。删除留下的空洞可供后续写入复用。删掉最后一项会清空目录扇区，紧凑镜像中与目录共用该扇区的素材字节也会被擦除。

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

## 空目录

含原厂素材的出厂镜像自带目录。新板只烧录固件或执行清空操作后，`storage` 可能没有 EEAS 目录。此时 `asset_store_open()` 返回 `ESP_ERR_NOT_FOUND`，`asset_store_get()` 提供 `count = 0` 的表，页面显示占位内容。
