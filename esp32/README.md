# EEBadge — ESP32-S3 固件

基于 **Waveshare ESP32-S3-Touch-AMOLED-1.75C** 的 EEBadge 实机固件。
包含 Launcher、Wallpaper、Weather 八场景、Pomodoro 和 Codex Usage 离线演示，
严格按 `main → BSP / app_events → Domain / Provider / Task → UI Controller / View /
Animation` 分层。

## 硬件规格

| 项目 | 参数 |
|------|------|
| MCU | ESP32-S3（八线 PSRAM 8MB，Flash 32MB，240MHz） |
| 屏幕 | 1.75" AMOLED，466×466，控制器 **CO5300**，QSPI 接口，RGB565 |
| 触摸 | 电容触摸，控制器 **CST9217**，I2C |

引脚/几何/控制器定义在**板级 profile** [components/bsp_eebadge/boards/eebadge_s3/board.h](components/bsp_eebadge/boards/eebadge_s3/board.h)（不再散落在公共头文件里）：

```
I2C:   SDA=15  SCL=14  (port 1, 400kHz)
LCD:   QSPI SPI2_HOST  CS=12 PCLK=38 D0~3=4/5/6/7 RST=1
Touch: RST=2  INT=11  (复用上面的 I2C 总线)
```

## 架构分层

