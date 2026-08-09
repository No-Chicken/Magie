# svc 服务层实现计划

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 新增 `svc` 服务层承担设置项状态的所有权，让 UI 不再直接调 BSP，亮度掉电不丢，并把 `lv_lib_pm_page_t` 的事件钩子收敛成一个泛型钩子。

**Architecture:** `svc_settings` 拥有亮度状态：RAM 缓存 + mutex，向下调 BSP 应用到面板、调 NVS 持久化（`esp_timer` 单次定时器防抖）。UI 同步调用 svc —— 因为 `esp_lvgl_adapter` 的锁是递归的，从已持锁的 LVGL 回调里再取锁不会死锁。`lv_lib_pm_page_t` 收敛为四字段，`on_notify(int id, const void *data)` 是唯一事件钩子。

**Tech Stack:** ESP-IDF v6.0.2、LVGL 9.4、`esp_lvgl_adapter`、`nvs_flash`、`esp_timer`、FreeRTOS mutex

## Global Constraints

以下约束来自设计文档 `docs/superpowers/specs/2026-08-09-ui-business-bridge-design.md`，每个任务都隐含包含：

- **铁律**：`bsp_eebadge` 公共 API 之上的任何代码都不许知道芯片型号、PSRAM 大小或引脚号
- `ui` 允许使用的 BSP 接口**只有** `bsp_display_lock()` / `bsp_display_unlock()`
- `svc` **不许依赖 LVGL**（因此防抖用 `esp_timer`，不用 `lv_timer`）
- `lv_lib_pm` **只依赖 LVGL**（因此 `on_notify` 的 id 类型是 `int`，不是 `app_event_id_t`）
- NVS 命名空间 `"eebadge"`，键 `"brightness"`，类型 `int32`
- 亮度范围钳制到 **5..100**，默认 **100**（下限 5 而非 0：0 会全黑到无法操作）
- 防抖窗口 **500 ms**
- `svc_init()` 必须在 `ui_init()` **之前**调用
- 本次不做音量、不实现自动调光策略、不读 PMIC 电量

**关于测试：** 本工程没有单元测试框架（设计文档已确认）。验证手段是编译 + 烧录 + 串口日志 + 肉眼观察 + 结构性 grep 检查。计划中不写伪造的单元测试步骤。

**编译/烧录命令**（Windows，本工程既有配方）：

```bash
cd c:/projects/Git_Projects/EEBadge/esp32 && powershell -NoProfile -ExecutionPolicy Bypass -Command "\$env:MSYSTEM=''; \$env:MSYSCON=''; \$env:OSTYPE=''; . C:\Espressif\tools\Microsoft.v6.0.2.PowerShell_profile.ps1; idf.py build"
```

烧录把 `idf.py build` 换成 `idf.py -p COM11 flash`。抓串口日志：

```bash
cd c:/projects/Git_Projects/EEBadge/esp32 && powershell -NoProfile -ExecutionPolicy Bypass -File tools/serial_capture.ps1 -Port COM11 -Seconds 25
```

## 文件结构

**新建**

| 文件 | 职责 |
|------|------|
| `components/svc/CMakeLists.txt` | 组件注册 |
| `components/svc/include/svc_settings.h` | 对外接口，不暴露任何硬件细节 |
| `components/svc/svc_settings.c` | 亮度状态所有者：缓存、防抖持久化、应用到面板 |
| `components/ui/common/ui_notify.h` | 页面可见的通知 id 词汇表，使页面无需 include `app_events.h` |

**修改**

| 文件 | 改动 |
|------|------|
| `main/main.c` | 加 `svc_init()`，在 `ui_init()` 之前 |
| `main/CMakeLists.txt` | `REQUIRES` 加 `svc` |
| `components/ui/CMakeLists.txt` | `REQUIRES` 加 `svc` |
| `components/ui/pages/ui_page_settings.c` | 亮度改调 svc；`on_lang_changed` → `on_notify` |
| `components/ui/pages/ui_page_main.c` | `on_lang_changed` → `on_notify` |
| `components/ui/pages/ui_page_startup.c` | `.on_lang_changed = NULL` → `.on_notify = NULL` |
| `components/ui/common/lv_lib_pm.h` | 结构体收敛四字段；`lv_lib_pm_notify()` 取代 `lv_lib_pm_notify_lang_changed()` |
| `components/ui/common/lv_lib_pm.c` | 同上的实现 |
| `components/ui/ui.c` | `app_event_id_t` → `ui_notify_id_t` 映射 |
| `components/app_events/include/app_events.h` | 加 `APP_EVT_SETTINGS_CHANGED` |

