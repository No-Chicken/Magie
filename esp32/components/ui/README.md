# `components/ui` — UI 层

这份文档只讲 UI 层内部的规矩：目录怎么分、每个模块的 API 怎么用、页面怎么写、UI 和外部（业务层）怎么通信、有哪些硬性限制。整机架构（`app`/`app_events`/`bsp_eebadge` 怎么和这里配合）看仓库根目录的 [../../README.md](../../README.md)，这里不重复。

## 目录结构

```
components/ui/
├── include/ui.h          — UI 层唯一的公共入口：ui_init()
├── ui.c                  — UI 层内部实现：注册页面、驱动双通道通信
├── common/               — 可复用的基础库，不依赖具体某个页面
│   ├── lv_lib_pm.*        页面管理器（注册表 + 跳转 + 返回栈）
│   ├── lv_lib_animation.* 动画封装（fade/slide/startup）
│   ├── lv_i18n.*          i18n 多语言字符串表
│   └── ui_helpers.*       页面用的组件工厂（标题/label/按钮）
├── pages/                — 具体页面，每个页面一个 .c/.h
│   ├── ui_page_startup.*  开机页
│   ├── ui_page_main.*     主页
│   └── ui_page_settings.* 设置页
└── fonts/                — 字体资源（中文子集 + 字体选择头）
```

**规矩**：`common/` 里的东西不能反过来 include `pages/` 下的具体页面——`common` 是给 `pages` 用的基础设施，依赖方向只能是单向的 `pages → common`。`pages/` 之间也不要互相 include 对方的 `.c`；页面之间只通过 `lv_lib_pm_goto`/`lv_lib_pm_push` 用字符串名字跳转，不要直接拿别的页面的符号。

页面规模变大（10+ 且要分组）时，`pages/` 允许再按功能分子目录（如 `pages/settings/`），细节见根 README 的 TODO 一节；`common/` 不建议再分子目录，它应该一直保持"少而稳定"。

## 命名规范

| 前缀 | 用在哪 | 举例 |
|------|--------|------|
| `lv_lib_*` | `common/` 里自研的、基于 LVGL 但独立于官方 API 的可复用库 | `lv_lib_pm_goto`、`lv_lib_anim_fade_in` |
| `lv_i18n_*` | i18n 专用 | `lv_i18n_get`、`lv_i18n_set_lang` |
| `ui_page_*` | `pages/` 下的具体页面模块，对外只暴露 `pm_page_t` 实例和必要的 setter | `ui_page_main`、`ui_page_main_set_counter` |
| `ui_*`（不带 `page_`） | `common/ui_helpers.*` 的页面工厂函数，以及 UI 层唯一的入口 `ui_init` | `ui_title`、`ui_button`、`ui_init` |

`lv_lib_*` 特意不用裸 `lv_` 前缀（会让人误以为是 LVGL 官方 API），也特意不叫 `pm_*`（和 ESP-IDF 电源管理的标准缩写 `esp_pm_*` 太像，容易读错/误补全）。新增 `common/` 库时延续这个前缀方式；新增页面时只用 `ui_page_` 前缀，不要发明新前缀。

## API 使用说明

### `lv_lib_pm` — 页面管理器（[lv_lib_pm.h](common/lv_lib_pm.h)）

每个页面是一个 `const lv_lib_pm_page_t`：

```c
typedef struct {
    const char *name;                  // 唯一名字，goto/push 用它做 key
    void (*build)(lv_obj_t *screen);   // 必须实现：在给定 screen 上建 widget
    void (*destroy)(void);             // 可选：screen 销毁前的清理（清空静态指针等）
    void (*on_lang_changed)(void);     // 可选：语言切换时刷新当前页文本
} lv_lib_pm_page_t;
```

生命周期：`lv_lib_pm_register()` 时只是把指针存进注册表，**不会**调用 `build`。真正 `build` 发生在这个页面即将显示的那一刻（`goto`/`push`/`pop`/`next`/`prev`），每次都是全新建一个 `lv_obj_t *screen`，切走之后旧 screen 连同它的子 widget 一起被 LVGL 删除、`destroy` 钩子随后触发——所以页面里存的 widget 指针（比如 `s_counter_label`）只在"当前显示"这段时间内有效，`destroy` 里应该把它们清空成 `NULL`，避免野指针。

跳转 API，按场景选：

