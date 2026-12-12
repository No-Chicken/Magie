# gif_player

`gif_player` 把 `storage` 分区中的单个 EEGF 素材（bank）解码成 RGB565。图片是一帧，动画有多帧。播放顺序、换图和定时由 [GIF 页面](../ui/pages/gif/ui_page_gif.c) 管理。播放器本身不依赖 LVGL，也不创建任务或定时器。

## 数据流

1. 在电脑上用 `assets.py encode` 生成单个 EEGF 文件。`push` 通过 USB 或 BLE 追加素材，`pack` 则生成带 [EEAS 目录](../asset_store/README.md) 的分区镜像，供 `flash` 使用。
2. 页面按类型和编号查找 `asset_slot_t`。`storage` 的偏移 0 是目录，**传给 `gif_player_open()` 的是 `slot->offset`**。
3. [`gif_bank.c`](gif_bank.c) 映射分区、校验头和帧表，按帧号提供编码数据和显示时长。[`gif_player.c`](gif_player.c) 把一帧解到 PSRAM，页面将缓冲绑定到 LVGL canvas。
4. 定时器每次调用 `gif_player_decode_next()` 后让 canvas 重绘。成功后游标前进，播完一轮自动回到第 0 帧。解码失败时游标留在原帧，当前 GIF 页会暂停定时器。

## 最小用法

下面的函数打开目录中的第一段动画。调用方传入尚未打开的播放器，成功后负责在用完时关闭。

```c
#include "svc_assets.h"
#include "asset_store.h"
#include "gif_player.h"

static esp_err_t open_first_animation(gif_player_t *player)
{
    asset_store_t directory;
    esp_err_t err = svc_assets_directory_get(&directory);
    if (err != ESP_OK) return err;
    const asset_slot_t *slot =
        asset_store_nth_of_kind(&directory, ASSET_KIND_ANIM, 0);
    if (!slot) return ESP_ERR_NOT_FOUND;
    return gif_player_open(player, slot->offset);
}
```

- **首帧**　目录中没有动画时显示占位。打开成功后先调用 `gif_player_decode_next(player, &delay_ms)`。首帧解码失败时直接关闭播放器。成功后用 `lv_canvas_set_buffer()` 绑定 `gif_player_frame_buf(player)`，宽高取 `gif_player_width()`、`gif_player_height()`，格式为 `LV_COLOR_FORMAT_RGB565`。
- **后续帧**　`delay_ms` 表示刚解出的这一帧要显示多久。定时器解出下一帧后调用 `lv_obj_invalidate(canvas)`，缓冲地址在播放器关闭前一直有效。
- **退出**　页面 `destroy()` 先停定时器并清理本页指针。退场动画仍会读取 canvas，因此页面把播放器交给 canvas 的 `LV_EVENT_DELETE` 回调 `player_deleted()` 关闭和释放。

### 播放时序

[`frame_timer_cb()`](../ui/pages/gif/ui_page_gif.c) 在上一个目标时刻上累加当前帧的 `delay_ms`，再减去当前时间得到等待时长。这样每帧的解码耗时不会逐帧累积。落后超过 `GIF_RESYNC_SLACK_US` 时，页面以当前时间重新计时，避免连续追帧。

比较 `gif_player_loop_ms()` 给出的预期时长与一轮实际耗时，两者的比值为 1 时表示原速。`gif_player_last_decode_us()` 单独报告上一帧的解码耗时。

## CMake 依赖

只解码已有偏移的 bank 时，组件依赖 `gif_player` 即可。上面的示例还需要 `svc` 与 `asset_store`。`gif_bank.h` 公开了 `esp_partition_mmap_handle_t`，因此 [CMakeLists.txt](CMakeLists.txt) 把 `esp_partition` 列为公开依赖，把 `esp_timer`、`esp_new_jpeg` 和 `zlib` 列为私有依赖。ESP-IDF 提前展开依赖时还没有 `CONFIG_*` 值。

## 准备素材

在 `esp32/` 下用装有 Pillow 和 NumPy 的 Python 运行。以下三条命令只写电脑上的文件。`encode` 的参数顺序是源文件、输出文件。`pack` 用 `--image` 和 `--anim` 逐个指定素材，两个选项都能重复。

```powershell
python tools/cli/assets.py encode assets/demo/demopic1.png build/photo.bank
python tools/cli/assets.py encode assets/demo/anim.gif build/anim.bank --size 320 --mode crop --format mjpeg --quality 85
python tools/cli/assets.py pack --out build/assets.bin --image assets/demo/demopic1.png --anim assets/demo/anim.gif --anim-size 320
```

`--size N` 输出 N×N 像素，`--mode crop` 等比缩放后居中裁剪，`--mode pad` 用 `--bg` 补边。GIF 的透明区域合成到该底色上，默认白色。MJPEG 编码使用 `optimize=False` 和 `subsampling=2`（4:2:0），见 [`eegf.py`](../../tools/internal/eegf.py)。

写入设备时按目的选择一种方式。追加单个素材前，在设备打开「图片传输」。直接推送源图片或 GIF 时工具会自动编码，推送已编码的动画要指定 `--kind anim`。

```powershell
# 通过 USB 追加单个动画
python tools/cli/assets.py push build/anim.bank --name demo --kind anim --transport usb --port COM11
# 通过已配对的 BLE 追加单张图片
python tools/cli/assets.py push assets/demo/demopic1.png --name sunset --transport ble
```

若要**替换设备上的整套素材**，使用 `python tools/cli/assets.py flash --port COM11 build/assets.bin`。该命令只接受带 EEAS 目录的分区镜像。写入与目录提交顺序见 [asset_store](../asset_store/README.md#写入顺序)。

## bank 格式（version 2）

```
offset  0   magic    "EEGF"
        4   version  u16 = 2
        6   format   u16   1 = MJPEG, 2 = zlib(RGB565LE)
        8   frames   u16
       10   width    u16
       12   height   u16
       14   stride   u16   解码后每行字节数（= width * 2）
       16   max_enc  u32   最大的一帧编码字节数
       20   delays   u16 * frames   毫秒
            offsets  u32 * frames   相对 payload 起点
            lengths  u32 * frames   编码字节数
            (补齐到 64)
            编码帧 0, 1, ... 各自补齐到 64
```

`offsets` 的基准是本 bank 的 payload 起点。帧数为奇数时，`delays` 之后的 u32 表可能没有自然对齐，读取时用 `memcpy`。读取侧检查帧是否越过分区末尾或超过 `max_enc`，完整素材的提交由接收服务负责。

## 解码与性能

- MJPEG 解码器会修改输入，先把只读映射中的帧拷到 `scratch`，再通过 `esp_new_jpeg` 输出 RGB565_LE。`scratch` 按 `max_enc` 分配，优先使用内部 RAM，空间不足时用 PSRAM。
- zlib 路径直接从映射中解压。两条路径都写入按 16 字节对齐的 PSRAM 帧缓冲。
- 排查掉帧时，对照 GIF 页打印的整轮耗时、迟到帧数和平均解码耗时。帧预算由素材自身的 `delay` 决定，评估时要计入 LVGL 绘制和送屏。