**关于 `components/app/`**：设计文档的依赖图写了 `app → {svc, app_events}`，但本次 `app` 里没有任何代码使用 svc。按与 spec 中"svc 本次不依赖 app_events"同样的理由（不声明用不到的依赖），**本次不修改 `components/app/CMakeLists.txt`**。将来业务任务真的要读设置时再加。

---

### Task 1: svc 组件与亮度状态所有权

**Files:**
- Create: `components/svc/CMakeLists.txt`
- Create: `components/svc/include/svc_settings.h`
- Create: `components/svc/svc_settings.c`

**Interfaces:**
- Consumes: `bsp_display_brightness_set(int)` → `esp_err_t`、`bsp_display_lock(uint32_t)` → `esp_err_t`、`bsp_display_unlock(void)`（均来自 `bsp_eebadge.h`）
- Produces:
  - `esp_err_t svc_init(void)`
  - `int svc_settings_brightness_get(void)` —— 返回 5..100，未初始化时返回 100
  - `esp_err_t svc_settings_brightness_set(int percent)` —— 入参自动钳制

- [ ] **Step 1: 创建组件注册文件**

`components/svc/CMakeLists.txt`：

```cmake
# svc — 业务服务层：拥有设置项状态。
#
# bsp_eebadge / nvs_flash / esp_timer 都放 PRIV_REQUIRES：svc 的公共头
# (include/svc_settings.h) 只用 esp_err_t，不暴露任何硬件或存储类型。这样
# 依赖 svc 的组件不会顺带看到 BSP 头文件。
#
# 这里刻意没有 lvgl：svc 是业务层，不许知道 UI 框架的存在（防抖因此用
# esp_timer 而不是 lv_timer）。
idf_component_register(
    SRCS "svc_settings.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES bsp_eebadge nvs_flash esp_timer)
```

- [ ] **Step 2: 创建对外头文件**

`components/svc/include/svc_settings.h`：

```c
/*
 * svc_settings — 用户设置项的唯一所有者。
 *
 * 存在的理由：设置项是「有当前值的状态」，状态需要有唯一所有者。在此之前
 * 亮度的唯一存储位置是面板本身，页面每次构建都要去问硬件，而且掉电即失。
 *
 * 本模块拥有 RAM 缓存，向下调 BSP 应用到硬件、调 NVS 持久化。调用方（UI）
 * 因此不需要知道面板型号，也不需要知道设置存在哪里。
 */
#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 初始化服务层：初始化 NVS、读回设置、立即应用到硬件。幂等。
 *
 * 必须在 bsp_display_start() 之后、ui_init() 之前调用：
 *  - 之后，因为它要写面板亮度，需要显示栈已经就绪；
 *  - 之前，因为页面 build() 会读这里的值。
 *
 * 本函数拥有 nvs_flash_init()。工程里没有别处做这件事，不要假设已经有人做过。
 */
esp_err_t svc_init(void);

/**
 * @brief 读当前亮度百分比（5..100）。
 *
 * 读 RAM 缓存，不访问硬件，可在页面 build() 中直接调用。
 * @return 当前亮度；svc 尚未初始化时返回默认值 100（而不是错误码——调用方
 *         是页面构建代码，它需要一个能直接用的数值）。
 */
int svc_settings_brightness_get(void);

/**
 * @brief 设亮度：立即应用到面板，并防抖持久化到 NVS。
 *
 * 入参自动钳制到 5..100。可从任意任务调用（内部取显示锁，该锁是递归的，
 * 所以从已持锁的 LVGL 回调里调用也安全）。
 *
 * @return 面板写入的结果；面板写失败时缓存不更新（缓存必须反映硬件真实状态）。
 */
esp_err_t svc_settings_brightness_set(int percent);

#ifdef __cplusplus
}
#endif
```

- [ ] **Step 3: 实现 svc_settings.c**

`components/svc/svc_settings.c`：

