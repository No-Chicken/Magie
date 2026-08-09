# UI 与业务层的桥接设计（svc 服务层）

日期：2026-08-09
状态：待实现

## 问题

现在 UI 页面直接调 BSP。设置页的亮度滑块回调调 `bsp_display_brightness_set()`，
页面构建时调 `bsp_display_brightness_get()` 读回当前值
（`components/ui/pages/ui_page_settings.c`）。

这有三个具体后果：

1. **没有人拥有"当前亮度是多少"这个状态。** 唯一的存储位置是面板本身和 BSP
   里的一个静态变量。页面每次构建都要去问硬件。
2. **设置项掉电即失。** 用户调好的亮度，下次开机回到默认值。
3. **将来加自动调光时无处落脚。** 如果系统也会改亮度（低电量省电、抬手亮屏），
   UI 与系统会各自直接写面板，谁也不知道对方改过。

另外 `lv_lib_pm_page_t` 目前有一个 `on_lang_changed` 钩子。按当前模式，
每加一种需要投递给当前页的事件，就要给这个所有页面共享的结构体加一个字段。

## 目标与非目标

**目标**

- 设置项有唯一的状态所有者
- 亮度掉电不丢，下次开机恢复
- UI 不再知道面板型号、不知道存储介质
- 拖动滑块时面板亮度实时跟随
- `lv_lib_pm_page_t` 的字段数量定型，以后加事件不再改它

**非目标（本次不做）**

- 音量：板上 ES8311 还没有驱动，现在做是空壳
- 自动调光策略（低电量省电、抬手亮屏）：只留广播位置，不实现策略
- PMIC 电量读取：另开一个设计
- 时间/RTC 设置

## 关键前置事实

以下三条是从代码和硬件中确认过的，设计依赖它们：

**LVGL 锁是递归的。** `esp_lvgl_adapter` 用 `xSemaphoreCreateRecursiveMutex()`
创建 `lvgl_mutex`（`src/adapter/esp_lv_adapter.c:601`）。因此 UI 事件回调
（已在 LVGL 任务内、已持锁）同步调用一个内部会取锁的服务函数**不会死锁**。
这是 UI 能同步调 svc 的前提。

**`nvs_flash_init()` 目前只存在于临时 WiFi 自检块里**
（`components/bsp_eebadge/bsp_selftest.c`）。全工程别处没有。删掉那段自检后
NVS 将无人初始化，因此 `svc_init()` 必须自己拥有 `nvs_flash_init()`，
不能假设别人已经调过。

**NVS 分区为 24 KB。** `partitions/partitions_16mb.csv` 中
`nvs, data, nvs, 0x9000, 0x6000`。这是必须做写入防抖的原因。

## 方案选择

考虑过三种，选 A。

**A. 加 svc 服务层，UI 同步调用（选定）**

svc 拥有状态：RAM 缓存一份，向下调 BSP 应用到硬件，向下调 NVS 持久化。
UI 同步调 `svc_settings_brightness_set()`，亮度立刻落到面板。

**B. 纯消息：UI post 命令，业务任务接收**

对称、彻底解耦，但 `build()` 无法从队列"读"当前值 —— 要么在 UI 侧再存一份缓存
（状态两份会漂移），要么做请求/响应。而且它没有回答归属问题，只是把状态挪进了
业务任务。

**C. LVGL observer（`lv_subject_t`）**

`CONFIG_LV_USE_OBSERVER=y` 已开启，`lv_slider_bind_value()` 可自动双向绑定，
胶水最少。但 subject 只能在 LVGL 任务内访问，会让 svc 依赖 LVGL —— 与
"ui 与 app 互不依赖"的现有格局冲突。

选 A 的理由：设置项是**有当前值的状态**，状态需要唯一所有者。B 和 C 都绕开了
归属问题。实时性不是选择依据 —— 滑块旋钮的跟手是 LVGL 自己画的，与消息机制无关，
而一次队列投递加任务唤醒是亚毫秒级，60 Hz 拖动感觉不出差别。

## 架构