| 要做什么 | 用哪个 | 行为 |
|---|---|---|
| tab 之间横向切换、首页↔子页替换 | `lv_lib_pm_goto(name)` | 清空返回栈——因为旧的返回路径不再指向"回家"的路 |
| 按注册顺序循环切换（如左右滑页） | `lv_lib_pm_next()` / `lv_lib_pm_prev()` | 同样清空返回栈 |
| 往下钻取子菜单（设置→网络设置→WiFi详情） | `lv_lib_pm_push(name)` | 把当前页压栈，动画方向固定向左 |
| 子菜单返回上一级 | `lv_lib_pm_pop()` | 弹栈，动画方向固定向右（和 push 相反，视觉上有"退回"的感觉） |
| 判断该不该显示返回按钮 | `lv_lib_pm_can_pop()` | 栈非空才返回 true |

容量上限在 [lv_lib_pm.c](common/lv_lib_pm.c) 顶部：`LV_LIB_PM_MAX_PAGES`（现 24，页面总数上限）、`LV_LIB_PM_MAX_STACK`（现 8，返回栈深度，满了会静默丢弃最旧的一层而不是拒绝跳转）。页面/菜单层级继续变多就上调这两个数。

语言切换后要刷新当前页文字，走 `lv_lib_pm_notify_lang_changed()`（`ui.c` 里已经接好，页面自己不用管）。

### `lv_lib_anim` — 动画（[lv_lib_animation.h](common/lv_lib_animation.h)）

三个函数，都是对 `lv_anim` 的薄封装，不需要页面自己写 `lv_anim_t`：

- `lv_lib_anim_fade_in(obj, ms)` — 透明度 0→满，`ms` 毫秒。
- `lv_lib_anim_slide_in(obj, dir, ms)` — 从屏幕边缘滑入到当前对齐位置，`dir` 是 `LV_LIB_ANIM_DIR_{LEFT,RIGHT,TOP,BOTTOM}`。调用前必须已经 `lv_obj_align` 好目标位置，函数内部用 `lv_obj_update_layout` 读出目标坐标再动画过去。
- `lv_lib_anim_startup(obj, done_cb)` — 固定 600ms 淡入，动画结束后调 `done_cb`（可以是 `NULL`）。目前只有 `ui_page_startup` 用它跳到主页，也可以复用给别的"进场动画后自动跳转"场景。

### `lv_i18n` — 多语言（[lv_i18n.h](common/lv_i18n.h)）

`[语言][键]` 二维字符串表，调用处用 `_(KEY)` 宏（展开成 `lv_i18n_get(KEY)`）。

新增一条词条：

1. `lv_i18n.h` 的 `lv_i18n_key_t` 枚举里加一个键（放在 `LV_I18N_KEY_COUNT` 前面）。
2. `lv_i18n.c` 的 `s_table` 里，`LV_I18N_LANG_EN` 和 `LV_I18N_LANG_ZH` 两行各填一个值。
3. 如果引入了字体子集里没有的新汉字，必须重新生成字体（见下面"字体子集"一节），否则新汉字会显示成方块或空白。

`lv_i18n_set_lang()` 切换语言并广播 `APP_EVT_LANG_CHANGED`（这是 UI 唯一会主动往 `app_events` 发的东西，其余都是业务层往 UI 发）；UI 侧收到后统一走 `lv_lib_pm_notify_lang_changed()`，不需要页面自己订阅事件。

### `ui_helpers` — 页面组件工厂（[ui_helpers.h](common/ui_helpers.h)）

页面 `build()` 里拼 UI 用这几个，不要在页面里手写 `lv_obj_set_style_*`：

- `ui_style_screen(screen)` — 统一的深色背景 + 默认字体/文字颜色，每个页面的 `build()` 第一行都应该调用它。
- `ui_title(parent, key)` — 居中标题 label，`key` 是 `lv_i18n_key_t`。
- `ui_label(parent, text)` — 普通文本 label，传原始字符串（如果要走 i18n，自己套 `_(key)`）。
- `ui_button(parent, key, cb, user)` — 160x56 的按钮，居中文字来自 `key`，点击回调 `cb`。

新增页面通用样式（按钮尺寸、背景色）要改，改这几个函数就行，不要在各页面里各自为政。

### 字体子集

`fonts/font_cjk_20.c` 是用 `lv_font_conv` 从系统字体生成的子集，只包含 ASCII + i18n 表里实际用到的汉字，选择集中在 [fonts/ui_fonts.h](fonts/ui_fonts.h) 的 `UI_FONT_DEFAULT`。改了中文词条、引入新汉字之后必须重新生成，命令见根 README「中文字体子集」一节。忘记重新生成的后果：新汉字在设备上显示为空白/方块，编译期不会报错，容易被漏掉。

## 与外部（业务层）通信