```c
#include "svc_settings.h"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "bsp_eebadge.h"

static const char *TAG = "svc_settings";

#define SVC_NVS_NAMESPACE        "eebadge"
#define SVC_NVS_KEY_BRIGHTNESS   "brightness"

/* 下限 5 而非 0：0 会让屏幕全黑，用户无法再操作回来。与设置页滑块的
   lv_slider_set_range(slider, 5, 100) 一致。 */
#define SVC_BRIGHTNESS_MIN       (5)
#define SVC_BRIGHTNESS_MAX       (100)
#define SVC_BRIGHTNESS_DEFAULT   (100)

/* 拖动滑块会连续触发几十次 VALUE_CHANGED，而 NVS 分区只有 24 KB
   (partitions_16mb.csv)。每次停手写一次，而不是每个事件写一次。 */
#define SVC_PERSIST_DEBOUNCE_US  (500 * 1000)

/* 写面板的超时。给足但不无限等：这条路径可能在 LVGL 任务里跑，
   卡住会连带卡住界面。 */
#define SVC_PANEL_LOCK_TIMEOUT_MS (1000)

/* 缓存由 s_lock 保护：set() 在 LVGL 任务里跑，防抖回调在 esp_timer 任务里
   跑，两者访问同一份数据。不赌 int32 访问的原子性。 */
static SemaphoreHandle_t s_lock;
static esp_timer_handle_t s_persist_timer;
static bool s_ready;

static int  s_brightness = SVC_BRIGHTNESS_DEFAULT;
static bool s_brightness_dirty;

static int clamp_brightness(int percent)
{
    if (percent < SVC_BRIGHTNESS_MIN) {
        return SVC_BRIGHTNESS_MIN;
    }
    if (percent > SVC_BRIGHTNESS_MAX) {
        return SVC_BRIGHTNESS_MAX;
    }
    return percent;
}

/*
 * 面板与 LVGL 的刷新共用同一条 QSPI 总线，而本函数可能来自 LVGL 任务
 * （滑块回调，已持锁）也可能来自别的任务（svc_init 在 app_main 里）。
 * esp_lvgl_adapter 的锁是递归的（xSemaphoreCreateRecursiveMutex），
 * 所以两种情况下取锁都安全。
 */
static esp_err_t apply_brightness(int percent)
{
    esp_err_t err = bsp_display_lock(SVC_PANEL_LOCK_TIMEOUT_MS);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "display lock timeout, brightness not applied");
        return err;
    }
    err = bsp_display_brightness_set(percent);
    bsp_display_unlock();
    return err;
}

/* 防抖窗口到期：把停稳的值写进 flash。 */
static void persist_cb(void *arg)
{
    (void)arg;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool dirty = s_brightness_dirty;
    int  value = s_brightness;
    xSemaphoreGive(s_lock);

    if (!dirty) {
        return;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(SVC_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err == ESP_OK) {
        err = nvs_set_i32(handle, SVC_NVS_KEY_BRIGHTNESS, value);
        if (err == ESP_OK) {
            err = nvs_commit(handle);
        }
        nvs_close(handle);
    }

    if (err != ESP_OK) {
        /* 保留 dirty，下个窗口重试。 */
        ESP_LOGW(TAG, "persist failed: %s (will retry)", esp_err_to_name(err));
        return;
    }

    ESP_LOGI(TAG, "persisted brightness=%d", value);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    /* 只在值没再变过时清 dirty：写盘期间用户可能又拖了滑块，
       那份新值还欠一次写入。 */
    if (s_brightness == value) {
        s_brightness_dirty = false;
    }
    xSemaphoreGive(s_lock);
}

esp_err_t svc_init(void)
{
    if (s_ready) {
        return ESP_OK;
    }

    /* NVS 由本模块负责初始化：工程里没有别处做这件事。 */
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "nvs unusable (%s), reformatting", esp_err_to_name(err));
        err = nvs_flash_erase();
        if (err == ESP_OK) {
            err = nvs_flash_init();
        }
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs init failed: %s", esp_err_to_name(err));
        return err;
    }

    s_lock = xSemaphoreCreateMutex();
    if (s_lock == NULL) {
        return ESP_ERR_NO_MEM;
    }

    const esp_timer_create_args_t timer_args = {
        .callback        = persist_cb,
        .name            = "svc_persist",
        .dispatch_method = ESP_TIMER_TASK,
    };
    err = esp_timer_create(&timer_args, &s_persist_timer);
    if (err != ESP_OK) {
        vSemaphoreDelete(s_lock);
        s_lock = NULL;
        ESP_LOGE(TAG, "timer create failed: %s", esp_err_to_name(err));
        return err;
    }

    /* 读回。键不存在是首次开机，不是错误。 */
    int32_t stored = SVC_BRIGHTNESS_DEFAULT;
    nvs_handle_t handle;
    if (nvs_open(SVC_NVS_NAMESPACE, NVS_READONLY, &handle) == ESP_OK) {
        int32_t value = 0;
        if (nvs_get_i32(handle, SVC_NVS_KEY_BRIGHTNESS, &value) == ESP_OK) {
            stored = value;
        } else {
            ESP_LOGI(TAG, "no stored brightness, using default %d",
                     SVC_BRIGHTNESS_DEFAULT);
        }
        nvs_close(handle);
    } else {
        ESP_LOGW(TAG, "nvs namespace unavailable, using default %d",
                 SVC_BRIGHTNESS_DEFAULT);
    }

    s_brightness       = clamp_brightness((int)stored);
    s_brightness_dirty = false;
    s_ready            = true;

    /* 立刻应用，使开机就是用户上次的亮度，而不是先亮默认值再跳变。 */
    if (apply_brightness(s_brightness) != ESP_OK) {
        ESP_LOGW(TAG, "could not apply restored brightness");
    }
    ESP_LOGI(TAG, "ready, brightness=%d", s_brightness);
    return ESP_OK;
}

int svc_settings_brightness_get(void)
{
    if (!s_ready) {
        return SVC_BRIGHTNESS_DEFAULT;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int value = s_brightness;
    xSemaphoreGive(s_lock);
    return value;
}

esp_err_t svc_settings_brightness_set(int percent)
{
    if (!s_ready) {
        return ESP_ERR_INVALID_STATE;
    }
    int value = clamp_brightness(percent);

    /* 先写硬件：缓存必须反映面板的真实状态，所以失败时不更新缓存。 */
    esp_err_t err = apply_brightness(value);
    if (err != ESP_OK) {
        return err;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool changed = (value != s_brightness);
    s_brightness = value;
    if (changed) {
        s_brightness_dirty = true;
    }
    xSemaphoreGive(s_lock);

    if (changed) {
        /* 每次变化都重置窗口：只有停稳的值才会落盘。
           定时器没在跑时 esp_timer_stop 返回 INVALID_STATE，无需处理。 */
        esp_timer_stop(s_persist_timer);
        esp_timer_start_once(s_persist_timer, SVC_PERSIST_DEBOUNCE_US);
    }
    return ESP_OK;
}
```

