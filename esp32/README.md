# EEBadge — ESP32-S3 固件

基于 **Waveshare ESP32-S3-Touch-AMOLED-1.75** 硬件的 LVGL 应用骨架。分层清晰、自主可控，**不依赖 Waveshare 的整块 BSP**——板级代码自己写，屏驱用 Espressif 官方组件，触摸驱动本地维护。多任务、i18n 多语言、多板/多芯片可移植。

## 硬件规格

| 项目 | 参数 |
|------|------|
| MCU | ESP32-S3（八线 PSRAM 16MB，Flash 16MB，240MHz） |
| 屏幕 | 1.75" AMOLED，466×466，控制器 **CO5300**，QSPI 接口，RGB565 |
| 触摸 | 电容触摸，控制器 **CST9217**，I2C |

引脚/几何/控制器定义在**板级 profile** [components/bsp_eebadge/boards/eebadge_s3/board.h](components/bsp_eebadge/boards/eebadge_s3/board.h)（不再散落在公共头文件里）：

```
I2C:   SDA=15  SCL=14  (port 1, 400kHz)
LCD:   QSPI SPI2_HOST  CS=12 PCLK=38 D0~3=4/5/6/7 RST=39
Touch: RST=40  INT=11  (复用上面的 I2C 总线)
```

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

组件依赖（无环）：`main → {ui, app, svc, bsp_eebadge, app_events}`；`ui → {bsp_eebadge(仅 display_lock/unlock), app_events, svc, lvgl}`；`app → {bsp_eebadge, app_events}`（`app` 暂未用到 `svc`，不声明用不到的依赖）；`svc → {bsp_eebadge, nvs_flash, esp_timer}`（`svc` 刻意不依赖 lvgl，也不依赖 app_events——本次没有任何代码发送 `APP_EVT_SETTINGS_CHANGED`）；`app_events` 是叶子（只依赖 esp_event/freertos）。**ui 与 app 互不依赖**，靠 app_events 解耦。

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

```c
// 业务任务：只塞数据，不碰 LVGL
app_ui_msg_t m = { .counter = n }; app_ui_post(&m);
// ui.c 的 lv_timer 回调（LVGL 上下文，无需锁）
while (app_ui_receive(&m, 0) == ESP_OK) ui_page_main_set_counter(m.counter);
```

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

选择准则：**高频数据流走队列，离散广播事件走 esp_event，有当前值的状态走 svc（同步调用），不要走队列**——队列是单向的，页面 `build()` 无法从队列读回当前值，只有 svc 这种"随时可查当前值"的同步接口才行（见 `ui_page_settings.c` 里 `svc_settings_brightness_get()` 的用法）。同步调用为什么安全：`esp_lvgl_adapter` 的锁是递归的（`xSemaphoreCreateRecursiveMutex`），从已持锁的 LVGL 回调（比如滑块的 `VALUE_CHANGED` 事件）里再调 svc、svc 内部再取一次显示锁，不会死锁。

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

CJK 字体是用 `lv_font_conv` 生成的**子集**——只含 ASCII + `strings.csv` 里实际用到的汉字/假名，而不是整套字库（完整 CJK 字库单个字号就有好几 MB，塞不进 flash）。字体资产按**字号**命名（`font_cjk_18/24/36.c`），"哪个角色用哪个字号"的映射在 [fonts/ui_fonts.c](components/ui/fonts/ui_fonts.c) 的 role × script 表里，不在文件名里。

当前实测编译后占用（`.rodata`，不是 `.c` 源码体积——源码有 330 KB，但那是文本形式的字节数组）：

| 字体 | 角色 | 编译后 |
|------|------|--------|
| `font_cjk_18.c` | CAPTION | 8.7 KB |
| `font_cjk_24.c` | BODY | 13.5 KB |
| `font_cjk_36.c` | TITLE | 28.6 KB |
| | **合计** | **50.8 KB** |

体积随**字号平方**和**字数**增长。加一种新语言如果只是复用已有 script（如再来一种拉丁语言），字体零成本；如果引入新字形（韩语、泰语），三个字号都要重新生成，成本按上表估算。

