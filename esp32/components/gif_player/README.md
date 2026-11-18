# gif_player

把 flash 里预编码好的动画放到屏幕上。分两层：

| 层 | 文件 | 职责 | 依赖 |
|---|---|---|---|
| 格式层 | `gif_bank.h/.c` | 校验 bank 头、按帧号取出编码字节和它的 delay | 只依赖 `esp_partition` |
| 播放层 | `gif_player.h/.c` | 解一帧到一块 RGB565 缓冲 | + `esp_new_jpeg`、`zlib` |

**两层都不碰 LVGL、不起任务、不装定时器。** 播放层是个纯状态机，「什么时候解下
一帧」由调用方决定 —— 时序策略（按 delay 定时、纠偏、丢帧）留在前端。参考实现
在 `components/ui/pages/gif/ui_page_gif.c`。

格式层单独拆出来是为了将来写蓝牙接收那一侧：它往分区里写 bank，只需要
`gif_bank.h` 一个头文件，不必把解码器和 UI 整条树拖进去。

## 数据流

```
tools/cli/assets.py encode   离线：GIF -> MJPEG bank（PC 上做）
        ↓  tools/cli/assets.py flash
storage 分区 offset 0             flash 里的 bank
        ↓  gif_bank_open()   esp_partition_mmap，零拷贝
mmap 只读地址
        ↓  memcpy 到 scratch      解码器要写输入缓冲，flash 是只读的
内部 RAM scratch
        ↓  jpeg_dec_process()     硬件解码，直接输出 RGB565_LE
PSRAM frame_buf
        ↓  lv_canvas_set_buffer() 绑一次，之后只 invalidate
屏幕
```

解码输出直接是 `JPEG_PIXEL_FORMAT_RGB565_LE`，和面板、LVGL 的格式一致，中间零
转换。

## 最小用法

```c
#include "gif_player.h"

static gif_player_t s_player;
static lv_obj_t    *s_canvas;

/* 1. 打开。ESP_ERR_NOT_FOUND 是正常状态，不是故障 —— 出厂设备就是这样，
      手机还没传过东西。这时候要画占位，别当错误处理。 */
esp_err_t err = gif_player_open(&s_player, 0);
if (err != ESP_OK) {
    draw_placeholder();
    return;
}

/* 2. canvas 绑播放器的帧缓冲。缓冲所有权在 player 手上，close 之前一直有效，
      中途不会重新分配 —— 绑一次就不用再管。
      不要用 lv_image_set_src()：那会走解码器的 open/close 路径，
      而我们手里已经是解好的 RGB565 了。 */
s_canvas = lv_canvas_create(screen);
lv_canvas_set_buffer(s_canvas, gif_player_frame_buf(&s_player),
                     gif_player_width(&s_player),
                     gif_player_height(&s_player),
                     LV_COLOR_FORMAT_RGB565);
lv_obj_center(s_canvas);

/* 3. 每到点解一帧，然后 invalidate。 */
uint16_t delay_ms = 0;
if (gif_player_decode_next(&s_player, &delay_ms) == ESP_OK) {
    lv_obj_invalidate(s_canvas);
    /* delay_ms 是「这一帧」该显示多久，用它安排下一次 */
}

/* 4. 退出时释放。帧缓冲有 200~424 KiB，不释放的话进出几次就把 PSRAM 吃干了。
      定时器必须比 close 更早删掉：它引用 canvas 和 player。 */
gif_player_close(&s_player);
```

`decode_next` 内部会自动回绕到第 0 帧并给 `loops` 加一，所以循环播放不需要调用
方做任何事。`gif_player_rewind()` 只在你想手动从头开始时才需要。

### 定时怎么做才不漂移

基准要是「上一帧的目标时刻 + 这一帧的 delay」，不是「现在 + delay」。后者会把每
帧的处理时间累积成漂移，播十秒就慢出好几帧：

