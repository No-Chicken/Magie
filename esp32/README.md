# EEBadge — ESP32-S3 固件

基于 **Waveshare ESP32-S3-Touch-AMOLED-1.75** 硬件的 LVGL 应用骨架。分层清晰、自主可控，**不依赖 Waveshare 的整块 BSP**——板级代码自己写，屏驱用 Espressif 官方组件，触摸驱动本地维护。多任务、i18n 多语言、多板/多芯片可移植。

TinyRT 外部应用入口为“应用大厅”：点击 `+` 开启蓝牙接收，电脑运行 `python tools/apps_push.py path/to/app.trpkg` 安装签名包，返回大厅后点击运行。`tinyrt-sdk` 提供 Bird 与 Wave 两款独立应用，设备交付默认使用匹配目标的 AOT 包，并检查 `selected_backend=2`、`fallback_reason=0`；`tinyrt` 与 `tinyrt-sdk` 使用固定提交的 submodule。当前采用专用包库与 ESP-IDF NVS 状态存储，尚无通用应用文件系统。配置、容量、测试和当前边界见 [应用大厅说明](tools/APPS_TESTING.md)。

ESP32-S3 AOT 配置使用固定上游源码自建工具链，要求内存/栈边界与循环终止检查，并按目标、兼容 ID 和签名授权选择后端。计量解释器用于兼容性与诊断。0.0.2 增加原生批量绘制、驻留纹理/调色板和显式变化区域，Guest 可提交完整几何而省去整帧像素合成及放大。0.0.3 回收音频 codec/I2S，Canvas CPU 条带优先 16/8 行。固件 0.0.4 默认对支持的独立原生帧启用双缓冲直通：借用 LVGL 原内部 SRAM DMA 双缓冲，交替绘制和传输，裁剪圆屏条带与横向变化区域；结束时等待 DMA 后归还。其余场景回退 PSRAM Canvas/LVGL。S31 硬件加速尚未实现或验证，AOT 需要按芯片目标重新构建。图形限制见 [绘制契约](tinyrt/specs/graphics-raster-v1.md)。固件 profile、可信打包和干净开发镜像见 [交付说明](tools/TINYRT_DEVELOPER_RELEASE.md)，此前实机数据见 [验证记录](tools/TINYRT_VALIDATION_20261001.md)。

开发 SDK 使用 **ESP-IDF v6.1**，当前目标仍是 `esp32s3` / `eebadge_v1`。本机 SDK 位于 `C:/esp/v6.1/esp-idf`，通过 EIM 安装；旧 `C:/esp/v6.0.2/esp-idf` 保留用于回退。构建继续使用工程本地 `build_utf8.bat build`，产物为 `build/eebadge.bin`。0.0.2 图形与两款 AOT 游戏的板上结果及限制见 [初轮验证记录](tools/TINYRT_GFX_VALIDATION_20261005.md)；0.0.3 的内存回收、40×40 对照和直通送屏实验见 [后续复核](tools/TINYRT_GFX_FOLLOWUP_20261005.md)；0.0.4 双缓冲直通与同固件对照见 [异步送屏验证](tools/TINYRT_GFX_ASYNC_20261005.md)。

## 硬件规格

| 项目 | 参数 |
|------|------|
| MCU | ESP32-S3**R8**（八线 PSRAM 8MB，W25Q128 Flash 16MB，240MHz） |
| 屏幕 | 1.75" AMOLED，466×466，控制器 **CO5300**，QSPI 接口，RGB565 |
| 触摸 | 电容触摸，控制器 **CST820**，I2C（用 CST816S 驱动，寄存器兼容） |
| PMIC | **AXP2101**（电量/充电/VBUS/关机） |
| IMU | **QMI8658A**（6 轴，INT 未接线，只能轮询） |
| RTC | **PCF8563**（INT 未接线，闹钟不能唤醒系统） |
| 音频 | **ES8311** codec + **NS4150B** 功放 + 板载模拟 MIC，I2S 全双工（收发共用 BCLK/WS，所以两个方向必须同一套格式） |
| 其它 | BL24C02 EEPROM；用户键 SW1→GPIO0（低有效）；电源键 SW2→GPIO3 读取支路当前不导通，待换 MOS 管（见下） |

microSD 的网络在原理图上存在，但标注了「IO 不够」且没有分配 GPIO，所以没做。

引脚/几何/控制器定义在**板级 profile** [components/bsp_eebadge/boards/eebadge_v1/board.h](components/bsp_eebadge/boards/eebadge_v1/board.h)（不再散落在公共头文件里）：

```
I2C:   SDA=18  SCL=17  (port 0, 400kHz)   六个器件共用这一条总线
       touch 0x15  PMIC 0x34  codec 0x18  EEPROM 0x50  RTC 0x51  IMU 0x6B
LCD:   QSPI SPI2_HOST  CS=15 PCLK=12 D0~3=14/13/10/11 RST=16 TE=9
Touch: RST=38  INT=21   (复用上面的 I2C 总线)
I2S:   MCLK=4 BCLK=8 WS=6 DIN=7 DOUT=5   PA_CTRL=1
按键:  SW1=GPIO0（低有效，硬件 RC 消抖）
       SW2=GPIO3（高有效）。长按开关机由 PMIC 硬件执行，与固件无关，始终有效。
       固件读取支路当前不导通：PMIC_PWRON 静态只有 0.98V，低于 2N7002 的栅极阈值，
       Q1 不导通，GPIO3 恒低。换一颗 Vgs(th) 更低的 MOS 管即可解决。
       BOARD_HAS_BUTTON_POWER=1，BSP 侧代码已就绪（与 SW1 共用同一套逻辑）。
       PMIC_IRQ=45（已接线，当前用轮询，见 board.h）
```

## 架构分层

```
┌────────────────────────────────────────────────────────┐
│ ui / app / app_bridge   与芯片、引脚、能力无关            │  永不随板子变
├────────────────────────────────────────────────────────┤
│ svc（业务服务层：拥有设置项状态）                          │
├────────────────────────────────────────────────────────┤
│ bsp_eebadge（公共 API）  稳定接口，各板一致              │
│   └ boards/<board>/board.h   引脚 + 几何 + 装配的控制器   │
│   └ 能力门控实现  #if CONFIG_SPIRAM / _EEBADGE_HAS_TOUCH │
├────────────────────────────────────────────────────────┤
│ Kconfig    板子选择 + 能力标志                            │
├────────────────────────────────────────────────────────┤
│ sdkconfig.defaults[.target]  芯片 + PSRAM + cache        │
│ partitions/*.csv             flash 容量布局              │
└────────────────────────────────────────────────────────┘
```

组件依赖（无环）：`main → {ui, app, svc, bsp_eebadge, app_bridge, asset_store}`；`ui → {bsp_eebadge(仅 display_lock/unlock), app_bridge, svc, lvgl}` + 私有 `{gif_player, asset_store}`；`app → app_bridge` + 私有 `{bsp_eebadge, esp_timer, svc}`（通过 `svc_power` 读取低电量策略阈值）；`svc → asset_store` + 私有 `{bsp_eebadge, nvs_flash, esp_timer, ble_ota, app_update, app_bridge}`（`svc` 刻意**不依赖 lvgl**；`app_bridge` 那条是 `svc_assets` 广播 `APP_EVT_ASSETS_CHANGED` 用的，不成环因为 app_bridge 是叶子）；`gif_player → asset_store` 之外还有 `{esp_partition, esp_new_jpeg, zlib}`；`app_bridge` 和 `asset_store` 都是叶子。**ui 与 app 互不依赖**，靠 app_bridge 解耦。

素材那两层是相邻而非从属的关系，这是有意的：`asset_store` 回答「分区里有几个素材、各自在哪」，`gif_player` 回答「offset 处那个 bank 怎么解」。分开的实际收益在写入侧 —— 蓝牙接收只需要目录、完全不需要解码器，合在一起会让一个只管收字节的模块被迫拖进 `esp_new_jpeg` + `zlib`。壁纸能走 `gif_player` 的解码路径是**格式**复用（静态图就是 `frames = 1` 的 bank），不构成职责归属。

铁律：**bsp_eebadge 公共 API 之上的任何代码，都不许知道芯片型号、PSRAM 大小或引脚号。**

## 边界：谁能碰硬件，数据往哪边走

上面的依赖图说的是「谁可以 include 谁」，不等于「谁应该做什么」。加一个外设时真正会走错的是后者，所以规则单独列在这里。

### R1 — 谁能调 BSP

| 层 | 能调什么 | 为什么 |
|---|---|---|
| `main` | init 类（`bsp_display_start()`…） | 开机顺序只有它知道 |
| `svc` | 设置类（`bsp_display_brightness_set()`、`bsp_audio_set_volume()`…） | 它是硬件设置的持有者 |
| `app` | 读取类（`bsp_imu_read()`、`bsp_pmic_get_status()`…） | 它是硬件数据的采集者 |
| `ui` | **只有** `bsp_display_lock()` / `bsp_display_unlock()` | 见 [components/ui/README.md](components/ui/README.md) 硬性限制第 1 条 |

### R2 — 方向决定路线

| 方向 | 语义 | 路线 | 本项目的例子 |
|---|---|---|---|
| UI → 硬件 | **设置**（有当前值，用户会改） | ui 同步调 `svc_*`，svc 内部调 bsp | 亮度、音量 |
| UI → 硬件 | **一次性动作** | 同上 | `svc_power_off()` |
| 硬件 → UI | **每个值都要送到**的数值 | app 任务读 bsp → `app_ui_post()` 队列 | 传输进度条（目前无生产者，通路留着） |
| 硬件 → UI | **只要最新一个**的连续数据 | app 任务读 bsp → `app_snapshot_*_publish()` 覆盖写，消费者自己按需取 | IMU 姿态（重力球等游戏）、电量百分比 |
| 硬件 → UI | **离散状态变化** | app 读 bsp → `app_event_post()` 广播 | 插拔充电器、按键短按/双击/长按、摇一摇 |
| UI → 硬件 | **按需读一次完整状态** | ui 同步调 `svc_*_get()` | `svc_power_battery_get()`：电压 mV、充电阶段 |
| 硬件 → 所有人 | **系统设施** | bsp 在 init 时装进标准库，之后谁都直接用 | RTC：`bsp_rtc_init()` 已 `settimeofday()`，用标准 `time()` 即可 |

第 3、4 行的区别是这套通信机制里最容易搞错的一处，判据是**漏掉一个中间值算不算出错**：传输进度漏掉几个值，进度条会卡顿甚至倒退，所以走队列；而游戏要的是「我这一帧画的时候板子朝哪」，上一帧的姿态漏掉了完全无所谓——这种数据走队列反而是错的，62 Hz 的生产者会把 16 格的队列冲垮，消费者拿到的是一批过期样本，动画看起来像在追赶。

**电量原先在队列里，后来移到了快照**，因为它其实是"只要最新一个"：状态栏画的是"现在"，三次轮询前的百分比没有任何消费者想补看。这是这条判据的一个实例，不是例外。

快照和 svc get 都是"消费者决定时机"，区别再问一层：**已经有任务在持续读它了吗？** 有 → 快照（复用那次 I2C，读的是内存，可以每帧调）。没有 → svc get（调用时才读，成本由调用方承担，**不能**放进每帧跑的回调）。

最后一行值得特别注意：**不是每个外设都需要一个 svc API**。时间已经进了系统时钟，为了「符合分层」再造一个 `svc_time_get()` 只是多一层无意义的转发。

### R3 — 该归 svc 还是 app？判据是「真值在谁手里」

- 真值在**用户意图**里、掉电要记住 → **`svc`**：持有状态、写 NVS、防抖。
- 真值在**硬件**里、每次都得重新读 → **`app`**：只搬运，不持有。

两条推论，违反了就是走错了层：

1. **`svc` 的 getter 只读自己的变量，永远不发 I2C。** `svc_settings_brightness_get()` 返回的是内存里的 `s_brightness`，不是去问屏幕。
2. **`app` 不持有状态，读完立刻发走。** 想在 app 里缓存电量「省点 I2C」的时候要停一下——那说明这个值其实该有个所有者，先想清楚是谁。

### R4 — 禁令

