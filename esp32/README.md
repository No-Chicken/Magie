# EEBadge — ESP32-S3 固件

这是 `main / landin-dev` 混合集成后的固件：保留 `main` 的 LVGL 9.5、
全局 Settings Sheet 和服务层，同时恢复 typed events、四个应用、Wallpaper
存储/动画/BLE/Rebind 能力。Launcher 是唯一常驻根页面，Launcher 的 Wallpaper
入口创建唯一的 Wallpaper 页面。

## 支持的板卡

| Profile | 默认 | Flash / 分区 | 触摸 | 显示 |
|---|---:|---|---|---|
| `eebadge_v1` | 是 | 16 MiB；8 MiB app + 7 MiB SPIFFS | CST820（CST816S 兼容驱动） | CO5300，466×466 RGB565，LCD QSPI 80 MHz |
| `eebadge_s3` | 否 | 32 MiB；8 MiB app + 23 MiB SPIFFS v2 | CST9217 | CO5300，466×466 RGB565，LCD QSPI 40 MHz |

两块板都使用 ESP32-S3、8 MiB octal PSRAM、PSRAM 双全屏 LVGL buffer 和
深度为 2 的 QSPI transaction queue、最多 8 行的有界 transfer，以及固定
64 KiB 内部 DMA/控制内存保留。V1 的 LCD 80 MHz 来自已验证的上游板卡更新；S3
保持 40 MHz，必须完成 S3 信号完整性实测后才能提高。构建/烧录参数中的
`flash_freq=80m` 描述外部 Flash 总线，不是 LCD QSPI pixel clock。当前显示路径
使用 `ESP_LV_ADAPTER_TEAR_AVOID_MODE_NONE`，不启用 TE sync 或 direct PSRAM DMA。
引脚、方向和装配控制器分别定义在
[V1 profile](components/bsp_eebadge/boards/eebadge_v1/board.h) 与
[S3 profile](components/bsp_eebadge/boards/eebadge_s3/board.h)，上层不得读取
板级私有定义。

### S3 分区迁移

Legacy recovery uses `partitions/partitions_32mb.csv`; moving to v2 requires a
full-device reflash, explicit storage erase, and data migration.

`partitions/partitions_32mb.csv` 只保留作旧版恢复；生产 S3 profile 使用版本化的
`partitions/partitions_32mb_v2.csv`。旧布局是 4 MiB app + 27 MiB storage，v2
改为 8 MiB app + 23 MiB storage，因此升级必须做整片重刷和数据迁移。先备份需
保留的壁纸并把设备置于下载模式；再在 `esp32/` 的**同一个 PowerShell** 中加载
项目锁定环境并选择以下一种擦除方式：

```powershell
. .\tools\common.ps1
$projectRoot = Get-EEBadgeProjectRoot
$lock = Read-EEBadgeEnvironmentLock -ProjectRoot $projectRoot
$layout = Get-EEBadgeEnvironmentLayout -ProjectRoot $projectRoot
Enter-EEBadgeIdfEnvironment -ProjectRoot $projectRoot -Lock $lock -Layout $layout
$python = (Get-Command python.exe -ErrorAction Stop).Source

# 二选一：整片擦除，或只擦完整 v2 storage
& $python -m esptool --chip esp32s3 --port <PORT> erase_flash
& $python -m esptool --chip esp32s3 --port <PORT> erase_region 0x810000 0x1700000
```

精确区间是 `[0x810000, 0x1f10000)`。擦除后重新生成 S3 profile 工件并运行
`tools/flash.ps1 -Board eebadge_s3 -Port <PORT>`，最后恢复或重新上传数据。

这是从旧分区迁移到 v2 的一次性例外。普通 `flash.ps1` 只写 bootloader、分区表和
app，不会擦除 storage，也不得隐式 `erase_flash`。仅普通刷写会在新 storage 区间
留下旧 SPIFFS 数据，而 fail-closed mount 不会替用户格式化这些非空数据。
整片擦除还会清除 NVS 中的 Owner、bond、设置与认证状态，完成后必须重新配置并
按 Owner 流程配对；仅精确擦 storage 可保留 NVS。

## 架构分层