- [ ] **Step 4: 编译验证**

Run:
```bash
cd c:/projects/Git_Projects/EEBadge/esp32 && powershell -NoProfile -ExecutionPolicy Bypass -Command "\$env:MSYSTEM=''; \$env:MSYSCON=''; \$env:OSTYPE=''; . C:\Espressif\tools\Microsoft.v6.0.2.PowerShell_profile.ps1; idf.py build"
```

Expected: 编译通过。此时 `svc` 还没有任何调用者，IDF 仍会编译它（组件目录存在即参与构建）。若报 `unknown name` 说明组件目录位置或 CMakeLists 有问题。

- [ ] **Step 5: 确认边界没被破坏**

Run:
```bash
cd c:/projects/Git_Projects/EEBadge/esp32 && grep -rn "lvgl\|lv_" components/svc/ --include="*.c" --include="*.h" --include="*.txt"
```

Expected: 无输出。svc 里出现任何 LVGL 符号都说明业务层被 UI 框架污染了。

- [ ] **Step 6: 提交**

```bash
cd c:/projects/Git_Projects/EEBadge && git add esp32/components/svc && git commit -m "feat(svc): add service layer owning brightness state with debounced NVS persist"
```

---

### Task 2: 接入启动流程

**Files:**
- Modify: `main/main.c`
- Modify: `main/CMakeLists.txt`

**Interfaces:**
- Consumes: `svc_init()`（Task 1）
- Produces: 运行时已初始化的 svc，供 Task 3 的页面读取

- [ ] **Step 1: main/CMakeLists.txt 加依赖**

把 `REQUIRES` 行改成：

```cmake
idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS "."
    REQUIRES bsp_eebadge ui app app_events svc)
```

- [ ] **Step 2: main.c 插入 svc_init()**

在文件顶部的 include 区加一行：

```c
#include "svc_settings.h"
```

然后在 `app_events_init();` 之后、`bsp_display_lock(...)` 之前插入：

```c
    /* 3. 服务层：拥有设置项状态。必须在 ui_init() 之前 —— 页面 build() 会
       读这里的值，而它要先从 NVS 恢复并应用到硬件。 */
    svc_init();
```