1. **UI 不许 poll `svc` 来拿会自己变的数据。** 那等于把 I2C 读搬进了 LVGL 任务，撞上 ui/README 硬性限制第 5 条（`build()` 里不做耗时操作）。会变的数据一律等 app 推过来。
2. **`app` 不许直接调 UI 函数**，只能走 `app_bridge`（`ui` 与 `app` 互不依赖是靠这个维持的）。
3. **任何层都不许绕过 BSP 直接碰 `i2c_master_*` / `gpio_*` / `i2s_*`。** 共享 I2C 总线的句柄故意是 BSP 私有的（`bsp_private.h`），六个器件挂在同一条总线上，谁都自己开一个 bus 就会冲突。
4. ~~**`svc` 不依赖 `app_bridge`**~~ —— **这条已解除**：`svc_assets` 现在广播 `APP_EVT_ASSETS_CHANGED`（素材是在 BLE 任务里收完的，只有它知道目录变了，而首页必须丢掉解码缓存）。解除时按原定条件确认过不成环：`app_bridge` 只依赖 `esp_event` / `esp_timer`，不认识 `svc`。依赖边写在 `PRIV_REQUIRES` 里，因为它不出现在 svc 的任何公共头中。<br>仍然成立的是更强的那一条：**`svc` 不依赖 `lvgl`**。广播出去之后谁去动 widget、要不要取显示锁，都是 `ui.c` 的事。

### 新增一个外设时按什么顺序做

1. `boards/<board>/board.h`：加引脚 + `BOARD_HAS_<PART>` 开关。
2. `components/bsp_eebadge/bsp_<part>.c`：一个外设一个文件，挂在 `bsp_priv_i2c_bus()` 上，不新建总线。芯片未装配（`BOARD_HAS_*` 为 0）时返回 `ESP_ERR_NOT_SUPPORTED`，而不是编译失败——别的板型 profile 才不用改代码。
3. `include/bsp_<part>.h`：一个外设一个头文件，与实现文件一一对应，只放板级无关的 API（不漏引脚、不漏地址、不漏第三方驱动的类型）。自己带齐自己要的 include，别指望汇总入口帮你带。然后在 `include/bsp_eebadge.h` 那个汇总入口里加一行 include。
4. 按 R2 决定上层怎么接：设置类 → 加 `svc` API；数据类 → 加 `app` 任务；系统设施类 → 什么都不用加。

## 驱动策略

| 部件 | 来源 |
|------|------|
| CO5300 屏 | `espressif/esp_lcd_co5300`（官方 registry） |
| CST820 触摸 | `espressif/esp_lcd_touch_cst816s`（官方，寄存器兼容 CST820） |
| LVGL 对接 | `espressif/esp_lvgl_adapter`（官方） |
| QMI8658A IMU | `waveshare/qmi8658`（纯 C，收 `i2c_master_bus_handle_t`，能用我们的共享总线） |
| ES8311 codec | `espressif/esp_codec_dev`（官方；独立的 `espressif/es8311` 排除，它用 legacy `driver/i2c.h`，和我们的新驱动总线冲突） |
| AXP2101 PMIC | `cube32esp/xpowerslib`（XPowersLib 的第三方搬运；作者本人无 registry namespace。逐字节比对过上游 master，`src/` 只差一行，见 board.h 里 `BOARD_PMIC_IRQ_GPIO` 的注释） |
| PCF8563 RTC | **本地手写** [components/pcf8563/](components/pcf8563/)（registry 里的都不可用：`esp-idf-lib/pcf8563` 依赖 legacy i2cdev；`zorxx/rtci2c` 自建总线且 PCF8563 在它枚举里是注释掉的） |
| 板级 glue | 自写 `bsp_eebadge` |

BSP 内部一个外设一个文件：`bsp_display.c` / `bsp_imu.c` / `bsp_rtc.c` / `bsp_audio.c` / `bsp_pmic.cpp` / `bsp_button.c`，外加 `bsp_i2c.c`（六个器件共用的那条总线，谁先 init 谁负责拉起来）。头文件同样一一对应：`include/bsp_display.h` / `bsp_imu.h` / …，而 `include/bsp_eebadge.h` 只是把它们汇总起来的入口，自己不声明任何东西。

**用的时候 include 具体那个，不要 include 汇总入口**（现状：只有 `main.c` 用汇总入口，因为它确实要起好几个外设）。这不是风格洁癖：`bsp_display.h` 是唯一会拉进 LVGL 的那个，所以 `svc_power.c` 只 include `bsp_pmic.h`，LVGL 就不会进它的翻译单元——少一大堆头文件、少一份重编译依赖。`bsp_pmic.cpp` 是本工程唯一的 C++ 源文件——XPowersLib 是 C++ 模板库，用一层 `extern "C"` 薄壳把它包成 C API。

## 多任务通信（关键）

LVGL **不是线程安全**的：同一时刻只能一个任务碰它。`esp_lvgl_adapter` 跑了一个专属 LVGL 任务，并提供 `bsp_display_lock/unlock`。据此本工程用**三通道混合**（都封装在 `app_bridge`）：

> `app_bridge` 早先叫 `app_events`，改名是因为三条通道里只有一条真的是事件——队列和快照都不是，旧名字会让人以为查询式的 `app_snapshot_motion_get()` 放错了地方。它的职责是「`app` 与 `ui` 都要认识、但两者互不认识」的那一层，不限于事件。
>
> 快照通道的函数一律叫 `app_snapshot_*`，为的是让调用处一眼看出「取 app 已经有的最新值」，不会和 `svc_*`（UI 请服务层做事、可能落到硬件）搞混。两者形状像但方向不同：`svc` 是向下穿层调用，快照是数据向上流。

**通道 1 — 队列（业务→UI，每个中间值都要送到，无锁）**
业务任务 `app_ui_post()` 塞数据进队列；UI 侧一个 `lv_timer` 周期抽干并更新界面。timer 回调**跑在 LVGL 任务内**，所以更新 widget **不用加锁**。

**目前没有生产者**，`ui.c` 的 `ui_poll_timer` 现在只读快照、不抽队列。电量原先在这条通道上，移去快照了（理由见 R2）。通道留着是因为它服务的那类数据是真实存在的，第一个用到的场景不该再从零搭一遍管子。判据：**消费者跳过一个中间值，会不会出错？** 会 → 队列（传输进度跳过会让进度条倒退；日志/聊天行漏一条就是内容丢了）。不会 → 走错了通道。

下面是第一个生产者接进来之后的样子（`transfer_progress` 还不存在，见紧随其后的说明）：

```c
// 业务任务：只塞数据，不碰 LVGL
app_ui_msg_t m = { .transfer_progress = p }; app_ui_post(&m);
// ui.c 的 lv_timer 回调（LVGL 上下文，无需锁）
while (app_ui_receive(&m, 0) == ESP_OK) ui_page_xxx_set_progress(m.transfer_progress);
```

> `app_ui_msg_t` 现在只有一个占位成员（C 不允许空结构体）。第一个真实生产者应该把它删掉，同时改成 tagged union —— 见下面 TODO。

**通道 2 — esp_event（系统级/广播事件）**
如切语言、按键短按/双击/长按、摇一摇、低电量、BLE 连接等。`app_event_post()` 广播，handler 在 **event loop 任务**里跑——**不是** LVGL 任务，所以 handler 里碰 LVGL **必须**先 `bsp_display_lock()`：

```c
static void on_app_event(void *a, esp_event_base_t b, int32_t id, void *d) {
    // app_event_id_t -> ui_notify_id_t 的映射只在这一处，页面因此不必知道
    // 通知是从 esp_event 来的。
    bsp_display_lock(0xFFFFFFFF);   // handler 不在 LVGL 任务，必须加锁
    lv_lib_pm_notify(notify_id, d);
    bsp_display_unlock();
}
```

**通道 3 — 最新值快照（连续变化的数据，只要最新一个）**
生产者 `app_snapshot_*_publish()` 覆盖写，消费者 `app_snapshot_*_get()` 在**自己需要的时刻**读。没有队列、没有积压、生产者永不阻塞：

```c
// task_imu.c，62 Hz：每个样本都覆盖上一个
app_snapshot_motion_publish(&(app_motion_t){ .accel_x = ..., .timestamp_ms = t });
// 游戏页面的 lv_timer（LVGL 上下文）：画一帧就取一次当前姿态
app_motion_t m;
if (app_snapshot_motion_get(&m) == ESP_OK) ball_apply_tilt(m.accel_x, m.accel_y);

// 电量同理，只是生产者慢得多（task_pmic.c，5 s 一次）
app_battery_t b;
if (app_snapshot_battery_get(&b) == ESP_OK) ui_page_home_panel_set_battery(b.percent);
```

为什么不能用通道 1 代替：队列 16 格、UI 每 50 ms 抽一次（20 Hz），而 IMU 是 62 Hz，生产者比消费者快 3 倍 —— 队列必然满，`app_ui_post()` 开始丢包，而且消费者拿到的是一批**过期**样本。**真正的问题不是丢数据，是消费者在追赶积压**：队列是 FIFO，画第 N 帧时读到的是几百毫秒前的姿态，而且延迟随运行时间累积。反过来想，丢掉的那些采样有价值吗？没有——画一帧只需要「现在朝哪」。队列在为你保存你不想要的东西，代价是延迟。

也不能用 svc get 代替：那会把一次 I2C 读搬进 LVGL 渲染线程，而这条总线上还挂着触摸控制器，掉帧的同时触摸也变迟钝。而且 IMU 任务已经在以 62 Hz 读了，再让 UI 独立去读是重复劳动。快照读的是内存里的结构体，加一把只持有结构体拷贝时长的锁——所以每帧调是免费的。

首次采样落地前返回 `ESP_ERR_NOT_FOUND`，这是正常状态而不是故障，UI 应该什么都不画而不是画 0%。电量另有一个 `percent == -1`，表示没装电池、只靠 USB 供电——同样是合法状态，`ui_page_home_panel.c` 把它画成 `--`。生产者不过滤它：这个值消费者必须能和"还没读到"区分开，在源头吞掉只会让消费者永远等一个不会来的数。

> 锁是必要的：`app_motion_t` 28 字节，没锁的话读者可能拿到半个旧采样加半个新采样——一个从未存在过的加速度向量，对倾斜控制来说读起来就是一次抖动。两个快照共用一把锁，因为各自只持有一次结构体拷贝的时长，争用测不出来，而两把锁只是多两个地方会写错。

**这里 UI 不是在调用 app**。`ui` 和 `app` 确实互不依赖，但 `app_snapshot_motion_get()` 不属于 `app`，它属于 `app_bridge` —— 而 `app_bridge` 是**两边都依赖的叶子组件**（`components/ui/CMakeLists.txt` 已经 `REQUIRES ... app_bridge`，`components/app/CMakeLists.txt` 同样）。所以重力球页面取数据的依赖边是：

```
ui ──> app_bridge <── app          没有 ui ──> app 这条边
     （快照/队列/广播都在这里）
```

这也是快照 API 放在 `app_bridge` 而不是单独开一个 `app_imu` 模块的原因：一旦 `app_snapshot_motion_get()` 挪进 `app`，页面调用它就变成 `ui → app`，直接违反 R4 第 2 条。`app_bridge` 存在的意义正是**当那个双方都认识、但双方互不认识的中间层**：它只依赖 `esp_event` / freertos，不碰 LVGL 也不碰 BSP，所以谁依赖它都不会成环。判断新接口该放哪，问一句「加上这条依赖边之后，画个箭头图还是不是无环的」就够了。

选择准则（这是上面 R2 表格的同一件事，从通信机制那一侧看），一句话概括是**看谁决定时机**：

- 生产者决定时机、每个中间值都要送到 → **队列**
- 生产者决定时机、离散的状态刚刚变了 → **广播**
- 消费者决定时机、已经有任务在持续读 → **快照**（读内存，可以每帧调）
- 消费者决定时机、没人在持续读 → **svc get**（调用时才读硬件，**不能**每帧调）

页面 `build()` 里要读「当前值」只能用最后两种：队列是单向的，读不回来（见 `ui_page_home_panel.c` 里 `svc_settings_brightness_get()` 的用法）。同步调 svc 为什么安全：`esp_lvgl_adapter` 的锁是递归的（`xSemaphoreCreateRecursiveMutex`），从已持锁的 LVGL 回调（比如滑块的 `VALUE_CHANGED` 事件）里再调 svc、svc 内部再取一次显示锁，不会死锁。

## 菜单功能

当前主线保留 **主图（图库） → 设置 → 游戏 → 升级与传图（BLE/USB）** 四项循环菜单。设置包含版本、语言、传输通道、交互和恢复设置；游戏入口为应用大厅；天气、番茄钟、Codex 额度的页面、服务及专属测试已删除，旧全局设置调试页也已移除。