```c
s_target_us += (int64_t)delay_ms * 1000;
int64_t wait_us = s_target_us - esp_timer_get_time();
if (wait_us <= 0) {
    /* 跟不上。落后超过一帧预算就重新对基准，不要试图追 ——
       否则 target 永远落在过去，每帧周期都被压到最小，
       退化成全速播放（「一闪就播完」就是这么来的），比单纯掉速更难看。 */
    if (-wait_us > 40000) s_target_us = esp_timer_get_time();
    lv_timer_set_period(t, 1);
} else {
    uint32_t ms = wait_us / 1000;
    lv_timer_set_period(t, ms ? ms : 1);
}
```

### 判断有没有跟上

`gif_player_loop_ms()` 是这段动画播完一整轮**应该**花的毫秒数。拿它和实测耗时
比就是速度比，1.00 表示原速：

```c
uint32_t want_ms = gif_player_loop_ms(&s_player);
uint32_t got_ms  = (now_us - loop_start_us) / 1000;
/* speed = want_ms / got_ms */
```

`gif_player_last_decode_us()` 给出上一帧的纯解码耗时，用来区分「解码慢」和
「渲染慢」。

日志里打这个比值要用定点：日志走的是不带浮点的 vprintf 路径，`%f` 在有些配置下
打不出来。

## CMakeLists 怎么写

```cmake
idf_component_register(
    SRCS "your_page.c"
    PRIV_REQUIRES gif_player esp_timer)
```

两个已经踩过的坑：

- **`esp_partition` 在 gif_player 里必须是公开 `REQUIRES`**，因为
  `gif_bank_t` 里直接放了一个 `esp_partition_mmap_handle_t`，它从公开头文件
  漏出去了。放 `PRIV_REQUIRES` 的话，任何 `#include "gif_player.h"` 的组件都
  会编不过。
- **不要给 `REQUIRES`/`PRIV_REQUIRES` 加 `CONFIG_*` 守卫。** 这两个列表是在
  ESP-IDF 的早期 requirements 展开阶段（`cmake -P` 脚本模式）求值的，那时
  `CONFIG_*` 还没定义，守卫会静默展开成空。

## 准备素材

正常路径是把 `assets/` 整个目录打成一张带目录的分区镜像 —— 壁纸和动画一起：

```bash
# 1. 打包（在 PC 上跑，需要 PIL + numpy；用 IDF 的 python 就有）
python tools/cli/assets.py pack assets build/assets.bin

# 2. 烧进 storage 分区（两趟写，magic 最后落地，理由见根 README）
python tools/cli/assets.py flash --port COM12 build/assets.bin

# 3. 抹掉素材目录，让设备回到出厂空盘状态（测占位路径用）
python tools/cli/assets.py flash --port COM12 --erase
```

设备已经在跑的时候，单个素材可以走蓝牙加进去，不用重烧整个分区 —— 这是手机图传
走的那条路，也是它的测试替身：

```bash
# 编码（要 PIL，用 ESP-IDF 的 Python）
python tools/cli/assets.py encode assets/demo/demopic1.png build/one.bank
# 推送（要 bleak，用装了它的 Python；板子要停在图片传输页）
python tools/cli/assets.py push build/one.bank --name sunset --kind image
```

分两条命令不是图省事：编码要 PIL、推送要 bleak，这台机器上两个包在不同的解释器
里。而更根本的原因是产品形态本来就这样 —— 编码在手机侧，设备只收已经编好的 bank。
协议细节见根 README「蓝牙素材传输」。

只想单独编一个 bank 拿去压时间的话，编码脚本仍然能单独跑：

```bash
python tools/cli/assets.py encode out.bin src.gif \
    --size 320 --mode crop --format mjpeg --quality 85
```

`--size N` 出的是 N×N。`--mode crop` 保持长宽比缩放后居中裁剪，`--mode pad` 是
缩放后补 `--bg` 底色（默认白）。GIF 的透明区域会合成到 `--bg` 上 —— 页面背景色
必须和它一致，否则原生尺寸居中之后会看到一圈色差。

编码脚本里有两个是实测出来的硬要求，别改：`optimize=False`（esp_new_jpeg 不接受
PIL 优化过的霍夫曼表，会报 `JPEG_ERR_INVALID_PARAM`）和 `subsampling=2`（4:2:0，
色度子采样是解码时间的主要杠杆）。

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

帧长可变，所以必须有 offsets 表 —— 定长格式靠乘法定位，表达不了这个。`max_enc`
的意义是播放侧可以一次性分配好 scratch，播放中永不 malloc。