UI 层只能通过 `app_events` 组件和 `app`/业务任务打交道，**永远不允许 `#include` 任何 `app`/`task_*` 的头文件**，也不允许反过来被 `app` include（`ui` 和 `app` 是兄弟组件，互不知道对方存在，只共同认识 `app_events`）。

两条通道，选哪条看数据频率：

- **高频数据（队列）**：业务侧 `app_ui_post(&msg)`，UI 侧 `ui.c` 里的 `lv_timer`（`ui_poll_timer`）每 50ms `app_ui_receive()` 抽干队列，回调**跑在 LVGL 任务里**，直接改 widget 不用加锁。新增一种高频数据：在 `app_ui_msg_t` 里加字段（目前只有一个 `counter`，多种数据并存时的方案见根 README 的 TODO），在 `ui_poll_timer` 里加对应的 `ui_page_xxx_set_yyy()` 调用。
- **低频广播（事件）**：业务侧 `app_event_post(id, data, size)`，UI 侧 `app_event_handler_register()` 注册的 handler **跑在 esp_event loop 任务**，不是 LVGL 任务——handler 里只要碰 LVGL API，**必须**先 `bsp_display_lock(0xFFFFFFFF)`，用完 `bsp_display_unlock()`，参考 `ui.c` 里 `on_lang_changed_evt` 的写法。新增一种广播事件：在 `app_events.h` 的 `app_event_id_t` 加一个 id，在 `ui_init()` 里 `app_event_handler_register()`。

UI 层自己往外发的东西只有一个：`lv_i18n_set_lang()` 内部调用 `app_event_post(APP_EVT_LANG_CHANGED, ...)`。除此之外 UI 是纯被动的——只消费业务层发来的数据/事件，不主动触发业务逻辑（按钮点击如果需要触发业务动作，也应该走 `app_event_post`，不要指望 UI 直接调用业务函数）。

## UI 层的硬性限制

1. **不知道芯片/引脚/板子信息**。UI 只认 `bsp_eebadge` 暴露的稳定 API（`bsp_display_lock/unlock`、`bsp_display_brightness_*`、`bsp_display_rotation_set`），不能 include `boards/*/board.h`，不能出现具体引脚号或芯片型号判断。
2. **不直接调用业务层代码**，只通过 `app_events` 通信（见上）。
3. **LVGL 不是线程安全的**：只有 `ui.c` 的 `ui_poll_timer` 回调和 `ui_init()` 本身（在 `bsp_display_lock` 保护下调用，见 `main.c`）能默认假设自己在 LVGL 任务里；任何从 esp_event handler 或别的任务碰 LVGL 的代码都必须显式 `bsp_display_lock`。
4. **页面之间不共享可变状态**。页面内的 `static` 变量只在该页面当前显示期间有效，`destroy()` 钩子必须清空指向已销毁 widget 的指针；不要用页面级 `static` 存"应该属于业务层"的数据（比如设置项的值），那种数据的持久化应该在 `app` 层做（NVS 等），UI 只负责显示当前值。
5. **`build()` 里不做耗时操作**。页面切换动画期间 `build()` 是同步跑在 LVGL 任务里的，塞文件 IO、网络请求等阻塞操作会卡住整个界面刷新；耗时操作应该放业务任务里做，做完通过 `app_events` 通知 UI 再来更新界面。
6. **注册表和返回栈都是定长的**（`LV_LIB_PM_MAX_PAGES=24`、`LV_LIB_PM_MAX_STACK=8`），页面/菜单层级规划超过这个量级时记得先调大常量，不要指望它们会自动扩容（不会，是静态数组）。

## 新增一个页面（速查）

1. `pages/` 下新建 `ui_page_foo.c/.h`，`.h` 里只 `extern const lv_lib_pm_page_t ui_page_foo;`（+ 需要的话，页面自己的 setter 声明）。
2. `.c` 里实现 `build`（必须）、按需 `destroy`/`on_lang_changed`，`build()` 第一行调 `ui_style_screen(screen)`，其余用 `ui_helpers` 工厂函数拼界面。
3. 定义 `const lv_lib_pm_page_t ui_page_foo = { .name = "foo", .build = build, .destroy = destroy, .on_lang_changed = on_lang_changed };`（没有的钩子填 `NULL`）。
4. [ui.c](ui.c) 的 `ui_init()` 里 `lv_lib_pm_register(&ui_page_foo);`。
5. [CMakeLists.txt](CMakeLists.txt) 的 `SRCS` 加 `"pages/ui_page_foo.c"`。
6. 别的页面用 `lv_lib_pm_goto("foo")`（横向）或 `lv_lib_pm_push("foo")`（钻取子菜单，对应加个"返回"按钮调 `lv_lib_pm_pop()`）跳过来。