图库的壁纸、GIF、素材删除，以及蓝牙固件升级和素材接收保持原有实现；Home 快捷栏的亮度、音量、蓝牙及关机不变。语言服务、翻译表和四字号字体保留，便于后续设置页设计；菜单当前不提供切换语言按钮。

UI 继续使用 MenuHost/View 和既有字体角色，不引入新页面框架。普通子页上滑返回菜单，KEY 返回一级；蓝牙接收页的手势/按键保护保持不变。主机回归说明见 `tools/ui_tests/README.md`。

Windows 仿真入口位于 `C:/projects/program/lv_sim_win`，使用同一套生产 UI 源码与独立平台服务桩；说明见 `tools/simulator/README.md`。S31 迁移评估见仓库 `docs/reports/2026-09-25-s31-platform-review.md`。

## i18n 多语言

词条的唯一数据源是 [components/ui/i18n/strings.csv](components/ui/i18n/strings.csv)：**一行一个键，一列一种语言**（现有 `en` / `zh` / `ja`）。构建时 [i18n/gen_i18n.py](components/ui/i18n/gen_i18n.py) 由它生成 `common/lv_i18n.h`/`.c`（`[语言][键]` 二维表 + `_(KEY)` 宏）。这两个生成文件**不进 git**（见 `components/ui/.gitignore`），别手动改——下次构建就会被覆盖。

运行时行为不变：`lv_i18n_set_lang()` 切语言并广播 `APP_EVT_LANG_CHANGED`，UI 收到后 `lv_lib_pm_notify(UI_NOTIFY_LANG_CHANGED, ...)` 触发当前页的 `on_notify`（通常一行 `ui_retranslate(lv_screen_active())`）。

- **新增词条**：`strings.csv` 加一行，填满每一列。不用碰任何 `.c`/`.h`。
- **新增语言**：表头加一列，把每一行对应格子填上。**漏填直接构建失败**，不会留到运行时才发现是空字符串。

键是编译期枚举（`LV_I18N_<KEY>`），改名/删键会在编译期报错而不是运行时静默失效。想让编辑器立刻认出新枚举，可以手动跑一次生成器：

```bash
cd components/ui && python i18n/gen_i18n.py i18n/strings.csv common
```

## 字体子集与 Flash 占用

文字统一使用 Noto Sans Medium（500），通过 `lv_font_conv` 生成 ASCII 和 `strings.csv` 实际使用的汉字、假名、韩文子集。SC 提供汉字/假名，KR 提供韩文；所有语言自称都在字库内。角色映射位于 [ui_fonts.c](components/ui/fonts/ui_fonts.c)：

| 字体 | 角色 |
|------|------|
| `font_cjk_18.c` | CAPTION |
| `font_cjk_24.c` | BODY |
| `font_cjk_28.c` | MENU_ITEM |
| `font_cjk_36.c` | TITLE |
| `font_cjk_48.c` | MENU_TITLE |

修改词条后，**18/24/28/36/48 五个字号必须同批重新生成**，否则即使编译通过，也可能在设备上缺字。Montserrat 仅供 `UI_NO_CJK_FONT` 构建回退；默认固件与 Windows 仿真使用同一批 Noto 字体。字体体积随字数和字号平方增长，不使用整套 CJK 字库。Noto 采用 SIL OFL，许可保留在 `components/ui/fonts/Noto-OFL.txt`。

从工程根目录运行，脚本直接读取 CSV 中所有语言，无需手工维护字符清单：

```powershell
python tools/prepare_noto_font.py C:/Windows/Fonts/NotoSansSC-VF.ttf build/ui-fonts/NotoSansSC-Medium.ttf
powershell -ExecutionPolicy Bypass -File tools/generate_ui_fonts.ps1 -KoreanFont C:/fonts/NotoSansCJKkr-Medium.otf
# 可选：传入本机已安装的 lv_font_conv.js 避免 npx 下载
# -Converter "C:/path/to/lv_font_conv/lv_font_conv.js"
# 可选：同时生成设置 28/48/60 px 图标，以及菜单/传输 96 px 图标
# -IconFont "C:/projects/SquareLine_Projects/Ebadge/assets/iconfont.ttf"
```

准备脚本需要 Python `fontTools`，先按 CSV 裁剪再将可变字体实例化为 500 字重，不能直接拿可变字体默认细字重导出。韩文字体使用官方 Noto Sans CJK KR Medium OTF（路径按本机调整）；静态 SC 字体可用 `-TextFont` 覆盖。转换器固定 `lv_font_conv@1.5.3`。原有 iconfont 32/36/48/128 保留，新设置图标另存 `ui_font_settings28/48/60.c`，不会覆盖旧码点。

五份文字字体仍用未压缩 4bpp（`--no-compress`，`CONFIG_LV_USE_FONT_COMPRESSED` 关闭）。旧压缩字体曾有板上花屏反馈，本轮不恢复压缩。2026-09-26 Noto 更换已通过桌面字形覆盖、截图和固件编译，硬件显示仍待验收。

三页改为黑白原生控件后，继续使用 main 未压缩四字号字体和 3 MiB OTA 槽。最终镜像大小与验证结果见 docs/reports/2026-09-07-main-monochrome-merge.md；增加字号、词条或图片前应重新检查构建余量。

## 构建 / 烧录

> ⚠️ 这块板是 ESP32-**S3**。首次务必先 `set-target`，否则默认成 esp32、目标不匹配导致依赖解析失败。

```bash
cd EEBadge/esp32
idf.py set-target esp32s3     # 首次必须，触发依赖下载

# 首次构建前先生成签名私钥，否则构建失败（见「Flash 分区与 OTA」）
espsecure.py generate_signing_key --version 2 --scheme rsa3072 secure_boot_signing_key.pem

idf.py build
idf.py -p <PORT> erase-flash  # 分区表变过之后必须：旧 otadata 指向已不存在的偏移
idf.py -p <PORT> flash monitor
```

上电流程：开机页 "EEBadge" 淡入 → 主页（下拉抽屉里的电量数字来自 PMIC 真实读数，每 5 s 刷新，验证快照通道）→ 抽屉里拖滑条实时调背光、按关机键真断电。设置页包含版本信息、语言、传输通道、交互设置、锁屏时间、充电屏保、恢复设置，支持上下滚动。版本行下方显示固件版本，点击查看固件、TinyRT、SDK、ESP-IDF、LVGL 五项模块版本，不包含游戏子应用。传输通道选择 BLE 或 USB，保存成功后生效；接收中拒绝更改，恢复设置默认 BLE。支持 en/zh/ja/ko；左右滑逐级返回，顶部横杠下拉 Home。恢复设置同步保存亮度 100、音量 50、语言 en 和默认交互映射，不删除素材；设置存储为 NVS。版本单源为 `VERSION`、`tinyrt/VERSION`、`tinyrt-sdk/VERSION`（当前源码固件 0.0.5、SDK 0.0.4、core 0.0.3）；CMake 生成设备模块版本定义，UI 与 BLE/USB 设备查询共用 `svc_device_info_get()`。SDK 字段表示随设备固件构建的 SDK 版本。

### 用户操作

单击屏幕和单按 KEY 不执行删除等危险动作。KEY 指用户键 SW1，SW2 的长按开关机仍由 PMIC 硬件执行。

| 操作 | 行为 | 生效范围 |
|---|---|---|
| 左右滑动展示屏幕 | 切换同类素材 | Home 切图片，GIF 页切动画 |
| 长按展示屏幕 | 图片 / GIF 模式互相切换 | 纯展示状态，不在菜单或删除模式内 |
| KEY 单按 | 返回一层 / 取消 | 先退出删除模式，再退菜单子页、收起抽屉，最后退全局页面；Home 无跳转 |
| KEY 双击 | 打开素材删除模式 | 仅图片 / GIF 展示页 |
| KEY 长按 | 锁定 / 解锁触控 | **仅纯 Home**：抽屉收起且停稳、没有删除面板或其他弹层；GIF、设置、传输及系统页不生效 |

上表为默认映射。在“设置 → 交互设置”中，可为 Home 的 KEY 双击、KEY 长按、长按主页分别选择“删除图片”（打开选择页）、“锁屏”或“切换 GIF”或“未绑定”；新绑定会清除其他手势对同一动作的绑定。未绑定的手势不执行动作。动作列表用红色“已占用”标出其他手势的绑定，仍可点击抢占；底部“清空操作绑定”经确认后一次保存三个手势为未绑定，取消不修改，保存失败保留当前映射。保存成功立即生效并写入 NVS `interactions`，键缺失或值无效时使用默认映射；旧版重复映射按手势列表顺序保留首项，恢复出厂设置也会复位。锁屏后固定 KEY 长按解锁。GIF 页自身的长按返回、双击删除行为沿用原定义。

锁定始终留在 Home，触摸、KEY 单按或双击只让锁图标短暂左右抖动后隐藏，不执行原动作。锁定 / 解锁图标使用 iconfont36 的 `0xe616` / `0xe617`，图标位置保持顶部居中、`y=26`，外加 56 px 灰色圆底（`0x606060`、`bg_opa=192`），白色背景也可辨认。解锁立即恢复触摸，解锁图标静止显示 800 ms 后隐藏。外观和时长常量位于 `ui_page_home.c` 的 `LOCK_BADGE_*` / `UNLOCK_HINT_MS`。锁定期间不自动进入充电页，以保持展示画面。

删除模式覆盖黑色背景 panel（`bg_opa=192`，按钮和预览不继承整层变暗），左右浏览当前类别素材，顶部圆形按钮勾选当前项，可保留多项选择；底部“删除”提交已选项，“取消”或 KEY 单按退出。进入时均未选中，无选择时禁用删除。点击删除即最终确认，不叠加第二个确认框；GIF 使用静态预览。删除目标按稳定素材身份校验，不能使用会因其他素材删除而移动的显示序号。

USB 空闲超时进入充电页后，左右滑动、KEY 返回或拔线均直接返回 Home 并清除旧的全局返回栈；插线立即进入的充电页仍返回插线前页面。关机滑块的文字在旋钮右侧固定区域居中，中英文切换不再贴右对齐。

“设置 → 充电屏保”提供独立开关，默认开启。关闭后插入 USB 和插线空闲 15 秒都不自动打开充电页；实际充电、电量与充电状态显示仍正常更新。设置同步保存至 NVS `charge_screen`，重启后保留，恢复默认设置会重新开启；保存失败时开关恢复为当前生效值并显示错误提示。闪电图标复用原始 iconfont48，不重新生成图标字体。

充电广播在显示锁下复制最新状态，由 50 ms 的 `ui_poll_timer` 更新控件和执行导航，避免在默认事件任务的 2304 字节栈上重建页面。全局切屏期间保留待处理状态，动画结束后再消费；连续插拔以最后一次状态为准。主机回归覆盖 30 轮切屏前、中、后的拔线；这不能证明板上偶发重启的根因或修复效果。启动日志 `main: reset reason: N` 和插拔日志中的电量、电压用于后续实机定位；IDF 的常见复位值为 1=上电、3=软件重启、4=panic、5=中断看门狗、6=任务看门狗、9=brownout。抓取自然重启日志时不要先用会拉 RTS 复位的 `serial_capture.ps1`，否则会覆盖待查复位原因。

以上交互的板上手感、锁定防误触及素材删除可靠性仍需实测，主机回归和编译通过不代表硬件验证完成。

### 关闭底部 LVGL 性能栏

把本机 `sdkconfig` 中的 `CONFIG_LV_USE_PERF_MONITOR=y` 改为：

```ini
# CONFIG_LV_USE_PERF_MONITOR is not set
```

然后通过 `build_utf8.bat build` 重新编译。若希望重新生成配置时也默认关闭，在 `sdkconfig.defaults` 中同步写入该行；**只改 defaults 不覆盖已有 sdkconfig**。恢复显示则设为 `CONFIG_LV_USE_PERF_MONITOR=y`。位置和样式在 [bsp_display.c](components/bsp_eebadge/bsp_display.c) 的 `bsp_display_place_perf_monitor()` 中；`CONFIG_ESP_LVGL_ADAPTER_ENABLE_FPS_STATS` 是独立统计开关，不必随性能栏一起关闭。本次保留现有配置。

### 硬件验证状态

代码写完不等于验证过。下表按「在板子上真的跑过吗」记录，避免把「编译通过」当成「能用」。

