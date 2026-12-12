# `components/ui` — UI 层

只讲 UI 层内部的规矩：目录、模块 API、页面写法、与业务层通信、硬性限制。整机分层与通信通道的判据见 [固件 README](../../README.md#架构)，用户可见行为见 [操作说明](../../docs/user-guide.md)。

## 目录结构

```
components/ui/
├── include/ui.h          — UI 层唯一的公共入口：ui_init()
├── ui.c                  — 注册页面；把 app_bridge 事件 / 快照转给当前页
├── ui_input.*            — KEY 手势的统一分发
├── common/               — 页面共用的控件与工具
│   ├── lv_lib_pm.*        页面管理器（注册表 + 跳转 + 返回栈）
│   ├── lv_lib_animation.* 动画封装（透明度、互换滑动、开机淡入）
│   ├── lv_lib_sheet.*     TOP/HOME/BOTTOM 三位置抽屉
│   ├── lv_i18n.*          i18n 表（构建生成，不提交）
│   ├── ui_notify.h        投递给当前页的通知 id
│   ├── ui_helpers.*       组件工厂（标题 / label / 按钮）与自动重译
│   ├── ui_modal.*         共用遮罩、按钮行与确认弹窗
│   ├── ui_charge_ring.*   屏幕边缘电量环（插线动画与充电展示页共用）
│   └── ui_*               素材选择、壁纸缓存、语言切换、手机操作确认等
├── i18n/                 — strings.csv（唯一数据源）+ gen_i18n.py
├── pages/                — 按功能分组
│   ├── home/             主页与快捷栏
│   ├── menu/             菜单 model、Root 轮播、Host 局部栈
│   │   └── views/        设置及子页、应用大厅、固件升级、图片传输及配对
│   ├── apps/             应用运行页、安装页、帧绘制
│   ├── gif/              GIF 页
│   └── system/           开机、充电、关机页
└── fonts/                — CJK 子集、图标字体、各文字角色的字体与行距
```

页面通过头文件使用共用模块，全局跳转用注册名。`common/ui_app_title.c` 和应用画布共用 `pages/apps/ui_app_font.h` 的包内字体接口。新增源文件要列入 [CMakeLists.txt](CMakeLists.txt)。

## 两级导航

**全局页面**由 `lv_lib_pm` 管理。[ui_init()](ui.c) 注册 `startup`、`home`、`gif`、`charge`、`shutdown`、`app`（应用运行）和 `app_install`（应用接收）。另有两个入口复用 Home 的 screen 布局。应用退出时通过 `apps` 打开应用大厅，从应用接收页去配对时通过 `pairing` 打开「设置 → 配对」。

**菜单子界面**实现 `ui_menu_view_t`，由 [MenuHost](pages/menu/ui_menu_host.c) 在 Home 的 BOTTOM 抽屉里 push/pop。栈最多 4 层，只为当前子页保留控件。返回上级时会重新 build，需要保留的状态应放在控件外。

菜单选中项只在本次开机内保留，开机后默认选中「设置」。[Home](pages/home/ui_page_home.c) 切换静态图片时用 `svc_settings_wallpaper_index_set()` 保存编号，重建时用 `svc_settings_wallpaper_index_get()` 恢复，重启后也能继续浏览。

- `horizontal_back` 允许从左右边缘向内滑退一级，也可下拉顶部横杠回 Home。`block_swipe` 隐藏横杠并禁用滑动返回。`busy` 阻止自动锁屏和充电屏保，KEY 短按交给当前 View 自行处理。
- 固件升级、图片传输和配对都设置了 `block_swipe` 与 `busy`，KEY 不能退出。应用接收是独立全局页，KEY 短按等同于点底部按钮。等待文件期间没有自动退出倒计时。
- 取消接收时，固件和图片页调用 `svc_ota_disable()`，应用接收页调用 `svc_apps_receive_close()`。关闭失败时留页。销毁时清理定时器和异步回调，再关闭对应服务。

## 命名

| 前缀 | 用在哪 | 举例 |
|------|--------|------|
| `lv_lib_*` | `common/` 自研、基于 LVGL 的可复用库 | `lv_lib_pm_goto`、`lv_lib_anim_fade_to` |
| `lv_i18n_*` | i18n | `lv_i18n_get`、`lv_i18n_set_lang` |
| `ui_page_*` | 全局页面，对外只暴露页面实例和必要的 setter | `ui_page_home`、`ui_page_home_panel_set_battery` |
| `ui_menu_*` | 菜单内的 View 与局部导航 | `ui_menu_host_push`、`ui_menu_apps_focus` |
| `ui_*` | 工厂函数与 UI 入口 | `ui_title`、`ui_button`、`ui_init` |

`lv_lib_*` 不用裸 `lv_`（会被误认为 LVGL 官方 API），也不叫 `pm_*`（与 `esp_pm_*` 易混）。

## API

### `lv_lib_pm` — 页面管理器（[lv_lib_pm.h](common/lv_lib_pm.h)）

```c
typedef struct {
    const char *name;                            // goto/push 的 key
    void (*build)(lv_obj_t *screen);             // 必须：在给定 screen 上建 widget
    void (*destroy)(void);                       // 可选：清空静态指针、停自有 timer
    void (*on_notify)(int id, const void *data); // 可选：当前页收到通知
} lv_lib_pm_page_t;
```

`id` 是 `int`：`lv_lib_pm` 只依赖 LVGL，通知语义在 [ui_notify.h](common/ui_notify.h) 约定。新增一种通知只改 `ui_notify.h` 和 `ui.c` 的映射，不给这个结构体加字段。

切屏时**先调旧页 `destroy()`，再 build 新 screen**，都在动画开始前同步完成。旧页要及时清空控件引用、停止回调，保留退场动画仍要绘制的内容。LVGL 在动画结束后删除旧 screen。依附在画布上的资源等到 `LV_EVENT_DELETE` 再释放，可参考 [GIF 播放器](pages/gif/ui_page_gif.c) 和 [应用画布](pages/apps/ui_page_apps.c)。

| 要做什么 | 用哪个 | 行为 |
|---|---|---|
| 横向切换、首页 ↔ 子页替换 | `lv_lib_pm_goto(name)` | 清空返回栈 |
| 钻取下一级 | `lv_lib_pm_push(name)` | 当前页压栈 |
| 直接进应用，退出时回大厅 | `lv_lib_pm_push_with_return("app", "apps")` | 将返回目标记入栈，启动时跳过大厅的构建 |
| 从大厅收回抽屉 | `lv_lib_pm_replace_current("home")` | 只改当前注册项，复用已有控件和返回栈 |
| 返回上一级 | `lv_lib_pm_pop()` | 弹栈 |
| 是否可返回 | `lv_lib_pm_can_pop()` | 栈非空为 true |

容量在 [lv_lib_pm.c](common/lv_lib_pm.c) 顶部：`LV_LIB_PM_MAX_PAGES`、`LV_LIB_PM_MAX_STACK`（静态数组，满栈丢弃最旧一层）。

### `lv_lib_anim` — 动画（[lv_lib_animation.h](common/lv_lib_animation.h)）

- `lv_lib_anim_fade_to(obj, opa, ms, done_cb, user_data)`：从当前透明度过渡到目标，完成回调与上下文属于各自动画；返回 false 时由调用方降级。
- `lv_lib_anim_fade_cancel(obj)`：只取消本库的透明度动画，不触发完成回调、不影响位移动画，离页可安全调用。
- `lv_lib_anim_slide_swap(out, in, distance, ms, done_cb)`：两个对象同向平移互换（壁纸切换）。
- `lv_lib_anim_startup_with_progress(obj, done_cb, progress_cb)`：启动页在图标滚动期间同步渐亮背光，三列依次停在挂坠、手柄、拼图，随后显示 Magie 字标、星点和副标题，短暂停留后进入 Home。

### `lv_i18n` — 多语言

[i18n/strings.csv](i18n/strings.csv) 一行一个键、一列一种语言，构建时生成 `common/lv_i18n.h/.c`（`[语言][键]` 表 + `_(KEY)` 宏）。键是编译期枚举，改名或删除会在编译期报错；漏填某种语言直接构建失败，并打印需要加入字体子集的字符。手动生成：`python i18n/gen_i18n.py i18n/strings.csv common`。

切换语言用 `ui_language_set()`：先经 `svc_settings_language_set()` 写 NVS，成功后再切换 i18n 并广播 `APP_EVT_LANG_CHANGED`；失败保留原语言。开机 `ui_language_init()` 在建页面前恢复语言，缺失或非法值回退英语。

### `ui_helpers` — 组件工厂（[ui_helpers.h](common/ui_helpers.h)）

工厂函数只覆盖默认样式这一常见场景；样式不同就直接手写那一个控件，不要给工厂函数加样式参数。

- `ui_style_screen(screen)`：为全局页面设置统一背景与默认字体。
- `ui_title(parent, key)` / `ui_i18n_label(parent, key)` / `ui_button(parent, key, cb, user)`：固定 i18n 短语，自动打标签。
- `ui_label(parent, text)`：运行时拼出的动态文本，不打标签，页面在 `on_notify` 里自己重拼。
- `ui_apply_font(label, role)`：按文字角色应用字体与行距，四种语言共用[同一张表](fonts/ui_fonts.c)。
- `ui_i18n_tag(label, key, role)`：给手写控件打标签，纳入自动重译。
- `ui_retranslate(lv_screen_active())`：收到 `UI_NOTIFY_LANG_CHANGED` 时一行完成重译，不要维护一堆静态指针逐个 `set_text`。

### `ui_fonts` — 字体角色

切换应用时立即异步读取包内标题字体。如果系统字库已经覆盖当前译名，可先绘制该译名。需要包内字形时，等待读取结果后再显示；仅在最终缺字时回退到默认名或应用 ID。

`ui_font_get(role)` 查 `{font, line_space}`，四语共用 Noto Sans Medium 字体子集。五个字号均保留可打印 ASCII 与 `i18n/strings.csv` 的全部中日韩文字，4bpp 位图使用 LVGL 无损压缩。改动中日韩文字后，用 `tools/codegen/generate_ui_fonts.ps1` 同批生成 18/24/28/36/48 字号。新增 role 时，在 `ui_fonts.h` 加枚举并补齐 `ui_fonts.c` 的字体与行距。

TinyRT 轻应用的名称、译名和界面用字随应用包分发。`ui_app_fonts_get()` 按字体编号和字号精确匹配，缺少该组合时用最接近的系统字号。大厅和确认弹窗优先绘制包内默认字体的 28 px 字形，沿用系统 28 px 的行高和基线，与「添加应用」对齐。首次远程安装时，包尚未传入，确认弹窗可先显示应用 ID。更新应用标题、译名或字体时，按 [SDK 字体说明](https://github.com/No-Chicken/tinyrt-sdk/blob/main/docs/app-json.md) 重新打包应用即可。

新增字符时，先用 [prepare_noto_font.py](../../tools/codegen/prepare_noto_font.py) 从完整字体更新中间 TTF，再运行 [generate_ui_fonts.ps1](../../tools/codegen/generate_ui_fonts.ps1)。只更新 CSV 或沿用旧的中间 TTF 都可能留下缺字。在 `esp32` 目录执行（Python 环境需有 `fontTools`，并准备以下源字体）：

```powershell
python -X utf8 tools/codegen/prepare_noto_font.py build/ui-fonts/NotoSansSC-full.ttf build/ui-fonts/NotoSansSC-Medium.ttf
powershell -NoProfile -ExecutionPolicy Bypass -File tools/codegen/generate_ui_fonts.ps1 -KoreanFont build/ui-fonts/NotoSansCJKkr-Medium.otf
```

正常构建会重新生成 `common/lv_i18n.c/.h`，不要手改这两个文件。生成后通过主机回归中的 `ui_font_coverage` 检查四语字形覆盖，并查看实际页面；字形齐全不代表按钮宽度足够。

### `ui_modal` — 共用弹窗（[ui_modal.h](common/ui_modal.h)）

`ui_modal_overlay_create` 是半透明全屏遮罩，`ui_modal_buttons_create` 是等宽操作行，`ui_modal_confirm_create` 组合标题、说明与确认 / 取消；应用删除与恢复设置共用 `ui_modal_settings_confirm_create`。业务回调、忙碌状态与关闭时机由调用页负责，模板不调用服务。动态说明改变时同步更新 i18n 标签。

### 图标

图标由设计方在 Figma 统一设计，经 iconfont 导出为 C 字体，码点名称在 [fonts/ui_icons.h](fonts/ui_icons.h)。新图标需求找设计方，不用手绘、emoji 或其他图标库替代。

## 与业务层通信

UI 通过 `app_bridge` 接收采集任务的数据，通过 `svc_*` 读取或修改业务状态。不要引用 `components/app` 里的任务头文件。

- **事件**由 [ui.c](ui.c) 的 `on_app_event()` 在 esp_event 任务处理。访问 LVGL 前先取显示锁。语言、设置和素材变化经 `lv_lib_pm_notify()` 通知当前页。
- **充电和按键**可能触发切屏，交给 LVGL 任务执行。充电事件只保留最新状态，切屏结束后由 `ui_poll_timer()` 处理。按键经 `lv_async_call()` 投递给 [ui_input_key()](ui_input.c)，切屏期间的按键会被忽略。
- **电量**由 `ui_poll_timer()` 从 `app_snapshot_battery_get()` 读内存快照。首次采样前返回 `ESP_ERR_NOT_FOUND`，电量 `-1` 表示未装电池。固件升级入口单独调用一次 `svc_power_battery_get()` 检查最新电量，该调用会访问硬件。

### 轻应用的画面和输入

[应用运行页](pages/apps/ui_page_apps.c) 收到 `APP_EVT_APP_FRAME_READY` 后唤醒绘制定时器。`frame_tick()` 按会话和帧序号调用 `svc_apps_frame_acquire()`，绘制完成后调用 `svc_apps_frame_release()`。帧和随帧取得的字体只在这两次调用之间有效。

符合条件的光栅帧由 [ui_app_present.c](pages/apps/ui_app_present.c) 分条送屏。切屏期间暂停直出。显示系统弹窗、麦克风红点等覆盖内容时，应用回到 LVGL 画布合成，这样系统控件才可见。

按下时用 `svc_apps_edge_owned(session)` 判断应用是否接管边缘。已接管时将整段触摸交给应用。默认由 `ui_back_edge()` 判断起点，宿主先保留边缘按下事件，确认点击、纵向拖动或长按后再补发。向内侧滑返回大厅时，应用收不到这次触摸。KEY 的订阅独立于边缘手势，未订阅时短按返回，长按始终可退出。

## 硬性限制

1. **不知道芯片、引脚、板子**。普通页面只用 `bsp_display_lock()` / `bsp_display_unlock()`。现有轻应用直出和系统图层协调还用到 `bsp_display_direct_*`。硬件设置走 `svc`，持续采集的数据读快照。
2. **不直接调用业务层**，只经 `app_bridge` 或 `svc_*`。
3. **LVGL 不是线程安全的**：只有 LVGL 任务内的回调与 `ui_init()`（`main.c` 持锁调用）可以直接碰 LVGL，其它上下文一律加锁。
4. **页面之间不共享可变状态**。页面持有的控件指针只在显示期间有效，`destroy()` 必须清空这些指针。设置类数据属于 `svc`。
5. **`build()` 不做耗时操作**：它同步运行在 LVGL 任务里，阻塞会卡住刷新。

## 新增一个全局页面

1. `pages/<group>/ui_page_foo.c/.h`；`.h` 只声明 `extern const lv_lib_pm_page_t ui_page_foo;` 与必要 setter。
2. 实现 `build`（首行 `ui_style_screen(screen)`），按需 `destroy` / `on_notify`；静态文本用工厂函数，`on_notify` 收到 `UI_NOTIFY_LANG_CHANGED` 时 `ui_retranslate(lv_screen_active())`。
3. 在 [ui.c](ui.c) 的 `ui_init()` 里 `lv_lib_pm_register(&ui_page_foo)`，在 [CMakeLists.txt](CMakeLists.txt) 加源文件。

菜单内的新界面实现 `ui_menu_view_t`，加入 [ui_menu_views.h](pages/menu/views/ui_menu_views.h) 与菜单 model，由 Host 导航。

## 测试

[tests/host](../../tests/host/README.md) 用真实 LVGL、软件输入与截图跑主机回归，服务独立目标链接真实产品源文件，平台依赖使用可控替身；Windows 仿真见 [tools/simulator](../../tools/simulator/README.md)，平台替身只放在仿真目录，生产页面不加 Windows 条件分支。主机测试不能替代板上 BLE、帧率、触摸和堆内存验证。