```
┌────────────────────────────────────────────────────────┐
│ ui / app / app_events   与芯片、引脚、能力无关            │  永不随板子变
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

组件依赖（无环）：`main → {ui, app, bsp_eebadge, app_events}`；`ui → {bsp_eebadge, app_events, lvgl}`；`app → {app_events}`；`app_events` 是叶子（只依赖 esp_event/freertos）。**ui 与 app 互不依赖**，靠 app_events 解耦。

铁律：**bsp_eebadge 公共 API 之上的任何代码，都不许知道芯片型号、PSRAM 大小或引脚号。**

## 驱动策略

| 部件 | 来源 |
|------|------|
| CO5300 屏 | `espressif/esp_lcd_co5300`（官方 registry） |
| CST9217 触摸 | 本地 vendored 于 `components/esp_lcd_touch_cst9217`（官方无，Apache-2.0，去 waveshare 前缀） |
| LVGL 对接 | `espressif/esp_lvgl_adapter`（官方） |
| 板级 glue | 自写 `bsp_eebadge` |

## 多任务通信（关键）

LVGL **不是线程安全**的：同一时刻只能一个任务碰它。`esp_lvgl_adapter` 跑了一个专属 LVGL 任务，并提供 `bsp_display_lock/unlock`。据此本工程用**混合双通道**（都封装在 `app_events`）：

**通道 1 — 队列（业务→UI 高频数据，无锁）**
业务任务 `app_ui_post()` 塞数据进队列；UI 侧一个 `lv_timer` 周期抽干并更新界面。timer 回调**跑在 LVGL 任务内**，所以更新 widget **不用加锁**。

状态和命令都使用带 `version/size/app_id/type/sequence/timestamp` 的固定长度值对象。
业务侧只有一个 20 ms runtime task；`esp_event` handler 只做零等待入队。UI 侧只有
一个 20 ms LVGL timer 抽取状态，Controller 不直接访问 Domain 或 Provider。

**通道 2 — esp_event（系统级/广播事件）**
如切语言、低电量、BLE 连接等。`app_event_post()` 广播，handler 在 **event loop 任务**里跑——**不是** LVGL 任务，所以 handler 里碰 LVGL **必须**先 `bsp_display_lock()`：

```c
static void on_lang_changed_evt(void *a, esp_event_base_t b, int32_t id, void *d) {
    bsp_display_lock(0xFFFFFFFF);   // handler 不在 LVGL 任务，必须加锁
    lv_lib_pm_notify_lang_changed();
    bsp_display_unlock();
}
```

选择准则：**高频数据流走队列，离散广播事件走 esp_event。**

## 文案与字体

产品 App 当前统一使用英文，避免 Weather/Pomodoro 出现缺字方框。九档 LVGL 字体
位于 `components/ui/fonts/`，语料、生成器版本和 SHA-256 由 `font-lock.json`
固定；图片由 `assets-lock.json` 固定。验证命令：

```powershell
.\tools\fonts\verify-fonts.ps1
```

## 构建 / 烧录

> ⚠️ 这块板是 ESP32-**S3**。首次务必先 `set-target`，否则默认成 esp32、目标不匹配导致依赖解析失败。

```powershell
cd EEBadge\esp32
.\tools\bootstrap.ps1
.\tools\doctor.ps1 -Port COM3
.\tools\build.ps1 -Clean
.\tools\flash.ps1 -Port COM3
.\tools\monitor.ps1 -Port COM3
```

工具链、缓存、构建产物和内容寻址 manifest 都保存在 `esp32/` 内。烧录、监视和
调试不会隐式重建；源码或产物发生变化时必须重新执行 `build.ps1`。

上电流程：启动淡入 → Launcher。左右滑动只切换 App 卡片并等待触摸释放，独立点击
才进入 App，长按 App 圆面返回。Weather 使用最新 Simulator 沉浸式大图标，每 7 秒
自动轮转并支持左右手动切换；Pomodoro 的时间 roller 只在释放时
提交；Codex Usage 的 Refresh 在四组离线数据间切换，不启动 Wi-Fi/蓝牙。

## 多板 / 多芯片移植

四个维度各归其位，互不纠缠：

| 变量 | 归属 | 机制 |
|------|------|------|
| 芯片 + PSRAM + cache | `sdkconfig.defaults.<target>` | IDF 按 `IDF_TARGET` 自动合并 |
| flash 容量布局 | `partitions/*.csv` | `CONFIG_PARTITION_TABLE_CUSTOM_FILENAME` |
| 引脚 + 装配的控制器 | `boards/<board>/board.h` | Kconfig 板子选择 |
| 能力（有无 PSRAM/触摸…） | Kconfig 标志 | 代码 `#if` 门控 |

**能力驱动，而非芯片驱动**：BSP 里 LVGL 缓冲按 `#if CONFIG_SPIRAM` 决定 PSRAM 大双缓冲还是内部 SRAM 小单缓冲；触摸按 `#if CONFIG_EEBADGE_HAS_TOUCH` 决定是否初始化。这样无 PSRAM 的芯片、无触摸的板子都能启动。

### 新增一块板

1. 建 [components/bsp_eebadge/boards/](components/bsp_eebadge/boards/)`<新板>/board.h`，照 `eebadge_s3/board.h` 填引脚/几何/`BOARD_HAS_*` 宏。
2. 在 [components/bsp_eebadge/Kconfig](components/bsp_eebadge/Kconfig) 的 `choice` 加一项，`select` 出它的能力标志。
3. 在 [boards/board_select.h](components/bsp_eebadge/boards/board_select.h) 加一个 `#elif CONFIG_EEBADGE_BOARD_<新板>` 分支。
4. flash 布局不同就加 `partitions/partitions_<n>mb.csv`，在对应 `sdkconfig.defaults.<target>` 指过去。
   **改现有代码：零。**

### 换一个芯片

`idf.py set-target <chip>` + 加 `sdkconfig.defaults.<chip>`（PSRAM/cache/flash）。IDF 自动合并，组件代码不动。

## 新增一个 App

1. 在 `components/app/domain|providers|tasks` 实现纯业务和快照发布。
2. 在 `components/ui/apps/<app>/` 分离公开描述符、Controller 与 View；动画放到
   `components/ui/animations/<app>/`。
3. 页面实现 `build/destroy/on_enter/on_leave`，进入时发送 `REQUEST_STATE`。
4. 页面与 Launcher 适配器遵循远端框架的 `ui_page_<name>.c/.h` 命名，公开
   `lv_lib_pm_page_t`，并通过 `lv_lib_pm_*` API 导航。
5. 在 `ui.c` 注册公开 `ui_app_descriptor_t` 和页面；Launcher 不 include 私有头。

页面生命周期、返回栈、i18n 生成器、字体角色和命名规范见
[`components/ui/README.md`](components/ui/README.md)。

## 新增一个业务任务

1. `components/app/tasks/` 新建纯 task 模块，不自行创建 FreeRTOS task。
2. 在 `task_runtime.c` 的统一 20 ms loop 中调度并非阻塞发布快照。
3. 事件 handler 只允许 `xQueueSend(..., 0)`，业务 task 不得调用 LVGL。