| 部件 | 验证到哪一步 | 还缺什么 |
|---|---|---|
| 屏 CO5300 / 触摸 CST820 | ✅ 实测可用 | — |
| Flash / PSRAM | ✅ 自检读到容量 | — |
| 用户键 SW1（短按/双击/长按） | ✅ 实测三个手势各出一次 | 新接入的返回、删除模式、Home 锁定仍待板上验收 |
| IMU QMI8658A | ✅ 实测出数、摇一摇能触发 | — |
| **PMIC AXP2101** | ⚠️ 芯片 ID + 状态读到过 | **电量百分比准不准、充电/VBUS 状态位对不对、`set_charge_current` 等配置是否生效**。[task_pmic.c](components/app/tasks/task_pmic.c) 的 `PMIC_LOG_PERIOD_MS` 就是为这次测试留的，确认后设 0 |
| **RTC PCF8563** | ⚠️ 读到过时间、秒在走 | **断电走时**——纽扣电池/超容是否真在供电，断电几分钟再上电时间对不对。这是 RTC 唯一的存在理由 |
| 音频 ES8311 + NS4150B | ✅ 放音出声、MIC 录到拍掌（底噪 ~300，拍掌 30000+） | 音量百分比映射是否线性、`bsp_audio_loopback_test()` 还没跑。**四根 I2S 线和 PA_CTRL 极性已由放音实测确认** |
| EEPROM BL24C02F | ✅ I2C 应答 | 刻意不做读写测试——可能存着出厂标定/序列号 |
| 电源键 SW2 读取支路 | ⏸ 待换 MOS 管后再测 | PWRON 静态 0.98V 低于 2N7002 阈值，Q1 不导通。换一颗 Vgs(th) 更低的即可，代码侧已就绪。长按开关机是 PMIC 硬件行为，一直有效 |
| **蓝牙 OTA** | ✅ 整条链路实测走通（两次） | 广播被 PC 扫到、MTU 协商 517、38–48 KB/s 传完 2.63 MB（85 块零重传）、`esp_ota_end()` 验签通过、两个槽都进过（`ota_1` → `ota_0`）、回滚未误触发。数据见「蓝牙 OTA 怎么用」 |
| **storage 素材库** | ✅ 串口烧录 + 设备读取实测走通 | 打包镜像与 flash 回读逐字节一致、开机枚举出 4 个 slot（3 图 + 1 动画）、三张壁纸从 flash 解出常驻（1272 KiB，约 175 ms）、GIF 页按 slot 找到动画、`--erase` 的出厂空盘路径走占位不崩。蓝牙侧图传还没做 |

建议顺序：PMIC 电量读数（卡着状态栏的可信度）→ RTC 断电走时（一次断电就测完）。`bsp_pmic_shutdown()` 放最后，且要等充电确认之后再试 —— 电源键读取支路是坏的，关机后只能靠 PMIC 侧长按或插充电器唤回来。

### 音频怎么测

三个诊断函数在 [bsp_audio.h](components/bsp_eebadge/include/bsp_audio.h) 里公开，实现由 [bsp_audio.c](components/bsp_eebadge/bsp_audio.c) 顶部的 `BSP_AUDIO_DIAGNOSTICS` 控制（默认 1）。它们**不进任何自动流程**：结论要人在场才能下，而且会让每次上电都响一声。要用就自己在 `app_main` 里临时加一行：

```c
bsp_audio_tone(1000, 500);      /* 放 500 ms 的 1 kHz，用耳朵听 */
bsp_audio_mic_monitor(5);       /* 录 5 s，对着板子说话，看日志电平条 */
bsp_audio_loopback_test();      /* 一边放一边录，机器自己给 PASS/FAIL */
```

板子测完之后把 `BSP_AUDIO_DIAGNOSTICS` 改成 0，整块就不编译进去，不留符号也不占 flash。此时调用它们是链接错误而不是运行时静默失败 —— 那是有意的，错误暴露得越早越好。

按这个顺序测，每一步排掉的东西不同：

1. `bsp_audio_tone()` — ✅ 已实测出声。这就同时确认了 I2S 的 BCLK/WS/DOUT 三根线和 PA_CTRL 极性 —— 这四个引脚是照原理图从错值改过来的，之前从没在硬件上跑过。不出声就查这四个。
2. `bsp_audio_mic_monitor()` — ✅ 已实测：安静时峰值 ~300，拍掌 30000+。峰值恒为 0 才说明 ADC 没在转换或 DIN 没接上，真麦克风在安静房间里也有底噪。功放全程关着，不然录的就是自己。
3. `bsp_audio_loopback_test()` — 唯一能自己下结论的：放音时录到的电平比静音底噪高一倍以上就算通，说明收发两条链路同时活着。靠的是空气耦合，所以捂住喇叭或者装进壳里，结论会偏保守。

两件测试时会看到、但都不是故障的现象：

- `E i2s_common: i2s_channel_disable(1254): the channel has not been enabled yet` 出现两次（TX/RX 各一次）。这是 esp_codec_dev 自己打的：`esp_codec_dev_open()` 先调 `set_fmt` 再 enable，而 `_i2s_data_set_fmt()` 在重配前无条件 disable 两个方向，那时通道还没 enable 过。它连返回值都不看，纯日志噪音。
- 开录后第一块的峰值接近满量程（实测 32767）。那是 ES8311 ADC 的建立跳变，不是信号。`DIAG_SETTLE_CHUNKS` 会把开头两块丢掉 —— 这对 `mic_monitor` 只是少 200 ms，对 `loopback_test` 是对错之分：它拿几块的最大值当底噪基线，基线被顶到满量程后「放音峰值要高过底噪一倍」就永远不成立。

音量那条链路顺带就验了：设置页拖滑块 → `svc_settings_volume_set()` → `bsp_audio_set_volume()`。注意音频没 init 过时这一步必然失败，那是设计如此（只警告、值照记，下次出声时带上），不是 bug。

> 曾经有个 `bsp_selftest.c`（777 行）做开机自检和 WiFi 连通性测试。六个 I2C 器件都已实测应答、四个驱动都已单独验证过，它的历史任务完成了，所以删掉——连带 BSP 不再依赖 `esp_wifi` / `esp_netif` / `esp_event` / `nvs_flash` / `lwip`（一个 BSP 拉整套 WiFi 栈本来就不对），也顺手清掉了那段带明文 WiFi 凭据的临时代码。要拿回来就查 git 历史。

## 锁屏与低功耗

「设置 → 锁屏时间」提供 30 秒、1 分钟、2 分钟、5 分钟，默认 2 分钟，保存至 NVS `lock_timeout`，恢复设置时复位为 2 分钟。除应用实际运行期间，任意界面空闲超时后回到 Home 并锁屏；持续按住输入、弹层中的进行中操作、应用/素材/固件传输等待、配对、接收和校验期间豁免，结束后重新计算空闲时间。

锁屏时 CPU 限制到 80 MHz，IMU 停采，降低 UI 轮询和刷新频率；保留触摸和按键输入。固定 KEY 长按解锁，先恢复 240 MHz 和 UI，再由后台恢复 IMU。当前不启用 Light-sleep。充电屏保不会覆盖锁定的 Home；锁屏保持已设置的亮度，便于同亮度比较实际功耗。

更新说明见 [CHANGELOG.md](CHANGELOG.md)，实机耗时、验证范围和电流计验收方法见 [低功耗验证记录](docs/low-power-validation.md)。

## 设备模块版本与传输通道

Settings → 传输通道选择 BLE 或 USB，再进入升级接收页；USB 使用设备当前原生 USB Serial/JTAG 端口，无需蓝牙配对。新增 USB 首版只接收签名固件 `.bin`，应用包与素材继续使用 BLE。两个通道共用会话、长度、偏移、CRC、重复块、取消、签名校验与启动槽切换流程。界面共用放大镜、搜索动效、连接提示和传输状态，等待文字按实际通道显示。两个通道等待连接均为 120 秒，超时后可立即取消或等待 5 秒自动返回；BLE 首次配对窗口为 120 秒。

`svc_device_info_get()` 返回只读设备版本快照，`svc_device_info_json()` 返回 schema 1 JSON：`firmware`、`tinyrt`、`sdk`、`esp_idf`、`lvgl`、`build`、`transports`。`build` 为当前固件 ELF 摘要前 16 个十六进制字符；SDK 版本是设备构建所绑定的版本。BLE 管理命令 `GET_DEVICE_INFO` 为 `0x1e`，USB `EEOT` 的 `INFO` 为 `7`。查询命令不传输升级镜像，设备须开放对应接收入口，BLE 仍遵守配对认证。

```powershell
python tools/ota_push.py --transport ble --info --pair
python tools/ota_push.py --transport usb --port COM12 --info
python tools/ota_push.py build/eebadge.bin --transport usb --port COM12
```

固件升级、版本查询和当前容量说明见 [OTA_TRANSPORTS.md](tools/OTA_TRANSPORTS.md)。

## Flash 分区与 OTA

### 分区布局

分区表由 `CONFIG_PARTITION_TABLE_CUSTOM_FILENAME` 指定（在 `sdkconfig.defaults.esp32s3` 里指向 [partitions/partitions_16mb.csv](partitions/partitions_16mb.csv)）。当前是**双槽 OTA** 布局：

| 名字 | 类型 | 偏移 | 大小 | 作用 |
|---|---|---|---|---|
| `nvs` | data/nvs | 0x9000 | 16 KB | 亮度/音量 + phy 校准 |
| `otadata` | data/ota | 0xd000 | 8 KB | 下次从哪个槽启动 |
| `phy_init` | data/phy | 0xf000 | 4 KB | 目前是死的（见 CSV 注释） |
| `ota_0` | app | 0x10000 | 3 MiB | app 槽 A |
| `ota_1` | app | 0x310000 | 3 MiB | app 槽 B |
| `storage` | data/spiffs | 0x610000 | 5 MiB | 公共壁纸/GIF EEAS 素材库 |
| `app_packages` | data/undefined | 0xB10000 | 4992 KiB | TinyRT 包库：目录 8 KiB + 数据 4984 KiB |
| `app_data` | data/nvs | 0xFF0000 | 64 KiB | 按应用 ID 隔离的 KV 存档 |

几条不能随便改的约束（详细理由写在 CSV 的注释里，改之前先读那里）：

- **`otadata` 必须正好 0x2000**：它是两个互为备份的扇区，写 `seq` 的时候掉电才不会变砖。
- **app 分区必须 64 KB 对齐**：MMU 是按 64 KB 粒度把它映射到指令总线上的。data 分区只要 4 KB。
- **两个 app 槽都必须落在 flash 前 16 MB 内**：这是可映射窗口的大小，所以 32 MB 板型（[partitions_32mb.csv](partitions/partitions_32mb.csv)）多出来的容量只能给 `storage`，不能给 app。
- **刻意没有 `factory` 分区**：`otadata` 为空/损坏时 bootloader 会「try all partitions」（IDF 的 `bootloader_utility.c:463`），从而找到 `ota_0`，所以首次烧录照样能起来。保留原有双槽与失败回滚机制。
- **本次保留原 3 MiB 双槽布局**：BLE/USB+AOT 签名镜像为 `0x2A1000`（约 2.63 MiB），每槽余 380 KiB；无需移动原 5 MiB 素材与 4992 KiB 包库。普通固件 OTA 只写备用应用槽，不能改变分区表。未来扩槽需先完整备份并制定数据搬移与回滚方案，见 [双通道与容量说明](tools/OTA_TRANSPORTS.md)。更早的 9 MiB 素材布局仍用 [历史 TinyRT 迁移说明](tools/TINYRT_MIGRATION.md) 检查。面向全新设备的 [工厂镜像](tools/TINYRT_DEVELOPER_RELEASE.md) 会覆盖全部 16 MiB。

2 MB 一槽的最初依据：素材外置后 app 曾降到 **1.41 MB**（含 NimBLE），当时余量 **29%**。2026-09-05 加入菜单及 48 px 字体后，签名 app 约 **1.75 MiB**，槽剩约 **12%**。签名在 app 末尾多一个 4 KB 块。每张 466² RGB565 壁纸若编进固件会增加约 424 KB 二进制，因此继续保留在 `storage` 中，避免挤占两个 OTA 槽。