```
main → {ui, app, svc, app_events, bsp_eebadge}
ui   → {lvgl, app_events, svc, bsp_eebadge}   ← bsp 仅用 display_lock/unlock
app  → {svc, app_events}
svc  → {bsp_eebadge, nvs_flash, esp_timer}
app_events → 叶子（esp_event / freertos）
```

`svc` 本次**不依赖 `app_events`**：没有任何代码发送 `APP_EVT_SETTINGS_CHANGED`，
现在就加这条依赖是声明一个用不到的东西。将来实现自动调光、svc 真的需要广播时
再加 —— 那是一行 `PRIV_REQUIRES` 的事。

`ui` 仍然依赖 `bsp_eebadge`，但**只允许使用 `bsp_display_lock()` /
`bsp_display_unlock()`** —— 那属于 LVGL 线程模型，不是硬件型号。所有硬件设置类
调用转由 svc 承担。

铁律不变：**svc 之上的任何代码都不知道芯片型号、PSRAM 大小或引脚号。**

## 组件：svc

新建 `components/svc/`，本次只有一个源文件 `svc_settings.c`，公开头
`include/svc_settings.h`。

### 对外接口

```c
/** 初始化：nvs_flash_init + 从 NVS 读回设置 + 立即应用到硬件。幂等。 */
esp_err_t svc_init(void);

/** 读当前亮度百分比（5..100）。读 RAM 缓存，不访问硬件。 */
int svc_settings_brightness_get(void);

/** 设亮度：立即应用到面板，并防抖持久化到 NVS。 */
esp_err_t svc_settings_brightness_set(int percent);
```

`svc_settings_brightness_get()` 在 svc 未初始化时返回默认值而非错误码 ——
调用方是页面构建代码，它需要一个能直接用的数值。

### 内部行为

**缓存与并发。** 缓存 `{ int value; bool dirty; }` 由一个 mutex 保护。
`set()` 在 LVGL 任务中执行，防抖回调在 esp_timer 任务中执行，两者访问同一份
缓存。不依赖 int32 访问的原子性。

**写入防抖。** 用 `esp_timer` 单次定时器，**不用 `lv_timer`** —— 后者会让 svc
依赖 LVGL。每次 `set()` 重新 arm 一个 500 ms 的 one-shot；停止操作 500 ms 后
才写一次 NVS。拖动滑块产生的几十次调用只落一次 flash。

**取值范围。** `set()` 将入参钳制到 5..100。下限 5 而非 0：0 会让屏幕全黑，
用户无法再操作回来。与现有滑块范围 `lv_slider_set_range(slider, 5, 100)` 一致。

**NVS 命名空间与键。** 命名空间 `"eebadge"`，键 `"brightness"`（`int32`）。
键不存在时使用默认值 100 并视为正常，不报错 —— 首次开机就是这个情况。

**错误处理。** NVS 读失败：记日志，用默认值继续，UI 仍可用。NVS 写失败：
记日志，保留 dirty 标志，下次防抖窗口重试。面板写失败：把 BSP 的错误码原样
返回给调用方，缓存不更新 —— 缓存必须反映硬件的真实状态。

### 启动顺序

`svc_init()` 必须在 `ui_init()` **之前**，因为页面 `build()` 要读到已经从 NVS
恢复的值：

```c
bsp_display_start();
app_events_init();
svc_init();                    /* nvs_flash_init + 读回 + 应用到硬件 */
bsp_display_lock(0xFFFFFFFF);
ui_init();
bsp_display_unlock();
app_start();
```

`svc_init()` 内读回亮度后**立即应用到面板**，使开机直接是用户上次的亮度，
而不是先亮默认值再跳变。

## 页面事件钩子

### 两类刷新，区别对待

**第一类：数据更新（计数、电量、时间）—— 不加钩子。**
数据走 `app_events` 的 UI 队列，`ui.c` 的 poll timer 调页面的 setter。
`ui_page_main.c` 已经是这个模式：`ui_page_main_set_counter()` 内部检查
`if (s_counter_label)`，而 `destroy()` 将其置 NULL，所以页面不可见时 setter
是安全的空操作。新增一种数据 = 队列加字段 + 页面加 setter，**不碰结构体**。