**改了 CJK 词条后必须重新生成**，否则新字符在设备上显示为空白/方块，**编译期不报错**。`gen_i18n.py` 在构建日志里会打印每种语言需要的全部非 ASCII 字形，直接拷进 `--symbols`：

```bash
cd components/ui/fonts
# --symbols 要放【所有语言】用到的非 ASCII 字形（zh 和 ja 共用同一份 CJK 字体）。
# 下面这串是当前 strings.csv 对应的完整集合，改了 CSV 就用构建日志里打印的那串。
# 注意：.ttc 字体集合体不支持，必须用独立 .ttf。
for SIZE in 18 24 36; do
  npx -y lv_font_conv@1.5.3 --font "C:/Windows/Fonts/Deng.ttf" \
    --size $SIZE --bpp 4 --format lvgl --no-compress \
    -r 0x20-0x7F --symbols "さるウカタンー亮回定度戻数明置言設語计设语返" \
    --lv-font-name font_cjk_$SIZE -o font_cjk_$SIZE.c
done
# 生成后把每个文件的 #include "lvgl/lvgl.h" 改成 #include "lvgl.h"
```

三个字号必须**同一批一起重新生成**：漏掉一个，那个角色的文字会缺字，而其它角色正常——很难注意到。

字号本身（TITLE 36 / BODY 24 / CAPTION 18）需要在 [sdkconfig.defaults](sdkconfig.defaults) 里有对应的 `CONFIG_LV_FONT_MONTSERRAT_<size>=y`：拉丁语言直接用 Montserrat，`-DUI_NO_CJK_FONT` 的退回路径也用它，所以**两条路径都依赖这几个 Kconfig**。加一个新字号角色时记得一并加，否则链接期报 `lv_font_montserrat_NN` undeclared。

无字体资产时可 `-DUI_NO_CJK_FONT` 全部退回 Montserrat（CJK 显示为方块，拉丁语言正常）。

## 构建 / 烧录

> ⚠️ 这块板是 ESP32-**S3**。首次务必先 `set-target`，否则默认成 esp32、目标不匹配导致依赖解析失败。

```bash
cd EEBadge/esp32
idf.py set-target esp32s3     # 首次必须，触发依赖下载
idf.py build
idf.py -p <PORT> flash monitor
```

上电流程：开机页 "EEBadge" 淡入 → 主页（计数每秒跳，验证队列通道）+ Settings 按钮 → 设置页：拖滑条实时调背光、点 Language 按 en → zh → ja 循环切换并即时刷新（验证 esp_event 广播 + CJK 字体子集含假名）、Back 返回。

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

## 新增一个页面

页面是自包含模块，实现 `build` + 可选 `destroy` / `on_notify`，注册进管理器（[lv_lib_pm.h](components/ui/common/lv_lib_pm.h)）。UI 层的详细 API 说明、目录规范、与业务层通信的规则、硬性限制，见 [components/ui/README.md](components/ui/README.md)。

1. `components/ui/pages/` 新建 `ui_page_foo.c/.h`，定义 `const lv_lib_pm_page_t ui_page_foo = { .name="foo", .build=build, ... };`
2. [components/ui/ui.c](components/ui/ui.c) 里 `lv_lib_pm_register(&ui_page_foo);`
3. [components/ui/CMakeLists.txt](components/ui/CMakeLists.txt) 的 `SRCS` 加 `pages/ui_page_foo.c`。
4. 页面跳转按场景选用：
   - **横向切换**（tab 之间、首页↔子页替换）用 `lv_lib_pm_goto("foo")`——会清空返回栈，因为旧的返回路径不再指向"回家"的路；`lv_lib_pm_next()`/`lv_lib_pm_prev()` 按注册顺序循环切换，同样清栈。
   - **往下钻取子菜单**（如 设置 → 网络设置 → WiFi 详情）用 `lv_lib_pm_push("foo")`，会把当前页压栈；对应的返回按钮调用 `lv_lib_pm_pop()` 弹栈返回上一页。`lv_lib_pm_can_pop()` 可用来判断当前是否该显示返回按钮。
   - 栈深度上限 `LV_LIB_PM_MAX_STACK`（现为 8）、页面注册上限 `LV_LIB_PM_MAX_PAGES`（现为 24）都在 [lv_lib_pm.c](components/ui/common/lv_lib_pm.c) 顶部，页面/菜单层级继续变多时相应上调。