> **曾经是 4 MB 一槽**，那是壁纸还编在固件里的时候（app 2.63 MB，余量 34%）。素材搬进 `storage` 之后 4 MB 的槽只用掉三分之一，而省下来的 4 MB 在素材侧是二十多张壁纸 —— 于是两个槽各让出 2 MB 全给了 `storage`（7 MB → 11 MB）。分区总量不变，末尾仍余 ~960 KB 未分配。
>
> 2026-09-06 移植三页 UI 后，未压缩字体镜像超过 2 MiB 槽。按用户要求恢复原字体，并将素材区从 11 MiB 缩为 9 MiB，两个 OTA 槽各扩至 3 MiB；末尾仍为 `0xf10000`。本次黑白合并仅作构建验证，没有执行擦除、分区迁移或烧录。设备上的实际布局必须在后续烧录前另行核验。

`storage` 的 subtype 写着 `spiffs`，但**里面并没有文件系统**：分区头 1 KB 是一张素材目录（magic `"EEAS"`，格式和容量上限见 [components/asset_store/README.md](components/asset_store/README.md)），后面依次排着各素材的裸 bank（magic `"EEGF"`，见 [components/gif_player/README.md](components/gif_player/README.md)）。壁纸和 GIF 混在同一张表里，靠 slot 的 `kind` 区分；静态图在格式上就是 `frames = 1` 的 bank，和动画共用同一条解码路径。目录和 bank 都由 `esp_partition_read()` 直接读，播放时按帧 mmap。subtype 保留 `spiffs` 以维持既有素材识别约定，不表示挂载 SPIFFS。

烧素材：[tools/pack_assets.py](tools/pack_assets.py) 把指定图片和动画打成分区镜像，[tools/flash_assets.py](tools/flash_assets.py) 从 CSV 解析 `storage` 的绝对偏移和容量再烧录，分区表挪动后不用硬改脚本地址。

```bash
python tools/pack_assets.py --out build/assets.bin --image assets/demopic1.png --image assets/demopic2.png --image assets/demopic3.png --anim assets/dog1.gif
python tools/flash_assets.py --port COM12 build/assets.bin
```

`flash_assets.py` 刻意分两趟写，**magic 最后落地**：`asset_store_open()` 判断「盘里有没有素材」只看那 4 个字节，而它没法区分「完整的镜像」和「写了一半的镜像」—— 缺的字节也在分区里。esptool 是从前往后写的，一趟写会让 magic 第一个落地，正好反了。第二趟只重写 0 号扇区（内容和第一趟相同，纯粹为了让 magic 排在最后）。第二趟中途掉电的结果是 0 号扇区仍是擦除态，也就是「出厂空盘」，固件本来就处理这个状态。

**空盘是正常状态，不是故障**：出厂设备的 `storage` 就是空的（手机还没传过东西）。首页露出纯色底、不挂左右手势，GIF 页画占位文字，长按照样能退出。想手动回到这个状态：`python tools/flash_assets.py --port COM12 --erase`（只擦 0 号扇区）。

**素材缩容前必须验证已用区间**：所有 EEAS 引用必须落在新 5 MiB 内；超界时先导出并重打包，不能直接截断。

**普通壁纸通常先达到 slot 数上限。** 目录固定 16 个 slot（`ASSET_STORE_MAX_SLOTS`），5 MiB 按实测压缩后 45~95 KiB 一张约能放 53–113 张壁纸；较大动画仍可能先耗尽容量。放宽 slot 数要改 `ASSET_STORE_HDR_SIZE`（表长），那是 flash 上的格式变更，必须连带 bump version 并重烧素材，所以留到确实需要超过 16 个素材时再做。

### 签名私钥（不生成的话构建直接失败）

`CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT=y` 要求构建时能拿到私钥。仓库里**没有**这个文件（`.gitignore` 挡着），第一次构建前自己生成一把：

```bash
cd EEBadge/esp32
espsecure.py generate_signing_key --version 2 --scheme rsa3072 secure_boot_signing_key.pem
```

这不是硬件 secure boot：**不烧任何 eFuse，随时可逆**。它只做一件事——`esp_ota_*` 写入的镜像必须能用编进 bootloader 的公钥验过签（`CONFIG_SECURE_SIGNED_ON_UPDATE_NO_SECURE_BOOT` 默认 y 提供的行为）。

为什么必须要：当前 BLE OTA 要求经过物理授权的 LE Secure Connections、MITM 认证和绑定，固件签名则继续独立校验镜像来源。设备允许已绑定电脑连接，不代表它可以安装任意未签名固件。早期未配对固件的通道行为不适用于当前版本。

私钥换了就必须用串口重烧 bootloader（公钥编在里面）；私钥丢了，已经烧过对应 bootloader 的板子就再也收不了新的 OTA。所以**生成之后自己备份一份到仓库之外**。

`SECURE_SIGNED_ON_BOOT` 刻意不开：bootloader 自己是明文的，物理接触者可以直接换掉它，所以启动时验签在这个威胁模型下不加安全性，只加启动时间。

### 蓝牙 OTA 怎么用

设备侧分两层：

- [components/ble_ota/](components/ble_ota/) —— 纯协议层（GATT server、分片、命令解析）。**不知道 flash 的存在**，收到的字节交给调用方注册的 `ble_ota_sink_t`。
- [components/svc/svc_ota.c](components/svc/svc_ota.c) —— 那个 sink 的实现（`esp_ota_begin/write/end/set_boot_partition`）加状态机。

依赖只有 `svc_ota → ble_ota` 一条。为什么用 sink 把边翻转过来（而不是让 `ble_ota` 直接调 `svc_ota`）：UI 只能向下调 `svc_*`（R1），所以「开/关 OTA」必须是 svc 的接口，反过来直接调就成环了。附带好处是 `ble_ota` 成了可以单独压测吞吐的纯协议层。

操作步骤：

```bash
pip install bleak                              # 一次就够
python tools/ota_push.py build/eebadge.bin     # 板子要停在 OTA 页上
python tools/ota_push.py build/eebadge.bin --pair  # 首次连接：输入设备显示的六位验证码
python tools/ota_push.py --scan                # 只看看在不在广播
python tools/ble_update.py                     # 一命令：增量构建 + BLE 推送签名固件
```

板子上的入口是 **菜单 → 升级与传图**，或 **下拉快捷栏 → 蓝牙图标**，二者打开同一个接收 View，同时承载固件升级与素材传输。进入才拉起 BLE 并广播；整个接收页禁止下拉、隐藏横线，屏蔽 KEY 单按/双击/长按。快捷入口展开动画和接收页均禁止插线及 USB 空闲自动进入充电页。等待、接收和失败时可点暗红取消按钮，服务确认停止后才回上一层 Menu，停止失败则留页。连续搜索 120 秒未连接时显示“搜索超时”和 `trans_fail` 图标，按钮显示“取消(5s)”，点击立即返回，未点击则 5 秒后自动停止服务并返回；连接或接收会撤销此倒计时，断开后重新计时。服务确认成功后按钮变蓝：固件“重启(5s)”、素材“返回(5s)”；点击立即执行，5 秒到期自动执行，素材返回 Home。销毁仍清理服务与定时器。

未绑定设备进入接收页时，首次配对窗口为 120 秒；出现六码后由电脑输入，完成后 OTA、素材和应用安装共用这份绑定。已绑定电脑仍按120 秒搜索期限等待连接。`--scan` 只发现设备，无须配对；写入必须通过已有认证。换电脑或绑定记录不一致时，在应用安装页使用现有的本地“重新配对”确认流程。

已配对后的日常升级用 `python tools/ble_update.py`，已有产物可加 `--skip-build`，多设备加 `--address`；构建失败不会推送旧产物。只写非运行固件槽和启动选择，不写 bootloader、分区表或素材目录。失败/取消测试及首次安装新接收页的步骤见 [BLE 测试说明](tools/BLE_TESTING.md)。新行为已过主机回归与编译，板测需单独记录。

快捷栏蓝牙按钮是统一接收页的导航入口，不再绕经旧 Settings。旧独立 OTA screen 及其调试入口已删除；接收业务的生命周期由 Menu Host 当前 View 管理。下面吞吐数据来自历史板测，不代表新 UI 已上板验收。

实测（Windows 11 + WinRT，MTU 517、2M PHY、连接间隔 15 ms，**2.63 MB 镜像** —— 壁纸还编在固件里的时候）。两次不同时间的完整传输：

```
传输完成，用时 56.5s （平均 47.6 KB/s，重传 0 块）
传输完成，用时 70.6s （平均 38.1 KB/s，重传 0 块）
等设备校验签名 ...
镜像已通过校验，2756608 字节，启动分区已切换。
```

**整条链路 60–72 s**：传输 + 约 0.4 s 验签（SHA-256 全镜像 + RSA-3072）+ 切分区，然后手动重启。两次都是 85 块全部一次通过，零重传。

**这 25% 的差异全在空口，不在设备**：设备侧 sink（写 flash）每块恒定约 128 ms，两次都一样；变的是每包的空口时间。Windows 每次连接给的参数和当时的射频环境（距离、2.4 GHz 干扰）都不同，而本机只能*请求*连接间隔、给不给是对端说了算。所以把 38 KB/s 当下限、47 KB/s 当顺利时的水平比较实际。

壁纸挪进 `storage` 之后镜像是 1.38 MB，实测 **36.2 s**（38.1 KB/s）。素材传输速率和载荷大小相关：546 KiB 素材 38.9 KB/s、81 KB 素材 48.1 KB/s —— **小载荷更快是因为固定开销（连接建立、MTU 协商、块 VERIFY 往返）摊得少**。OTA 传的字节数就是 app 大小，所以以后往固件里编大块数据之前先想想这条：一张 466² 壁纸值 11 s。

设备侧在 FINISH 时打一行汇总，看的就是这个拆分：

```
ble_ota: transfer finish: ESP_OK, 2756608 bytes in 56498 ms (47 KB/s, sink 10912 ms, 0 retries)
```

`sink` 是花在 `esp_ota_write()` 上的时间。它和墙上时间分开记，是因为两者占比不同时修法完全相反：sink 占大头说明 flash 是瓶颈（该上双缓冲），空口占大头说明是连接参数或 PHY 的问题（该改 `itvl`）。实测 sink 占 15–19%，即空口一直是主要成本 —— 传得慢的时候先怀疑环境，别先去优化 flash。

某一块 CRC 对不上时脚本会自动重传那一块（最多 `MAX_CHUNK_RETRIES` = 5 次），进度行上的「重传」计数会涨。持续失败先减小分片：`--chunk 244`。

某一块 CRC 对不上时脚本会自动重传那一块（最多 `MAX_CHUNK_RETRIES` = 5 次），进度行上的「重传」计数会涨。持续失败先减小分片：`--chunk 244`。

### 空口协议

一个自定义 128 位 service，两个 characteristic。常量在 [components/ble_ota/include/ble_ota.h](components/ble_ota/include/ble_ota.h)，[tools/ble_ota_proto.py](tools/ble_ota_proto.py) 必须逐字节对上（改一边就要改另一边，症状是「连上了但 START 就报错」）。PC 侧的协议实现只有那一份，固件和素材两个推送脚本都用它 —— 同一条通道上有两种载荷，两份常量就是两处会忘。

| characteristic | 属性 | 内容 |
|---|---|---|
| control | write + notify | 1 字节 opcode + 可选负载；每条命令回一个 8 字节 ACK |
| data | write + **write command** | 载荷字节，按到达顺序追加；不单独回 ACK |

opcode：

| opcode | 负载 | 含义 |
|---|---|---|
| `0x01 START` | u32 总长度 [+ u8 target] | 开始一次传输；`target` 选哪个 sink 接收 |
| `0x02 FINISH` | — | 传完了，请验收（固件是验签并切启动分区） |
| `0x03 ABORT` | — | 放弃本次传输 |
| `0x04 VERIFY` | u32 块长 + u32 CRC32 | 对一次账，通过则把这块落 flash |

`target`：`0` = 固件（写 app 分区），`1` = 素材（写 `storage`）。**省略等于 0** —— 这不只是为了兼容旧脚本，而是升级路径的必要条件：把带 `target` 的新固件刷上去这件事本身要先跑在还不认识 `target` 的旧固件上，所以推固件时脚本刻意不发那个字节（发一个 `0` 会因长度不符被旧固件拒掉，反而把路堵死）。

`ble_ota` 只把 `target` 当 sink 表的下标，不知道每个 target 意味着什么 —— 它仍然是纯协议层，不认识 flash 布局也不认识素材格式。新增一种接收类型（配置、字体）只动注册的那一侧。

多字节整数一律小端。ACK 是 `{u8 opcode; u8 ok; u16 err; u32 received}`，`received` 的语义是**已校验通过并落进 flash 的字节数**，不含当前正在攒的那一块 —— 它是「已确认的水位」，重传时对端就从这里重发。