```
┌────────────────────────────────────────────────────────┐
│ ui / app / app_events   与芯片、引脚、能力无关            │  永不随板子变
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

组件依赖保持无环：`main → {ui, app, svc, bsp_eebadge, app_events}`；
`ui → {bsp_eebadge（仅公共显示/壁纸读取 API）, app_events, svc, lvgl}`；
`app → {app_events, eebadge_storage, wallpaper_animation}`；
`svc → {bsp_eebadge, eebadge_storage, esp_timer, esp_hw_support}`；
`bsp_eebadge` 按 profile 只选择 V1 的 `eebadge_touch_cst820`（registry
`esp_lcd_touch_cst816s`）或 S3 的 `esp_lcd_touch_cst9217`；`app_events` 是叶子。
**ui 与 app 互不依赖**，靠固定长度 typed values 解耦；`app` 不依赖 BSP。

铁律：**bsp_eebadge 公共 API 之上的任何代码，都不许知道芯片型号、PSRAM 大小或引脚号。**

## 驱动策略

| 部件 | 来源 |
|------|------|
| CO5300 屏 | `espressif/esp_lcd_co5300`（官方 registry） |
| CST820 触摸 | `espressif/esp_lcd_touch_cst816s`（profile-scoped registry 依赖） |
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
static void on_app_event(void *a, esp_event_base_t b, int32_t id, void *d) {
    // app_event_id_t -> ui_notify_id_t 的映射只在这一处，页面因此不必知道
    // 通知是从 esp_event 来的。
    bsp_display_lock(0xFFFFFFFF);   // handler 不在 LVGL 任务，必须加锁
    lv_lib_pm_notify(notify_id, d);
    bsp_display_unlock();
}
```

选择准则：**高频数据流走队列，离散广播事件走 esp_event，有当前值的状态走 svc（同步调用），不要走队列**——队列是单向的，页面 `build()` 无法从队列读回当前值，只有 svc 这种"随时可查当前值"的同步接口才行（见 `ui_settings_panel.c` 里 `svc_settings_brightness_get()` 的用法）。同步调用为什么安全：`esp_lvgl_adapter` 的锁是递归的（`xSemaphoreCreateRecursiveMutex`），从已持锁的 LVGL 回调（比如滑块的 `VALUE_CHANGED` 事件）里再调 svc、svc 内部再取一次显示锁，不会死锁。

## 文案与字体

产品 App 当前统一使用英文，避免 Weather/Pomodoro 出现缺字方框。九档 LVGL 字体
位于 `components/ui/fonts/`，语料、生成器版本和 SHA-256 由 `font-lock.json`
固定；图片由 `assets-lock.json` 固定。验证命令：

运行时行为不变：`lv_i18n_set_lang()` 切语言并广播 `APP_EVT_LANG_CHANGED`，UI 收到后 `lv_lib_pm_notify(UI_NOTIFY_LANG_CHANGED, ...)` 触发当前页的 `on_notify`（通常一行 `ui_retranslate(lv_screen_active())`）。

- **新增词条**：`strings.csv` 加一行，填满每一列。不用碰任何 `.c`/`.h`。
- **新增语言**：表头加一列，把每一行对应格子填上。**漏填直接构建失败**，不会留到运行时才发现是空字符串。

键是编译期枚举（`LV_I18N_<KEY>`），改名/删键会在编译期报错而不是运行时静默失效。想让编辑器立刻认出新枚举，可以手动跑一次生成器：

```bash
cd components/ui && python i18n/gen_i18n.py i18n/strings.csv common
```
```powershell
.\tools\fonts\verify-fonts.ps1
```

## 构建、测试与烧录

项目锁定 ESP-IDF `v5.5.4`（commit
`735507283d5b2f9fb363a1901172dbd9e847945d`）。Windows 控制台需启用 UTF-8；
V1/S3 的 Component Manager 共享 `managed_components/`，所以两个 profile 必须
串行构建。

```powershell
cd EEBadge\esp32
$env:PYTHONUTF8 = '1'
$env:PYTHONIOENCODING = 'utf-8'
.\tools\bootstrap.ps1

# 默认板：V1 / 16 MiB / CST820
.\tools\build.ps1 -Board eebadge_v1 -Clean

# 可选板：S3 / 32 MiB v2 / CST9217
.\tools\build.ps1 -Board eebadge_s3 -Clean

# 完整自动化门禁
powershell.exe -NoProfile -ExecutionPolicy Bypass `
  -File tests\run-tests.ps1 -Suite all