## 命名规范

| 前缀 | 含义 | 举例 |
|------|------|------|
| `lv_lib_*` | 自研的、基于 LVGL 但独立于官方 API 的可复用库 | `lv_lib_pm`（页面管理器）、`lv_lib_anim`（动画封装） |
| `lv_i18n_*` | i18n 多语言专用 | `lv_i18n_get`、`lv_i18n_set_lang` |
| `ui_page_*` | UI 层具体页面模块 | `ui_page_main`、`ui_page_settings` |
| `app_*` / `task_*` | 业务层 | `app_ui_post`、`task_demo_start` |
| `bsp_*` | 板级支持包稳定 API | `bsp_display_start` |

`lv_lib_*` 不用裸 `lv_` 前缀，是为了不让人误以为是 LVGL 官方 API；也特意不叫 `pm_*`，因为它和 ESP-IDF 电源管理的标准缩写 `esp_pm_*` 太像，容易读错、补全时混在一起。

## 新增一个业务任务

1. `components/app/tasks/` 新建 `task_foo.c/.h`，用 `app_ui_post()`（数据）或 `app_event_post()`（事件）与 UI 通信，**不要直接调 UI**。
2. [components/app/app.c](components/app/app.c) 的 `app_start()` 里起任务。
3. [components/app/CMakeLists.txt](components/app/CMakeLists.txt) 加源文件。

## 已知待完善项（TODO）

以下是目前已经想清楚方向、但还没有实现的框架改动，先记录下来，等对应功能真正要落地时再动手：

- **`app_ui_msg_t` 改成 tagged union**：[app_events.h](components/app_events/include/app_events.h) 里现在只有一个 `counter` 字段，是 demo 阶段的占位。等有第二种高频业务数据（比如下面的 BLE 图传进度）时，要改成 `{ msg_type; union { ... }; }` 的形式，避免每加一种数据就要改一次结构体。
- **蓝牙图传到 flash**：建议按用途分两条路径，都不破坏 `app`/`ui` 的解耦：
  - 显示用图片：BLE 任务收完一帧写入 flash（`storage` 分区）后，`app_event_post()` 广播一个新事件（如 `APP_EVT_IMAGE_UPDATED`，带文件路径/id），对应页面在 handler 里（需要 `bsp_display_lock`）用 `lv_img` 读文件刷新，走事件总线而非数据队列，因为这是低频状态变化通知。
  - 固件/资源包：走独立的 OTA/资源更新流程，与 UI 无关；如果要显示传输进度条，因为是高频更新，走 `app_ui_post` 数据队列（这也是上面提到的 tagged union 要解决的场景之一）。
- **SPIFFS → LittleFS**：当前 `storage` 分区是 SPIFFS（见 `partitions/partitions_16mb.csv`）。如果蓝牙图传会导致频繁的大文件写入/覆盖，SPIFFS 的擦写寿命和无目录树开销会成为问题，建议评估换成 LittleFS（wear leveling 更好，ESP-IDF 有 `esp_littlefs` managed component），只需要改分区类型和存取图片的组件，不影响上层 UI/业务代码。
- **`pages/` 按功能分子目录**：页面规模扩大到 10+ 且需要分组菜单（如"设置"下面挂多个二级页）时，建议把 `pages/` 从当前的扁平结构改成按功能分子目录（如 `pages/settings/`、`pages/gallery/`），每个页面仍然只需要导出一个 `const lv_lib_pm_page_t ui_page_xxx`，在 `ui.c` 统一 `lv_lib_pm_register`；这是纯组织性调整，可以随着页面增加逐步迁移，不需要一次性搬完。