**流控是「块」而不是「包」**：对端用 write command（不带响应）把 32 KB（`BLE_OTA_CHUNK_SIZE`，两边必须一致）连续灌完，然后发一条 `VERIFY` 带上这块的长度和 CRC32；设备对得上才落 flash 并回 `ok=1`，对不上回 `ok=0`，对端原样重发这一块。

关键在于**块在校验通过之前不落 flash**，先攒在一块 PSRAM 缓冲里。这不是为了省事：`esp_ota_write` 的游标只能前进，一旦把错位的字节写进去就再也退不回来，"重传这一块"就无从谈起。缓冲让每一块成为一个可重试的原子单位，而 `VERIFY` 失败时设备不动任何状态，所以重传不需要额外的复位命令。

CRC32 而不是只比长度：BLE 链路层有 24 位 CRC，包要么完整到达要么不到达，所以错误形态几乎总是「整包丢失」＝长度不符；但顺序错乱和重复投递在长度上看不出来，CRC 一起挡掉，代价只是每块一次 32 KB 的软件 CRC（`esp_rom_crc32_le`，和 Python `zlib.crc32` 位兼容）。

<details>
<summary>为什么不是逐包确认（原方案，已被实测推翻）</summary>

最初 data 只开 write request，理由是「带响应的写在协议层就是串行的，对端必须等 ACK 才能发下一包」，丢包在物理上不可能发生。正确，但代价大得离谱：**6.1 KB/s，439 s**，每片约 76 ms，其中设备侧同步写 flash 只占 2 ms，剩下 74 ms 全在等空口 —— 约 5 个连接间隔才走完一片，而 480 字节在 2M PHY 上的实际发送时间不到 2 ms。

那 74 ms 是 PC 端 BLE 栈在两次写请求之间的固有延迟，设备侧改不动。也就是说「设备端同步写 flash 会拖慢传输」这个当初的顾虑在这块板上根本不成立，瓶颈一直在对端，而逐包确认恰好把每一包都暴露在那个延迟里。

换成 write command + 分块校验后每包降到 7.7 ms（约半个连接间隔，基本是「每个连接事件都塞满」的状态），**快 6～8 倍**。丢包依然可能发生，但代价从「传完几分钟后发现整包报废」变成「几秒内发现并重传 32 KB」。

</details>

32 KB 这个块大小是两头折中：往大走，每块的固定开销（一次 VERIFY 往返约 76 ms）摊得更薄，但一次丢包要重传的字节更多；往小走，重传便宜，但 4 KB 一块的话每 4 KB 就有 76 ms，等于又退回逐包确认的量级。32 KB 下 2.6 MB = 85 块 ≈ 6.5 s 确认开销，占比可忽略，缓冲从 PSRAM 出（8 MB 用不完），不动内部 SRAM。

传得慢的时候第一个要看的是 MTU：设备端 `BLE_GAP_EVENT_MTU` 会打印协商结果，脚本也会打印自己看到的值，两者应该对得上。退回到 23（默认最小值）意味着每包只能发 20 字节。

**还剩的两项优化余量**（都没做，因为 60~70 s 已经够用）：连接间隔（设备请求的是 `itvl_min=6` = 7.5 ms，Windows 只给 12 = 15 ms —— 这是对端说了算的）；双缓冲 + 后台写任务让写 flash 和收下一块重叠，收益上限就是 sink 那 15~19%，代价是一个任务和多一块 32 KB 缓冲。

### sink 回调跑在哪个栈上

`ble_ota_sink_t` 的四个回调都在 **NimBLE host 任务**里被调用，不是调用方自己的任务。三条推论，每条都踩过：

- 可以阻塞（同步写 flash 就是预期用法，一块 32 KB 实测 128 ms），但不要死等一个需要别的任务推进的条件 —— 那会把整个协议栈停住。
- 回调里访问的状态必须自己加锁：LVGL 任务会同时读它来画进度。
- **栈是 NimBLE host 任务的栈，而它默认只有 4 KB。** `finish` 里 `esp_ota_end()` 要算 2.6 MB 的 SHA-256 再验 RSA-3072，峰值约 8 KB，会把默认栈撑爆并在**进度 100% 处重启** —— 表现得像验签失败，其实是爆栈。所以 `sdkconfig.defaults` 把 `CONFIG_BT_NIMBLE_HOST_TASK_STACK_SIZE` 提到了 12288。更干净的形态是 `finish` 只登记一下就返回、让另一个任务去验签完再补一条 notify，那样这个栈可以退回 4096，代价是协议多一个「校验中」状态。

host 的 12 KB 栈和 TCB 静态预留在内部 DRAM，通过 `xTaskCreateStaticPinnedToCore()` 启动。停止时 host 完成最后一个事件后自行挂起，调用方确认 `eSuspended` 后删除任务，随后才能复用缓冲；不依赖 IDLE 任务回收自删除任务。普通 `malloc` 的内部 RAM 优先阈值为 1 KB（`CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=1024`），较大的 UI/服务分配优先进入 PSRAM，为 BLE 控制器保留连续内部 RAM。显示 DMA 缓冲和 FreeRTOS 动态任务栈仍按显式内存能力分配。

### 回滚

`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y`，配套的确认调用是 `svc_ota_mark_valid()`。面板和设置初始化期间保持亮度 0%，startup 首屏加载后，标题和实际亮度同步在 600 ms 内淡入至保存亮度。渐亮通过 `svc_settings_brightness_startup_apply()` 只写硬件、不修改保存值；进度达到 100 且面板写入成功后才确认本次启动，取消回滚。**「屏幕能亮」就是这个工程对「启动成功」的定义**，一个刷进去黑屏的固件应该被回滚掉。

这个 Kconfig 和那个调用是**一对**，缺一个都会出问题：少了开关，确认调用没有意义；少了确认，每次 OTA 之后都在两个槽之间来回滚。

### 升级与图传命令速查（PowerShell，可直接复制）

以下均在 **esp32 工程根目录**执行。当前这块 EEBadge 地址为 `7C:4F:AD:BC:25:7A`；换设备或地址变化先重新扫描。每轮传输前打开“升级与传图”，成功自动返回/重启后，下轮需要重新打开。

#### 日常固件升级

```powershell
# 只扫描，不写设备
python tools/ble_update.py --scan
# 推荐：增量构建成功后，通过蓝牙推送签名固件
python tools/ble_update.py --address 7C:4F:AD:BC:25:7A
# 已有最新构建产物时，仅推送
python tools/ble_update.py --skip-build --address 7C:4F:AD:BC:25:7A
# 底层推送入口，可替换为其他签名镜像路径
python -X utf8 tools/ota_push.py build/eebadge.bin --address 7C:4F:AD:BC:25:7A
```

三条升级命令是**替代选项，不要连续全执行**。只推送签名的 `eebadge.bin`，不要传 `eebadge-unsigned.bin`。升级只写非运行固件槽和启动选择，不擦素材。新版接收页成功后显示“重启(5s)”，点击立即重启、不点自动重启；首次从旧接收页安装新版时可能仍需手动重启，只有重启后才在运行新版。

#### 日常图片打包与图传

本机 Pillow（PIL）和 NumPy 已安装在 ESP-IDF v6.1 的 Python 环境；换 SDK 环境时需为新环境补装这两个素材编码依赖。bleak 在 `C:/Python314/python.exe`（当前 `python`）。编码只生成本地文件，推送会追加素材。不要直接发送 PNG/JPG，先转为 EEGF bank。

```powershell
# 编码 demopic1；换图片时替换输入路径和输出 bank 名
& C:/Espressif/tools/python/v6.1/venv/Scripts/python.exe -X utf8 tools/bank_from_file.py assets/demopic1.png build/demopic1.bank
# bank 已存在且源图没变时，直接执行这一条即可
python -X utf8 tools/assets_push.py build/demopic1.bank --name demopic1 --kind image --address 7C:4F:AD:BC:25:7A
```

成功应显示绿色图标/进度条和蓝色“返回(5s)”按钮，自动回 Home 后看到图片。先不点按钮验收自动返回，再重启确认素材仍存在。**同名再次发送会追加，不覆盖；不要添加 `--erase`，它会清空全部素材。** 动画同样先编码 GIF，推送时改为 `--kind anim`，由 GIF 页显示，不作为 Home 静态壁纸。

#### 图传成功／失败／取消测试

**每次只执行一条，每轮重新进入接收页。** 成功用例与上面的日常图传二选一，避免重复追加。

```powershell
# 成功，放慢供观察
python -X utf8 tools/ble_transfer_test.py --address 7C:4F:AD:BC:25:7A --target asset --file build/demopic1.bank --name demopic1 --case success --delay 1
# 失败：错误信封副本，预期红色失败，不产生有效素材项
python -X utf8 tools/ble_transfer_test.py --address 7C:4F:AD:BC:25:7A --target asset --file build/demopic1.bank --case failure
# 触摸取消：脚本暂停后，在 30 秒内点击设备取消按钮，应返回 Menu
python -X utf8 tools/ble_transfer_test.py --address 7C:4F:AD:BC:25:7A --target asset --file build/demopic1.bank --case cancel
# 发送端主动 ABORT：中止但不发送 FINISH
python -X utf8 tools/ble_transfer_test.py --address 7C:4F:AD:BC:25:7A --target asset --file build/demopic1.bank --case abort
# 发送端中途断连
python -X utf8 tools/ble_transfer_test.py --address 7C:4F:AD:BC:25:7A --target asset --file build/demopic1.bank --case disconnect
```

#### 固件成功／失败／取消测试

这些测试也会实际写非运行 OTA 槽，不是只读模拟；失败/取消不应切换启动分区，不触碰素材分区。确认设备稳定运行和目标地址后逐条执行，失败/取消在前，成功在最后。

```powershell
# 失败：内存中截断镜像副本，预期校验拒绝，源文件不改
python -X utf8 tools/ble_transfer_test.py --address 7C:4F:AD:BC:25:7A --target firmware --file build/eebadge.bin --case failure
# 暂停等待设备按钮取消
python -X utf8 tools/ble_transfer_test.py --address 7C:4F:AD:BC:25:7A --target firmware --file build/eebadge.bin --case cancel
# 发送端主动 ABORT
python -X utf8 tools/ble_transfer_test.py --address 7C:4F:AD:BC:25:7A --target firmware --file build/eebadge.bin --case abort
# 发送端中途断连
python -X utf8 tools/ble_transfer_test.py --address 7C:4F:AD:BC:25:7A --target firmware --file build/eebadge.bin --case disconnect
# 最后成功升级：观察重启(5s)，重启后确认之前的图片还在
python -X utf8 tools/ble_transfer_test.py --address 7C:4F:AD:BC:25:7A --target firmware --file build/eebadge.bin --case success
```

可选参数：测试脚本 `--delay 1` 每块延时 1 秒，`--at-percent 30` 在至少 30% 的下一个已确认块边界暂停/中止，`--timeout 30` 等待触摸取消最多 30 秒；日常 `ota_push.py` / `assets_push.py` 可加 `--chunk 244` 缩小 BLE 分片。失败先看错误和设备状态，不盲目重试。CRC 重传不等于终态失败，发送端断连也不证明设备按钮取消正常，需结合屏幕验收。

#### 本轮验收记录

2026-09-05 用户提供的实传日志：固件 `1,839,104` 字节，耗时 `34.6 s`，平均 `51.9 KB/s`，重传 `0`；镜像校验通过、启动分区已切换。**日志尚不能证明新版已启动或 5 秒自动重启已验收**。`demopic1` 图传、按钮/下拉、失败/取消与重启后素材保留仍待逐项验证。详细规则与本地回归命令见 [BLE_TESTING.md](tools/BLE_TESTING.md)。

后续用户日志与反馈：`demopic1` 图传 `81,280` 字节（含信封），`3.3 s`、`24.4 KB/s`、重传 `0`，目录提交成功，用户确认图片传输 OK；设备按钮取消测试在已确认 `32,768/81,280` 字节时暂停，随后观察到断连，未发送 FINISH。发送端 ABORT/断连、故障校验及重启后素材保留仍待单独验收。

语言和 Menu 状态修复：用户语言以 `en/zh/ja` 存入 NVS，保存成功后才切换，开机恢复；Menu index 仅在本次开机内记忆，收回/子页退出/Home 重建不归零，冷启动回主图。相关主机回归已加入，设备端需安装修复固件后验证。