并把原有注释的编号顺次后移，使 `app_events_init` 之后依次为 `3. 服务层` / `4. Build the UI` / `5. Bring-up diagnostics` / `6. Start business tasks`。

- [ ] **Step 3: 编译并烧录**

Run:
```bash
cd c:/projects/Git_Projects/EEBadge/esp32 && powershell -NoProfile -ExecutionPolicy Bypass -Command "\$env:MSYSTEM=''; \$env:MSYSCON=''; \$env:OSTYPE=''; . C:\Espressif\tools\Microsoft.v6.0.2.PowerShell_profile.ps1; idf.py -p COM11 flash"
```

Expected: 编译烧录成功。

- [ ] **Step 4: 验证 svc 启动日志**

Run:
```bash
cd c:/projects/Git_Projects/EEBadge/esp32 && powershell -NoProfile -ExecutionPolicy Bypass -File tools/serial_capture.ps1 -Port COM11 -Seconds 25 | grep -iE "svc_settings|nvs"
```

Expected: 出现两行
```
I (...) svc_settings: no stored brightness, using default 100
I (...) svc_settings: ready, brightness=100
```
第一行只在首次开机（NVS 里还没有这个键）时出现。若看到 `nvs init failed` 则 NVS 分区有问题，检查 `partitions_16mb.csv` 是否生效。

- [ ] **Step 5: 提交**

```bash
cd c:/projects/Git_Projects/EEBadge && git add esp32/main && git commit -m "feat(main): init svc before ui so pages read restored settings"
```

---

### Task 3: 设置页改走 svc

**Files:**
- Modify: `components/ui/pages/ui_page_settings.c`
- Modify: `components/ui/CMakeLists.txt`

**Interfaces:**
- Consumes: `svc_settings_brightness_get()`、`svc_settings_brightness_set(int)`（Task 1）
- Produces: 无（本任务只消费）

- [ ] **Step 1: ui/CMakeLists.txt 加依赖**

把最后一行 `REQUIRES lvgl bsp_eebadge app_events)` 改成：

```cmake
    REQUIRES lvgl bsp_eebadge app_events svc)
```

（跟随本文件既有风格统一用 `REQUIRES`。`ui` 仍保留 `bsp_eebadge`，但从此只用于 `bsp_display_lock/unlock`。）

- [ ] **Step 2: 设置页去掉 BSP 调用**

`components/ui/pages/ui_page_settings.c`：把顶部的

```c
#include "bsp_eebadge.h"
```

换成

```c
#include "svc_settings.h"
```

把 `brightness_cb` 改成：

```c
static void brightness_cb(lv_event_t *e)
{
    lv_obj_t *slider = lv_event_get_target(e);
    /* 同步调用：面板亮度立刻跟手。svc 内部取的显示锁是递归的，而这里已经
       在 LVGL 任务里持有它，所以不会死锁。 */
    svc_settings_brightness_set((int)lv_slider_get_value(slider));
}
```

把 `build()` 里读当前值的两行

```c
    int cur = bsp_display_brightness_get();
    lv_slider_set_value(slider, cur > 0 ? cur : 100, LV_ANIM_OFF);
```

改成

```c
    /* 读服务层缓存，不访问硬件。svc 保证返回值在滑块范围内。 */
    lv_slider_set_value(slider, svc_settings_brightness_get(), LV_ANIM_OFF);
```

- [ ] **Step 3: 确认 UI 层不再泄漏 BSP**

Run:
```bash
cd c:/projects/Git_Projects/EEBadge/esp32 && grep -rn "bsp_" components/ui/ --include="*.c" --include="*.h"
```

Expected: 只剩 `ui.c` 里的 `bsp_display_lock` / `bsp_display_unlock` 和 `#include "bsp_eebadge.h"`。**不应再出现** `bsp_display_brightness_set` 或 `bsp_display_brightness_get`。

- [ ] **Step 4: 编译并烧录**

Run:
```bash
cd c:/projects/Git_Projects/EEBadge/esp32 && powershell -NoProfile -ExecutionPolicy Bypass -Command "\$env:MSYSTEM=''; \$env:MSYSCON=''; \$env:OSTYPE=''; . C:\Espressif\tools\Microsoft.v6.0.2.PowerShell_profile.ps1; idf.py -p COM11 flash"
```

Expected: 编译烧录成功。

- [ ] **Step 5: 硬件验证 —— 实时性与防抖**

在设备上进入 Settings 页，拖动亮度滑块，同时抓日志：