**第二类：必须投递给"当前页"的广播（切语言）—— 用钩子。**
页面自己无法知道"我是不是当前页"，这个分发只能由页面管理器做。

设置页的 `lang_toggle_cb` 直接调 `ui_retranslate()` 在今天可行，仅因为切语言的
按钮正好在设置页上。语言若从别处改变（BLE 下发、系统事件），该回调就不再是
执行刷新的正确位置。

### 结构体定型

```c
typedef struct {
    const char *name;
    void (*build)(lv_obj_t *screen);              /* 生命周期 */
    void (*destroy)(void);                        /* 生命周期，可 NULL */
    void (*on_notify)(int id, const void *data);  /* 唯一事件钩子，可 NULL */
} lv_lib_pm_page_t;
```

四个字段，此后不再增加。`lv_lib_pm_notify(int id, const void *data)` 转发给
当前页。

`id` 的类型是 `int` 而不是 `app_event_id_t`：`lv_lib_pm` 因此只依赖 LVGL，
保持为可复用的通用页面管理器。`app_event_id_t → int` 的映射放在 `ui.c`。

`build` / `destroy` 保留独立字段 —— 它们是生命周期，与事件不是一回事。

屏上按钮点击不经过这个钩子：在 `build()` 里 `lv_obj_add_event_cb()` 即可。
将来若加实体按键，属于第二类，复用 `on_notify`，仍不需要改结构体。

### 迁移

`ui_page_main.c` 和 `ui_page_settings.c` 的 `on_lang_changed` 改写为
`on_notify(id, data)`，内部按 id 判断。`lv_lib_pm_notify_lang_changed()`
替换为 `lv_lib_pm_notify()`。

## app_events 的改动

新增一个事件 id：

```c
APP_EVT_SETTINGS_CHANGED,   /*!< 设置项被非 UI 来源改变 */
```

**本次没有任何代码发送它。** 它是为自动调光预留的位置：将来 svc 因策略改变
亮度时广播它，UI 收到后更新滑块位置。现在就定义，是为了让"UI 不是唯一的
亮度来源"这件事在接口上成立。

`ui.c` 增加 `app_event_id_t → lv_lib_pm_notify()` 的映射。

## 验证

**改动后仍需成立的行为**

- 开机显示的亮度等于上次设定值，且不出现"先默认后跳变"
- 拖动滑块时面板亮度实时跟随，无可感延迟
- 拖动一次滑块（几十次 VALUE_CHANGED）只产生一次 NVS 写入
- 切语言后当前页文本刷新，主页的 `"计数: N"` 混合文本也正确刷新
- 页面切换动画期间反复切换不崩溃（`lv_lib_pm` 现有的 pending destroy 机制不受影响）

**验证手段**

- 亮度持久化：设为某值 → 断电 → 重新上电 → 观察开机亮度
- 防抖：在 NVS 写入处加 INFO 日志，拖动滑块后确认日志只出现一次
- 无 BSP 泄漏：`grep -rn "bsp_" components/ui/` 的结果只应包含
  `bsp_display_lock` / `bsp_display_unlock`
- 编译期：`ui` 组件的 `REQUIRES` 加入 `svc`

本工程目前没有单元测试框架，上述验证在硬件上以串口日志和肉眼观察进行。

## 遗留问题

- **GPIO21 触摸 INT 不拉低**：芯片能报坐标但 INT 始终为高，现以轮询模式绕过
  （`CONFIG_EEBADGE_TOUCH_POLLING`）。需查硬件网络与上拉。与本设计无关。
- **临时 WiFi 自检块待删除**：含明文凭据。删除时必须确认
  `nvs_flash_init()` 已由 `svc_init()` 承担。
- **EEPROM 定位**：BL24C02F（256 字节）不用于用户设置 —— NVS 的 24 KB
  更合适且自带磨损均衡。EEPROM 留给出厂标识类数据（序列号、板本号、校准值），
  其优势是独立于 flash 擦除和分区表变更。本次不使用它。