### 蓝牙素材传输

同一条通道，`target = 1`。设备侧的接收方是 [components/svc/svc_assets.c](components/svc/svc_assets.c)，它和 `svc_ota` 是并列的两个 sink，在 `svc_ota_enable()` 里一次注册完。

```bash
# 1. 编码（要 PIL，用 Espressif 的 python）
python tools/bank_from_file.py assets/demopic1.png build/one.bank
# 2. 推送（要 bleak，用 C:/Python314；板子停在 OTA 页）
python tools/assets_push.py build/one.bank --name sunset --kind image
```

分两步不是图省事：这台机器上 PIL 和 bleak 在不同的解释器里（见 CLAUDE.md），而更根本的原因是**产品形态本来就这样** —— 编码在手机侧，设备只收已经编好的 bank。设备解不了图也编不了图：一个 466² 帧要 424 KiB 暂存。所以 `assets_push.py` 走的正是将来手机走的那条路。

**信封**：START 里没地方放「这张图叫什么、是图还是动画」，所以对端在 bank 字节前面先发 64 字节的 `EENV` 头（magic + `kind` + `char[48]` 名字，布局在 `svc_assets.c` 顶部）。它走 data 特征，因此和 payload 同一条路、同一套 CRC 和重传，协议层一个字节都没改。另外两个方案都更糟：加 opcode 会让一次传输变成两条命令的状态机；扩 START 会把 48 字节塞进 control，而那条命令现在是 6 字节。固定 64 字节是为了让后面 bank 的起点仍落在 64 的倍数上。

**写入顺序和串口烧录同构**：bank 追加到现有内容之后（不碰 0 号扇区），全收完才在内存里拼出新目录、整表一次写回 —— **magic 最后落地**。任何时刻断连或掉电，flash 上留下的都是「旧表 + 一段没人引用的垃圾字节」，而不是「新表指向一个不完整的 bank」，那段垃圾会被下一次传输覆盖。残留窗口只有一次扇区写入的时间：那期间掉电会丢掉**之前**的目录（退化成出厂空盘，固件本来就处理这个状态）。消掉它要双份表 + 序号（otadata 那套），素材不是启动必需品、重传一次就能恢复，不值这个复杂度。

**容量在收第一个字节之前查**（`asset_store_can_fit`）：编码在手机侧、传输要几十秒，传到一半才发现放不下是最差的失败方式。两种「满」的错误码是分开的，对端据此给不同的提示：`ESP_ERR_NO_MEM` 是空间不够，`ESP_ERR_NOT_FINISHED` 是 slot 表满了（16 个上限，空间可能还很富裕）。

**不校验 bank 内容**，只挡 `kind` 和容量。解一帧 466² 要 424 KiB 和 30+ ms，而「格式不对」在打开播放页时本来就会被 `gif_bank_open()` 挡住并画占位 —— 放在接收侧只会让传输更慢更占内存，却不能减少任何一种失败：编码在手机侧，设备这边无法修正，只能拒绝。

**素材没有签名，固件有。** 当前素材与固件共享经过认证和绑定的 BLE 通道；首次使用 `assets_push.py` 可加 `--pair`，输入设备显示的六码。应用安装、OTA 和素材传输共用同一份绑定，已配对电脑无需重复配对。素材内容的校验仍由素材服务负责，畸形 bank 不会因此变成可执行固件。

`finish` 提交完会重新 `asset_store_init()`，所以新素材立刻可见，不用重启。

### 进度为什么不走数据队列

下面 TODO 一节曾建议 OTA 进度走通道 1（`app_ui_post` 数据队列），并成为 tagged union 的第一个生产者。**实现时按 `app_bridge.h` 里那条更细的判据推翻了这个建议**：「只有每一步还要触发动作时，队列才值这个代价」——每收一个分片要做的动作（写 flash）发生在 `svc_ota` 里，UI 不参与，所以 UI 不需要看到每一个中间值，进度条从「最新值」读同样平滑。

于是 OTA 页自己挂 `lv_timer` 每 200 ms 调 `svc_ota_status_get()`。这不违反 R4.1——那条禁的是**把 I2C 读搬进 LVGL 任务**，而这个函数只拷一个结构体，不碰任何总线。结果是 `app_bridge` / `app_ui_msg_t` / R4.4 全都不用动，tagged union 那条 TODO 继续等一个真正需要队列的场景。

## 多板 / 多芯片移植
四个维度各归其位，互不纠缠：

| 变量 | 归属 | 机制 |
|------|------|------|
| 芯片 + PSRAM + cache | `sdkconfig.defaults.<target>` | IDF 按 `IDF_TARGET` 自动合并 |
| flash 容量布局 | `partitions/*.csv` | `CONFIG_PARTITION_TABLE_CUSTOM_FILENAME` |
| 引脚 + 装配的控制器 | `boards/<board>/board.h` | Kconfig 板子选择 |
| 能力（有无 PSRAM/触摸…） | Kconfig 标志 或 `BOARD_HAS_*` | 代码 `#if` 门控 |

**能力驱动，而非芯片驱动**：BSP 里 LVGL 缓冲按 `#if CONFIG_SPIRAM` 决定 PSRAM 大双缓冲还是内部 SRAM 小单缓冲；触摸按 `#if CONFIG_EEBADGE_HAS_TOUCH` 决定是否初始化。这样无 PSRAM 的芯片、无触摸的板子都能启动。

> **`buffer_height` 的上限是内部 SRAM，不是 PSRAM**（2026-08-20 实测踩过）。绘图缓冲确实在 PSRAM（8 MB，用不完），但 PARTIAL 模式下 `psram_dma_direct` 是关的（开了会 DMA 欠载、画面错行，原因见 [bsp_display.c](components/bsp_eebadge/bsp_display.c) 那段注释），于是 SPI 驱动认为 PSRAM 缓冲不可 DMA，**每次刷屏都要在内部 SRAM 里临时申请一块同样大的连续内存**做 memcpy。内部 SRAM 是芯片固定的 222 KiB，且 `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=16384` 把所有小分配都塞在里面，实测最大连续块只有 ~68–82 KB。466 px 宽、16 bpp 下：128 行要 119 KB → **整屏重绘必然 `ESP_ERR_NO_MEM`**（现象是启动时刷出十几条 `Draw bitmap failed`，稳定后因为只刷脏区又不报了，很容易误判成偶发）；32 行要 30 KB，宽裕。调大它换不到流畅度——像素总量和 QSPI 传输时间不变，只是刷的次数少几次。

> **IRAM 也有一个隐形上限，而且报错方式完全不像「内存不够」**（2026-08-30 接 NimBLE 时踩过）。`.iram0.text` 涨到 203 KB 时链接期报的是 `dangerous relocation: j: cannot encode: xt_debugexception` —— 那是 `_DebugExceptionVector` 里的 `j` 指令只能跳 ±128 KB，区域撑大之后跳不到目标了，跟代码本身没关系。当时最大的占用方是 LVGL：`CONFIG_LV_ATTRIBUTE_FAST_MEM_USE_IRAM`（LVGL 自己默认开）把全部软件混色例程搬进 IRAM，实测约 100 KB，占了一半，而 NimBLE 的控制器（`libbtdm_app` 约 15 KB + phy）只是最后那根稻草。现在那个 Kconfig 是关的（见 [sdkconfig.defaults](sdkconfig.defaults) 那段注释）：这块屏 PARTIAL 模式经 40 MHz QSPI 推数据，瓶颈在总线不在混色。再遇到这个报错，先用 `xtensa-esp32s3-elf-nm` 或翻 `build/eebadge.map` 的 `.iram0.text` 段看谁在占，而不是去找哪行代码写错了。

门控标志有两种，**加新外设用后者**：

- `CONFIG_EEBADGE_*`（Kconfig）：屏和触摸在用。因为要在 `CMakeLists.txt` 里按它决定 `REQUIRES` 哪个触摸驱动组件——CMake 读得到 Kconfig，读不到 `board.h`。
- `BOARD_HAS_*`（board.h 里的宏）：IMU/RTC/codec/PMIC/按键在用。纯 C 层门控，不需要 CMake 参与，就不必为每个器件都增设一个 Kconfig 项。芯片未装配时对应的 `bsp_*_init()` 返回 `ESP_ERR_NOT_SUPPORTED`，而不是让链接失败。

### 新增一块板

1. 建 [components/bsp_eebadge/boards/](components/bsp_eebadge/boards/)`<新板>/board.h`，照 `eebadge_v1/board.h` 填引脚/几何/`BOARD_HAS_*` 宏。
2. 在 [components/bsp_eebadge/Kconfig](components/bsp_eebadge/Kconfig) 的 `choice` 加一项，`select` 出它的能力标志。
3. 在 [boards/board_select.h](components/bsp_eebadge/boards/board_select.h) 加一个 `#elif CONFIG_EEBADGE_BOARD_<新板>` 分支。
4. flash 布局不同就加 `partitions/partitions_<n>mb.csv`，在对应 `sdkconfig.defaults.<target>` 指过去。
   **改现有代码：零。**

### 换一个芯片

通过本地 `build_utf8.bat set-target <chip>` 选择目标，并加 `sdkconfig.defaults.<chip>`（PSRAM/cache/flash）。IDF 自动合并芯片配置；BSP 或依赖组件如有芯片能力差异，仍需按实际支持情况适配。