```bash
cd c:/projects/Git_Projects/EEBadge/esp32 && powershell -NoProfile -ExecutionPolicy Bypass -File tools/serial_capture.ps1 -Port COM11 -Seconds 30 | grep -iE "svc_settings"
```

Expected:
- 拖动过程中面板亮度实时跟随，无可感延迟
- 拖动一次（几十次 VALUE_CHANGED）**只出现一条** `persisted brightness=NN`，且在停手约 500 ms 后出现。若出现几十条，说明防抖没生效。

- [ ] **Step 6: 硬件验证 —— 持久化**

把亮度调到一个明显不同于 100 的值（例如 30），等日志出现 `persisted brightness=30`，然后**断电重新上电**，抓日志：

```bash
cd c:/projects/Git_Projects/EEBadge/esp32 && powershell -NoProfile -ExecutionPolicy Bypass -File tools/serial_capture.ps1 -Port COM11 -Seconds 20 | grep -iE "svc_settings"
```

Expected: `ready, brightness=30`，且开机后屏幕直接就是暗的 —— 不应先亮到 100 再跳暗。进入 Settings 页时滑块应停在 30。

- [ ] **Step 7: 提交**

```bash
cd c:/projects/Git_Projects/EEBadge && git add esp32/components/ui && git commit -m "refactor(ui): route brightness through svc instead of calling BSP directly"
```

---

### Task 4: 页面钩子收敛为泛型 on_notify

**Files:**
- Create: `components/ui/common/ui_notify.h`
- Modify: `components/ui/common/lv_lib_pm.h`
- Modify: `components/ui/common/lv_lib_pm.c`
- Modify: `components/ui/ui.c`
- Modify: `components/ui/pages/ui_page_startup.c`
- Modify: `components/ui/pages/ui_page_main.c`
- Modify: `components/ui/pages/ui_page_settings.c`
- Modify: `components/app_events/include/app_events.h`

**Interfaces:**
- Consumes: `ui_retranslate(lv_obj_t *)`（`ui_helpers.h`，已有）
- Produces:
  - `void lv_lib_pm_notify(int id, const void *data)`
  - `lv_lib_pm_page_t` 四字段版，成员 `on_notify`
  - `ui_notify_id_t` 枚举：`UI_NOTIFY_LANG_CHANGED` / `UI_NOTIFY_SETTINGS_CHANGED`
  - `APP_EVT_SETTINGS_CHANGED` 枚举值

- [ ] **Step 1: 新建页面可见的通知词汇表**

`components/ui/common/ui_notify.h`：

```c
/*
 * ui_notify — 投递给「当前页」的通知 id。
 *
 * 为什么单独一个头文件而不直接用 app_event_id_t：页面因此不需要 include
 * app_events.h，也就不需要知道通知是从 esp_event 来的还是从别处来的。
 * app_event_id_t -> ui_notify_id_t 的映射只存在于 ui.c 一处。
 *
 * 两类刷新的分界（见设计文档）：
 *  - 数据更新（计数、电量、时间）走 app_events 的 UI 队列 + 页面 setter，
 *    永远不加通知 id；
 *  - 只有「必须投给当前页」的广播才走这里 —— 页面自己无法知道自己是不是
 *    当前页，这个分发只能由页面管理器做。
 */
#pragma once

typedef enum {
    UI_NOTIFY_LANG_CHANGED = 1,   /*!< 界面语言已切换，需刷新文本与字体 */
    UI_NOTIFY_SETTINGS_CHANGED,   /*!< 设置项被非 UI 来源改变（暂无发送方） */
} ui_notify_id_t;
```

- [ ] **Step 2: app_events 加事件 id**

`components/app_events/include/app_events.h`，把枚举改成：

```c
/** System-wide event ids posted on the APP_EVENTS base. */
typedef enum {
    APP_EVT_LANG_CHANGED = 1,   /*!< UI language switched */
    APP_EVT_LOW_BATTERY,        /*!< (placeholder) battery low */
    APP_EVT_SETTINGS_CHANGED,   /*!< a setting changed from a non-UI source */
} app_event_id_t;
```

注意 `APP_EVT_SETTINGS_CHANGED` **本次没有任何代码发送它**。它是为自动调光预留的位置：将来 svc 因策略改变亮度时广播它，UI 收到后更新滑块位置。现在就定义，是为了让"UI 不是唯一的亮度来源"在接口上成立。