```

`build.ps1` 为两个 profile 分别生成 `build-v1`/`build-s3`、
`sdkconfig.v1`/`sdkconfig.s3` 和内容寻址 manifest，并在配置阶段拒绝板型、Flash
容量和分区表混搭。`flash.ps1`、`monitor.ps1` 与调试工具不会隐式重建；源码变化后
必须先重新执行对应 profile 的 build。烧录前用 `doctor.ps1 -Port COMx` 核对设备，
再显式选择同一 profile，例如
`.\tools\flash.ps1 -Board eebadge_v1 -Port COMx`；S3 则改为
`-Board eebadge_s3`。每个设备工具都会拒绝提交、源码摘要或哈希不匹配的产物。

当前页面拓扑：

```text
startup -> launcher (only resident root)
launcher -> wallpaper / weather / pomodoro / codex_usage
app back -> launcher at the same selected item
top-edge down on any page -> one global Settings Sheet overlay
non-top down on wallpaper -> delete menu
```

每次从 Launcher 进入 Wallpaper 都创建一个原生 View 和一个 page-scoped Runtime
visit，立即发送一次新的 catalog 请求，并由 paced timer 每个 tick 最多预热三个槽位
中的一个。离开时先隐藏 native `lv_image` 并把 source 清为 `NULL`，再销毁 cache、
player、timers 和 frame tokens。`wallpaper_surface` 只是 View 私有的 native image /
lifetime helper，不是页面、常驻根或第二种 presentation。Wallpaper visit 显式拥有
BLE radio；页面未激活时不会构造 UI Runtime 或预热资源。

Settings Sheet 由 `lv_layer_top()` 的全局 12px 手势传感器驱动，不注册页面私有的 indev scroll recognizer。
viewport 固定在 `y=0`，以 `0`/运行时高度作为开/关 scroll offset，content 后放置
等高 spacer。中间位置释放时使用 250 ms scroll settle；端点释放可立即 settled。
按下和拖动期间始终保持壁纸 obscured，释放后若有动画则保持到 settle 完成；只有
释放后的最终 settled 状态才能解除。

当前纠正设计见
[`2026-08-15-launcher-root-single-wallpaper-design.md`](../docs/superpowers/specs/2026-08-15-launcher-root-single-wallpaper-design.md)；
较早的 Wallpaper-root 设计仅作为历史记录保留。

Wallpaper 单对象上限为 5 MiB，保留 64 KiB 安全余量，上传 manifest 最多八项；
可接收容量、FIFO 回收量和 Storage Info 均由运行时 SPIFFS 几何计算，不按板名硬编码。
完整自动化结果及尚未执行的双板实机矩阵见
[集成交接](../docs/handover/2026-08-11-main-dev-hybrid-integration.md)。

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

页面是自包含模块，实现 `build` + 可选 `destroy` / `on_notify`，注册进管理器
（[lv_lib_pm.h](components/ui/common/lv_lib_pm.h)）。UI 层的生命周期、依赖方向、
手势所有权与业务通信规则见[固件架构规范](../docs/architecture/firmware-architecture.md)。
1. 在 `components/app/domain|providers|tasks` 实现纯业务和快照发布。
2. 在 `components/ui/apps/<app>/` 分离公开描述符、Controller 与 View；动画放到
   `components/ui/animations/<app>/`。
3. 页面保持 `build/destroy/on_notify` 四字段描述符；App descriptor 通过 page-manager observer 接收 activate/deactivate，进入时发送 `REQUEST_STATE`。
4. 页面与 Launcher 适配器遵循远端框架的 `ui_page_<name>.c/.h` 命名，公开
   `lv_lib_pm_page_t`，并通过 `lv_lib_pm_*` API 导航。
5. 在 `ui.c` 注册公开 `ui_app_descriptor_t` 和页面；Launcher 不 include 私有头。

页面生命周期、返回栈、i18n 生成器、字体角色和命名规范见
[固件架构规范](../docs/architecture/firmware-architecture.md)。

## 新增一个业务任务

1. `components/app/tasks/` 新建纯 task 模块，不自行创建 FreeRTOS task。
2. 在 `task_runtime.c` 的统一 20 ms loop 中调度并非阻塞发布快照。
3. 事件 handler 只允许 `xQueueSend(..., 0)`，业务 task 不得调用 LVGL。

## Wallpaper navigation final contract

Wallpaper navigation uses the app_events-owned durable capacity-8 lane; Task owns committed selection and immutable receipts, and Controller owns one active request plus a capacity-32 intent FIFO.

Design: `docs/superpowers/specs/2026-08-16-wallpaper-single-owner-navigation-design.md`.