S31 后续采用同主线新增 board 和 `sdkconfig.defaults.esp32s31`，使用独立构建目录，bring-up 期间用短期分支。board 管引脚、屏幕和已装配外设，`IDF_TARGET` 管芯片平台；Kconfig 应限制 board 与芯片的合法组合。不要直接把 S3 的 PSRAM/cache 参数套到 S31。ESP-IDF v6.1 对 S31 属于[预览支持](https://github.com/espressif/esp-idf/releases/tag/v6.1)，需要 `--preview` 参数（可用 `build_utf8.bat --preview --list-targets` 查看）。完整器件型号、外设可用性和电源/按键电平需板到后确认；当前尚未加入 S31 板型。

## 新增一个页面

页面是自包含模块，实现 `build` + 可选 `destroy` / `on_notify`，注册进管理器（[lv_lib_pm.h](components/ui/common/lv_lib_pm.h)）。UI 层的详细 API 说明、目录规范、与业务层通信的规则、硬性限制，见 [components/ui/README.md](components/ui/README.md)。

菜单内部的子界面使用 `ui_menu_view_t` 和 `ui_menu_host_push/pop`，不创建独立 screen，顶部横线始终由 Host 管理。以下仅适用于全局页面：

1. `components/ui/pages/<group>/` 新建 `ui_page_foo.c/.h`，定义 `const lv_lib_pm_page_t ui_page_foo = { .name="foo", .build=build, ... };`
2. [components/ui/ui.c](components/ui/ui.c) 里 `lv_lib_pm_register(&ui_page_foo);`
3. [components/ui/CMakeLists.txt](components/ui/CMakeLists.txt) 的 `SRCS` 加 `pages/<group>/ui_page_foo.c`。
4. 页面跳转按场景选用：
   - **横向切换**（tab 之间、首页↔子页替换）用 `lv_lib_pm_goto("foo")`——会清空返回栈，因为旧的返回路径不再指向"回家"的路；`lv_lib_pm_next()`/`lv_lib_pm_prev()` 按注册顺序循环切换，同样清栈。
   - **往下钻取子菜单**（如 设置 → 网络设置 → WiFi 详情）用 `lv_lib_pm_push("foo")`，会把当前页压栈；对应的返回按钮调用 `lv_lib_pm_pop()` 弹栈返回上一页。`lv_lib_pm_can_pop()` 可用来判断当前是否该显示返回按钮。
   - 栈深度上限 `LV_LIB_PM_MAX_STACK`（现为 8）、页面注册上限 `LV_LIB_PM_MAX_PAGES`（现为 24）都在 [lv_lib_pm.c](components/ui/common/lv_lib_pm.c) 顶部，页面/菜单层级继续变多时相应上调。

### `destroy()` 的契约（踩过一次崩溃）

页面切换的顺序是**先跑旧页的 `destroy()`，再 build 新页**，两者都在动画开始之前同步完成。由此两条硬规则：

- **`destroy()` 只许丢掉自己对控件的引用（指针置 NULL）、删掉自己建的 `lv_timer`，不许碰控件内容。** 控件本身属于将要离开的那个 screen，由 LVGL 在动画结束时释放，动画期间照常显示。
- **不要把 `destroy()` 推迟到动画之后。** 曾经这么做过（一次性定时器，`ANIM_MS + 20`），理由是「动画期间它的 screen 还在屏上」。那个理由站不住，而且会崩：`lv_screen_load_anim()` 带 `auto_del=true`，动画一结束 LVGL 就 free 掉整棵旧 screen，而定时器排在那之后 20 ms 才把控件指针清成 NULL。这 20 ms 里 `ui_poll_timer`（50 ms 周期）有足够机会跑到，看到一个非 NULL 但已经 free 的 `s_battery_label`，于是 `lv_label_set_text_fmt` → `lv_obj_invalidate` → `LoadProhibited`。表现是「离开主页就重启」，而回溯指向 LVGL 内部，看不出是生命周期问题。

先 destroy 再 build 的顺序本身也是必须的：反了的话两页会同时持有那份共享的静态状态，后跑的 `destroy` 会把新页刚填好的指针清成 NULL —— 主页和充电页都通过 `ui_page_home_panel_set_battery` / `ui_page_charge_set_battery` 共享这种状态。

## 命名规范

| 前缀 | 含义 | 举例 |
|------|------|------|
| `lv_lib_*` | 自研的、基于 LVGL 但独立于官方 API 的可复用库 | `lv_lib_pm`（页面管理器）、`lv_lib_anim`（动画封装） |
| `lv_i18n_*` | i18n 多语言专用 | `lv_i18n_get`、`lv_i18n_set_lang` |
| `ui_page_*` | UI 层具体页面模块 | `ui_page_home`、`ui_page_charge` |
| `app_*` / `task_*` | 业务层 | `app_ui_post`、`task_pmic_start` |
| `bsp_*` | 板级支持包稳定 API | `bsp_display_start` |

`lv_lib_*` 不用裸 `lv_` 前缀，是为了不让人误以为是 LVGL 官方 API；也特意不叫 `pm_*`，因为它和 ESP-IDF 电源管理的标准缩写 `esp_pm_*` 太像，容易读错、补全时混在一起。

## 新增一个业务任务

1. `components/app/tasks/` 新建 `task_foo.c/.h`，用 `app_bridge` 的三条通道之一与 UI 通信，**不要直接调 UI**。选哪条按上面「三条通道」的判据来，实际写新任务时绝大多数落在后两条：连续测量的量（传感器、电量）用 `app_snapshot_*_publish()`，离散状态变化用 `app_event_post()`，`app_ui_post()` 只在「漏掉一个中间值就算出错」时才用。
2. [components/app/app.c](components/app/app.c) 的 `app_start()` 里起任务。
3. [components/app/CMakeLists.txt](components/app/CMakeLists.txt) 加源文件。

## 已知待完善项（TODO）

以下是目前已经想清楚方向、但还没有实现的框架改动，先记录下来，等对应功能真正要落地时再动手：

- **字体视觉待完善**：当前 CJK 字体及其中的英文、中文观感不理想；后续统一选择中英文字体、字重、字号和回退关系，检查混排基线与间距。当前字形覆盖不代表视觉定稿；更换后仍须同批生成各字号子集，并核查 OTA 槽余量。
- **`app_ui_msg_t` 改成 tagged union**：[app_bridge.h](components/app_bridge/include/app_bridge.h) 里现在只有一个占位成员（`reserved`，因为 C 不允许空结构体）——电量已经移去快照通道，这条队列暂时没有生产者。第一个真实生产者应该删掉占位成员，同时改成 `{ msg_type; union { ... }; }` 的形式：只有一个成员时那个 tag 是纯开销，有两个时它就是「消费者知道该读哪个字段」和「消费者靠猜」的区别——零到底是"这次没填"还是"真的是 0"，光看结构体分不出来。注意 IMU 和电量都**不属于**这个场景，它们走通道 3 的快照。**OTA 进度也不属于**——本来以为它会是第一个生产者，实现时按判据推翻了，理由见上面「进度为什么不走数据队列」。
- **手机图传的 UI 侧**：统一升级与传图 View 已实现两类进度及结果，`svc_assets` 收完广播 `APP_EVT_ASSETS_CHANGED`，Home 继续丢缓存重建壁纸。待完成新界面的板上实传、退出取消与性能验收；`tools/assets_push.py` 仍是手机的测试替身。
  **编码必须在手机侧做**：设备只收打包好的 EEGF bank。让设备去解 JPEG/GIF 再压 zlib 是把手机的算力问题搬到 240 MHz 的芯片上，还要额外的 PSRAM 中转。
- **`storage` 要不要上文件系统**：**逐个增删已经不需要它了** —— 删除走的是标记位（slot 的 `flags` 置 `DELETED`，一个字节都不搬），写入侧用 first-fit 把洞用回去（见 [components/asset_store/README.md](components/asset_store/README.md)）。这条 TODO 原来的理由是「删中间一个 slot 要把后面全搬一遍」，那个前提已经不成立。<br>剩下的唯一动机是**碎片**：first-fit 只在洞装得下时才用它，一串「删大图、传小图」之后会剩下若干用不上的碎洞，而当前没有 compaction。真遇到再评估 LittleFS（wear leveling 比 SPIFFS 好，ESP-IDF 有 `esp_littlefs` managed component），别为了兼容 CSV 里那个 `spiffs` subtype 而选 SPIFFS —— subtype 只是个标签。
- **当前分区为 3 MiB × 2 + 5 MiB storage + 4992 KiB 应用包库**：BLE/USB 固件保留未压缩字体和原图标，签名镜像约 2.63 MiB，每槽余 380 KiB。素材与应用目录均保留 16 个条目上限。容量与未来迁移约束见 [双通道说明](tools/OTA_TRANSPORTS.md)。
- **把剩下的外设接到上层**（BSP 已就绪，硬件实测后再动）。按上面 R2/R3 分好了归属，剩下的是照着做：
  - ~~**音量 → `svc`**~~：已接通。[svc_settings.c](components/svc/svc_settings.c) 的 `svc_settings_volume_set()` 现在会调 `bsp_audio_set_volume()`。音频还没 init 过时这一步必然失败，按设计只警告、值照记（下次真出声时带上）——所以拖滑块永远不会白拖。
  - **电量 → `app`，已经接上真实读数**：[task_pmic.c](components/app/tasks/task_pmic.c) 每 5 s 读一次 `bsp_pmic_get_status()`，把百分比 `app_snapshot_battery_publish()` 覆盖写，UI 侧 `ui.c` 的 `ui_poll_timer` 取快照喂 `ui_page_home_panel_set_battery()`。低电量走 `APP_EVT_LOW_BATTERY`，充电器插拔走 `APP_EVT_CHARGING_CHANGED`（带 `app_charging_t` payload），两者都是离散状态变化，按 R2 走广播而不是塞进队列。UI 侧目前只打 LOG，等页面要画充电图标时把那两个 `case` 改成投 `UI_NOTIFY_*` 即可。
    - 电量最初在通道 1（队列）上，是因为早期要用一个假数据源验证队列通路是真的在跑。它现在移到了快照，因为按 R2 的判据它本来就属于那里——状态栏画的是"现在"。这是判据的一个实例，不是例外。
    - `percent` 为 -1 表示板上没装电池、只靠 USB 在跑，这是合法状态。快照照样发布这个值（否则消费者会永远等一个不会来的数），由页面决定显示成 `--` 而不是 `-1%`。
    - 要「打开页面时读一次完整状态」的场景用 [svc_power.h](components/svc/include/svc_power.h) 的 `svc_power_battery_get()`：返回电量、电压 mV、充电中、USB 在位、充电阶段中文名。它每次都真走 I2C，**不要放进每帧都跑的 LVGL 回调**——这条总线上还挂着触摸控制器。持续显示用快照。
    - 电源参数由 `svc_power.c` 持有：充电限流 300 mA、开机长按 512 ms、关机长按 4 s、低电告警 15%、保护关机 5%。`main` 在 UI 和采集任务启动前串行调用 `svc_power_init()`；某项失败仍尝试其余项，返回第一个错误并继续启动采集。成功后重复初始化不重写参数。寄存器在电池断开后可能复位，因此每次启动应用策略。
    - 充电模式由板型描述（`BOARD_PMIC_CHARGER_IS_SWITCHING`），产品限流由 `SVC_POWER_CHARGE_CURRENT_MA` 指定，须与实际电池规格匹配。采集任务通过 `svc_power_battery_warn_percent_get()` 读取同一策略中的告警阈值，不持有重复配置，也不写保护寄存器。
  - **RTC → 不用接**：`bsp_rtc_init()` 已经 `settimeofday()`，UI 直接用标准 `time()`/`localtime()`。只有将来要做「设置里改时间」的页面，才需要加一个 svc 写接口。
  - **IMU 和用户键事件链路已实测通过**（见下条）；KEY 新交互已接入，板上行为验收待完成，摇一摇仍待绑定功能。
- **摇一摇与电源键短按尚待定义**。用户键 SW1 已接入单按返回、双击删除模式、仅纯 Home 长按锁定 / 解锁，具体规则见“用户操作”。`APP_EVT_BUTTON_POWER` / `APP_EVT_SHAKE` 仍保留日志验证入口；新增行为应在 LVGL 锁保护下分发给当前 UI，不能从事件线程无锁访问 widget。
  - 用户键（SW1）现在给三个手势：**短按 / 双击 / 长按**，一次物理操作只出一个事件。代价是双击带来的：短按不再在松手瞬间上报，要等满双击窗口（`app_button.c` 里 `APP_BUTTON_DOUBLE_CLICK_MS`，现在 300 ms）确认没有第二下才发。长按和双击都在**按下时**就发（用户已经表达完意图，再等松手会显得迟钝）。不想要这个延迟就把那个宏改成 0，双击随之关闭、短按回到松手即报。
  - 电源键（SW2）：`BOARD_HAS_BUTTON_POWER=1`，BSP 侧代码已就绪（走的就是 SW1 那套多键逻辑）。但**当前固件读不到它**：原理图上那条经 Q1 到 GPIO3 的读取支路，实测 PMIC_PWRON 静态只有 0.98 V、低于 2N7002 的栅极阈值，Q1 不导通，GPIO3 恒低。换一颗 Vgs(th) 更低的 MOS 管即可解决——这不是设计错误，是选型偏保守。长按开关机由 AXP2101 硬件执行、不需要固件参与，所以一直是有效的；差的只是「短按电源键」这个交互。`APP_EVT_BUTTON_POWER` 这个 id 已预留在 `app_bridge.h` 里。
- **IMU 按需降速/关闭**。现在 [task_imu.c](components/app/tasks/task_imu.c) 无条件常开采样，但挂坠大部分时间停在表盘页，那时只有摇一摇需要数据（~5 Hz 的手势，`BSP_IMU_RATE_LOW` 就够），只有游戏页才需要 `NORMAL`/`HIGH`。BSP 侧的钩子已经有了（`bsp_imu_set_rate()` / `bsp_imu_enable(false)`），缺的是**谁来通知**：游戏页在 `ui` 层，不能直接叫 `app`（R4 第 2 条），所以要么加一个「请求高采样率」的广播事件让 `task_imu` 订阅，要么 `task_imu` 自己分两档（空闲 `LOW`，收到某个信号切 `NORMAL`）。这是省电项，不影响功能，所以放在硬件实测之后再定。
- **重力球一类游戏页面**：数据侧已经就绪，[task_imu.c](components/app/tasks/task_imu.c) 以 `IMU_RATE`（默认 `BSP_IMU_RATE_NORMAL`，约 62 Hz）往 `app_snapshot_motion_publish()` 覆盖写。游戏页面在自己的 `lv_timer` 里 `app_snapshot_motion_get()` 取当前姿态即可（timer 回调在 LVGL 任务内，不用加锁）。不要为此改成往 UI 队列推数据，原因见上面「通道 3」。
- **`pages/` 按功能分子目录**：页面规模扩大到 10+ 且需要分组菜单（如"设置"下面挂多个二级页）时，建议把 `pages/` 从当前的扁平结构改成按功能分子目录（如 `pages/settings/`、`pages/gallery/`），每个页面仍然只需要导出一个 `const lv_lib_pm_page_t ui_page_xxx`，在 `ui.c` 统一 `lv_lib_pm_register`；这是纯组织性调整，可以随着页面增加逐步迁移，不需要一次性搬完。


应用发布版本统一采用 app.json.version 整数；ZIP 命名与 ABI/AOT 兼容注意事项见 [SDK 版本管理](tinyrt-sdk/specs/version-management.md)。应用大厅不展示版本。