- [ ] **Step 3: lv_lib_pm.h 结构体定型**

把 `lv_lib_pm_page_t` 定义换成：

```c
/*
 * 四个字段，此后不再增加。
 *
 * build/destroy 是生命周期，与事件不是一回事，所以保留独立字段。所有需要
 * 投递给当前页的事件共用 on_notify 一个钩子 —— 否则每加一种事件就要改这个
 * 被所有页面共享的结构体。
 *
 * id 的类型是 int 而不是 ui_notify_id_t/app_event_id_t：lv_lib_pm 因此只
 * 依赖 LVGL，保持为可复用的通用页面管理器。语义由调用方约定
 * （本工程见 common/ui_notify.h）。
 */
typedef struct {
    const char *name;                  /*!< unique page name, used by lv_lib_pm_goto()/lv_lib_pm_push() */
    void (*build)(lv_obj_t *screen);   /*!< build widgets onto the given screen */
    void (*destroy)(void);             /*!< optional teardown, may be NULL */
    void (*on_notify)(int id, const void *data); /*!< optional event hook, may be NULL */
} lv_lib_pm_page_t;
```

把文件末尾的

```c
/** Invoke the current page's on_lang_changed hook, if any. */
void lv_lib_pm_notify_lang_changed(void);
```

换成

```c
/**
 * Deliver a notification to the current page's on_notify hook, if it has one.
 * No-op when no page is shown or the page declines the hook.
 *
 * @param id    caller-defined notification id (see common/ui_notify.h)
 * @param data  optional payload, may be NULL; lifetime is the caller's
 */
void lv_lib_pm_notify(int id, const void *data);
```

- [ ] **Step 4: lv_lib_pm.c 实现**

把文件末尾的 `lv_lib_pm_notify_lang_changed()` 整个函数换成：

```c
void lv_lib_pm_notify(int id, const void *data)
{
    if (s_current >= 0 && s_pages[s_current]->on_notify) {
        s_pages[s_current]->on_notify(id, data);
    }
}
```

- [ ] **Step 5: ui.c 做映射**

在 include 区加：

```c
#include "common/ui_notify.h"
```

把 `on_lang_changed_evt` 整个函数换成：

```c
/* Channel 2: 广播事件 -> 当前页。这个 handler 跑在 event loop 任务里
   （不是 LVGL 任务），所以碰 LVGL 之前必须先取显示锁。
   app_event_id_t -> ui_notify_id_t 的映射只在这一处，页面因此不必知道
   通知是从 esp_event 来的。 */
static void on_app_event(void *arg, esp_event_base_t base,
                         int32_t id, void *data)
{
    (void)arg; (void)base;

    int notify_id;
    switch ((app_event_id_t)id) {
    case APP_EVT_LANG_CHANGED:
        notify_id = UI_NOTIFY_LANG_CHANGED;
        break;
    case APP_EVT_SETTINGS_CHANGED:
        notify_id = UI_NOTIFY_SETTINGS_CHANGED;
        break;
    default:
        return;              /* 没有页面关心的事件，直接忽略 */
    }

    bsp_display_lock(0xFFFFFFFF);        /* 不在 LVGL 任务，必须加锁 */
    lv_lib_pm_notify(notify_id, data);
    bsp_display_unlock();
}
```

把 `ui_init()` 里的注册行

```c
    app_event_handler_register(APP_EVT_LANG_CHANGED, on_lang_changed_evt, NULL);
```

换成

```c
    /* 注册 ANY_ID，由 on_app_event 里的 switch 决定哪些要转给页面。这样以后
       新增事件只改那个 switch，不用再加一次注册。 */
    app_event_handler_register(ESP_EVENT_ANY_ID, on_app_event, NULL);
```

- [ ] **Step 6: 迁移 startup 页**

`components/ui/pages/ui_page_startup.c` 末尾的结构体初始化，把

```c
    .on_lang_changed = NULL,
```

改成

```c
    .on_notify = NULL,
```

- [ ] **Step 7: 迁移 main 页**

`components/ui/pages/ui_page_main.c`：在 include 区加 `#include "ui_notify.h"`，把

```c
static void on_lang_changed(void)
{
    ui_retranslate(lv_screen_active());  /* title + settings button */
    refresh_counter();                   /* mixed dynamic+i18n text, refreshed by hand */
}
```

换成