读头字段要用 memcpy 逐个取，不能往结构体上强转：mmap 出来的地址不保证满足 u32
的自然对齐，而格式是紧凑的（u16 后面紧跟 u32），直接解引用未对齐的结构指针会产生未定义行为。

## 素材目录格式（EEAS）

不在这个组件里 —— 「分区里有哪些素材」由 [components/asset_store/](../asset_store)
回答，格式、容量上限、magic 最后写的原子性约定都写在那份 README 里。

这里只需要知道一件事：`asset_slot_t.offset` 是分区内绝对偏移，可以直接喂给
`gif_bank_open()`。

## 性能预算

历史设备实测（S31 尚待测量；ESP32-S3R8 @240MHz，466×466 AMOLED，QSPI 4 线 80MHz，LVGL PARTIAL）：

| 尺寸 | 纯解码 | 渲染 p50 | 合计 | 25 fps（40 ms）预算 |
|---|---|---|---|---|
| 466² MJPEG 4:2:0 | 37.4 ms | 20.2 ms | 57.6 ms | 超 44% |
| 336² MJPEG 4:2:0 | 17.3 ms | 11.3 ms | 28.6 ms | 余 11.4 ms |

实测的分档播放印证了这个算术：466² 的 speed=0.727、100% 帧迟到；336² 的
speed=1.000、迟到率 0.6%。

要不要撑得住取决于**素材自己的 delay**，不是绝对的尺寸上限：delay 60~70 ms 的
素材在 466² 下预算是 60 ms，可能装得下；delay 40 ms 的装不下。而且解码时间和
每帧编码字节数相关，不只跟像素数相关 —— 同尺寸下 45 KiB/帧 的素材会明显慢于
12 KiB/帧 的。**换素材就要重新量，别按像素数外推。**

两个结构选择也是实测结论，不是偏好：

- **不开搬运任务、不做双缓冲。** 量过：搬运任务 + PSRAM 双缓冲让 466² 从
  37.5 掉到 28.1 fps（240² 从 134 掉到 104.7），而搬运任务本身的 wait 只有
  3 µs —— 它闲得很，掉的是 flash 和 PSRAM 共用 MSPI 总线的争抢。
- **scratch 优先内部 RAM。** JPEG 解码器会反复随机回读输入缓冲，放 PSRAM 的话
  访问延迟直接算进解码时间。装不下会告警并退回 PSRAM：能跑，只是慢。
- 帧缓冲必须 PSRAM（320² 是 200 KiB，466² 是 424 KiB；内部 RAM 最大连续块实测
  只有 ~38 KiB），且 16 字节对齐 —— 这是 `esp_jpeg_dec.h` 对 outbuf 的硬要求，
  不对齐的表现是 `JPEG_ERR_INVALID_PARAM`。

播放页上除长按退出之外没有任何交互控件，就是从这个预算倒推的：320² 一帧占
28 ms，40 ms 预算只剩 12 ms 给触摸和其它 timer，放不下第二个会重绘的东西。

## 接蓝牙时必须处理的两件事

1. **magic 留到最后才写**，两层都要：bank 的 `"EEGF"` 和目录的 `"EEAS"`。
   `gif_bank_open()` 只能挡住「头都没写完」的 bank，挡不住「头完整、payload
   残缺」的 —— 残缺的部分仍在分区范围内，校验看不出来。写入侧先写 payload、
   最后写 magic，是唯一可靠的办法。串口侧的 `tools/internal/flash_assets.py` 已经这么做
   （分两趟写），蓝牙侧照抄这个顺序。
2. **storage 分区的 subtype 是 `spiffs`，但我们当裸区用。** 今天没有别的东西
   挂它，但将来谁挂一次 SPIFFS 就会把素材抹掉。改分区表要整片重刷，所以现在
   没动。
3. **目录表是定长的，改一个 slot 要重写整张表。** 16 个 slot 的上限和「删中间
   一个要把后面全搬一遍」都是这个格式的直接后果。逐个增删成为常规操作的时候，
   该换的是文件系统，不是给这张表打补丁 —— 判据写在根 README 的「后续要做的框架
   改动」里。