```c
static void on_notify(int id, const void *data)
{
    (void)data;
    if (id != UI_NOTIFY_LANG_CHANGED) {
        return;
    }
    ui_retranslate(lv_screen_active());  /* title + settings button */
    refresh_counter();                   /* mixed dynamic+i18n text, refreshed by hand */
}
```

并把结构体里的 `.on_lang_changed = on_lang_changed,` 改成 `.on_notify = on_notify,`。

- [ ] **Step 8: 迁移 settings 页**

`components/ui/pages/ui_page_settings.c`：在 include 区加 `#include "ui_notify.h"`，把

```c
static void on_lang_changed(void)
{
    ui_retranslate(lv_screen_active());
}
```

换成

```c
static void on_notify(int id, const void *data)
{
    (void)data;
    if (id == UI_NOTIFY_LANG_CHANGED) {
        ui_retranslate(lv_screen_active());
    }
}
```

并把结构体里的 `.on_lang_changed = on_lang_changed,` 改成 `.on_notify = on_notify,`。

- [ ] **Step 9: 确认旧符号已全部清除**

Run:
```bash
cd c:/projects/Git_Projects/EEBadge/esp32 && grep -rn "on_lang_changed\|notify_lang_changed" components/ main/ --include="*.c" --include="*.h"
```

Expected: 无输出。有残留说明漏改了某个页面 —— 由于 C 的指定初始化器对不存在的成员会报编译错误，漏改会在编译期暴露，但这里先查一遍更快。

- [ ] **Step 10: 编译并烧录**

Run:
```bash
cd c:/projects/Git_Projects/EEBadge/esp32 && powershell -NoProfile -ExecutionPolicy Bypass -Command "\$env:MSYSTEM=''; \$env:MSYSCON=''; \$env:OSTYPE=''; . C:\Espressif\tools\Microsoft.v6.0.2.PowerShell_profile.ps1; idf.py -p COM11 flash"
```

Expected: 编译烧录成功。

- [ ] **Step 11: 硬件验证 —— 切语言仍然工作**

在设备上进入 Settings 页，点 Language 按钮循环切换 en → zh → ja。

Expected:
- 当前页的标题、按钮文字立即变成对应语言，字体也正确（CJK 不出现方块或空白）
- 返回 Main 页，标题与 Settings 按钮是切换后的语言
- 在 Main 页时若语言变化，`"计数: N"` 这种混合文本也正确刷新（这条是 `refresh_counter()` 在 `on_notify` 里被调用的作用；`ui_retranslate` 单独做不到，它会覆盖动态内容）

- [ ] **Step 12: 硬件验证 —— 页面切换未被破坏**

在 Main 与 Settings 之间快速来回切换十几次（趁动画未结束就再切）。

Expected: 不崩溃、不卡死、计数继续更新。这验证 `lv_lib_pm` 原有的 pending-destroy 机制未受本次改动影响。

- [ ] **Step 13: 提交**

```bash
cd c:/projects/Git_Projects/EEBadge && git add esp32/components/ui esp32/components/app_events && git commit -m "refactor(ui): collapse page hooks into one generic on_notify"
```

---

## 完成后的收尾

- [ ] **更新 esp32/README.md 的架构章节**

README 的「架构分层」和「多任务通信」两节现在没有 `svc`。改动点：

1. 分层图里在 `ui / app / app_events` 那一层之下、`bsp_eebadge` 之上加 `svc（业务服务层：拥有设置项状态）`
2. 组件依赖那行改成：`main → {ui, app, svc, bsp_eebadge, app_events}`；`ui → {bsp_eebadge(仅 display_lock), app_events, svc, lvgl}`；`svc → {bsp_eebadge, nvs_flash, esp_timer}`
3. 「多任务通信」一节末尾补第三条选择准则：**有当前值的状态走 svc（同步调用），不要走队列** —— 队列是单向的，`build()` 无法从队列读回当前值

```bash
cd c:/projects/Git_Projects/EEBadge && git add esp32/README.md && git commit -m "docs: document the svc layer in the architecture section"
```

- [ ] **确认遗留事项仍被记录**（不在本计划范围内实现，但不应遗忘）

- 临时 WiFi 自检块含明文凭据，删除时**必须确认 `nvs_flash_init()` 已由 `svc_init()` 承担** —— 现在这条依赖已经成立，删掉那段自检不会再让 NVS 失去初始化
- GPIO21 触摸 INT 不拉低，现以 `CONFIG_EEBADGE_TOUCH_POLLING` 绕过，需查硬件
- 音量、PMIC 电量、自动调光策略均为后续独立工作
