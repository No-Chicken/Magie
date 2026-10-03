# `components/ui` — UI 层

这份文档只讲 UI 层内部的规矩：目录怎么分、每个模块的 API 怎么用、页面怎么写、UI 和外部（业务层）怎么通信、有哪些硬性限制。整机架构（`app`/`app_bridge`/`bsp_eebadge` 怎么和这里配合）看仓库根目录的 [../../README.md](../../README.md)，这里不重复。

## 目录结构

```
components/ui/
├── include/ui.h          — UI 层唯一的公共入口：ui_init()
├── ui.c                  — UI 层内部实现：注册页面、驱动双通道通信
├── common/               — 可复用的基础库，不依赖具体某个页面
│   ├── lv_lib_pm.*        页面管理器（注册表 + 跳转 + 返回栈）
│   ├── lv_lib_animation.* 动画封装（fade/slide/startup）
│   ├── lv_lib_sheet.*     TOP/HOME/BOTTOM 三位置抽屉（跟手拖拽 + 稳定吸附）
│   ├── lv_i18n.*          i18n 字符串表（生成文件，见 i18n/，不进 git）
│   ├── ui_notify.h        投递给当前页的通知 id 约定（见 lv_lib_pm 的 on_notify）
│   └── ui_helpers.*       页面用的组件工厂（标题/label/按钮）
├── i18n/                 — i18n 数据源 + 生成脚本
│   ├── strings.csv        词条唯一数据源，一行一个键、一列一种语言
│   └── gen_i18n.py        构建时把 strings.csv 生成 common/lv_i18n.*
├── pages/                — 按功能分组；全局 screen 与局部 View 分开管理
│   ├── home/             主页、上方快捷栏
│   ├── menu/             菜单 model、Root 轮播、Host 局部栈
│   │   └── views/        设置占位、游戏占位、升级与传图
│   ├── gif/              GIF 全局页
│   └── system/           开机、充电、关机页
└── fonts/                — 字体资源（CJK 子集 + role×script 选择表）
```

**规矩**：`common/` 里的东西不能反过来 include `pages/` 下的具体页面——`common` 是给 `pages` 用的基础设施，依赖方向只能是单向的 `pages → common`。`pages/` 之间也不要互相 include 对方的 `.c`；页面之间只通过 `lv_lib_pm_goto`/`lv_lib_pm_push` 用字符串名字跳转，不要直接拿别的页面的符号。

新增页面放到对应功能目录，CMake 保持显式源列表，跨目录 include 写出目录。`common/` 保持少而稳定。

### Home 内的 Menu（首期模板）

Home 只创建一个三位置 Sheet：下拉打开 TOP 快捷栏，上拉打开 BOTTOM 菜单，中间 HOME 露出壁纸。菜单项按 **主图（图库） → 设置 → 游戏 → 升级与传图（BLE/USB）** 循环；主图直接收回 Home。标题 48 px、iconfont 96 px，间距 150 px；同屏主要显示中心及左右邻项，其余项目通过循环到达。中心白球固定居中，直径 144 px，按压缩至 85%，吸附后 104% → 100% 回弹。

全局 `lv_lib_pm` 仍然管理 screen；Menu 子页使用 `ui_menu_host_push/pop`，**不注册全局页、不调用 `lv_screen_load`**。Host 常驻横线热区，最多记录 4 层 View，只有当前 View 有 widget；返回上级时重新 build，所以需要保留的业务状态不得存在 widget 中。菜单内部的 `ui_menu_*` 是组合组件/局部导航接口，不是新增全局页面前缀。

- 设置页为纵向等大卡片：版本信息、语言、传输通道、交互设置、恢复设置。版本行副标题显示固件版本，点击进入详情，列出固件、TinyRT、SDK、ESP-IDF、LVGL 五项模块版本，可纵向滚动；不包含游戏子应用。版本值读取 `svc_device_info_get()`，来源是当前设备固件构建。
- 传输通道子页沿用语言选择的卡片和“当前”标记，仅 BLE、USB 两项；设置行图标 U+E622、颜色 #1E8E3E。成功保存 NVS 后更新当前选择，接收中拒绝更改，旧通道编号 1 回退 BLE。USB 首版仅支持签名固件 `.bin`；应用包与素材仍使用 BLE。
- 语言子页仅显示四种语言自称，不含旗帜或图标；用 `ui_language_set()` 保存成功后切换。版本、传输通道、语言及恢复确认等局部 View 设置 `horizontal_back`：左右滑退一级，顶部固定横杠下拉回 Home。竖向列表先锁定轴后，不把横向抖动解释为 Back。没有顶部返回按钮。
- 文字采用 Noto Sans Medium，统一 18/24/28/36/48 五字号；新增文字同批重生成，保留原图标。固件、TinyRT、SDK 版本分别由 `esp32/VERSION`、`tinyrt/VERSION`、`tinyrt-sdk/VERSION` 管理；CMake 生成设备版本定义，UI 不另存版本号。
- Windows 仿真直接编译本目录 UI，硬件替代实现位于 `tools/simulator/`，不在生产页面中添加 Windows 条件分支。
- Menu 逻辑选中项在本次开机内保留：Sheet 收回、子页退出和 Home 控件重建都不归零；冷启动仍从主图开始。这是 UI 导航状态，只存 RAM，不写 NVS。
- 图标颜色由实际水平位置连续计算：中心黑色，距离达到一个图标间距时为白色；仅中心附近的当前/候选两项参与渐变，按压不会把全部图标染灰。
- 快捷栏蓝牙按钮通过 Home 注入的回调打开同一个升级与传图 View；Sheet 到 BOTTOM 停稳后才启动接收。导航中断并停在 HOME/TOP 或 Home destroy 时取消待打开请求。
- Back/取消退局部一级；普通子页上滑回 Launcher，由同一个 MenuHost 处理；滚轮独占其竖向手势。接收 View 设置 `block_swipe`，Host 隐藏横线并通知 Home 将 Sheet 触摸滚动方向设为 NONE；退出后按当前 View 恢复导航，程序化返回不受影响。
- 只有输入已释放、滚动动画已结束、位置命中 HOME ±1 px，才清空局部栈。接收 View 在按钮取消、搜索超时返回、成功返回或全局离开时删除轮询/搜索定时器，并调用 `svc_ota_disable()` 停止广播/连接/未完成接收；已成功写入的内容不撤销。
- 局部卸载可删除自己的 child 容器；全局 `destroy()` 只清指针、停自有 timer/动画、关闭接收通道，旧 screen 的 widget 仍交给 LVGL 删除。Home 先解除 Sheet 状态回调，避免旧 screen 回调误伤新 Home。
- Home 的 `on_notify` 转发给 Host，再转发当前 View；语言切换重翻译控件，素材更新继续使用 Home 原有壁纸重建逻辑。
- 接收页复用 `svc_ota_enable/disable` 和两份内存快照，200 ms 刷新。`started_us` 标识每轮 begin（包括 begin 失败），只显示本次进页后最新目标的状态，避免短传输漏检和历史成功串页。
- 设备端实际是 BLE 广播等待发送端；“蓝牙搜索中…”是约定的 UI 文案。已连接后显示“已连接.”，后缀每 600 ms 按 1→2→3 个点循环。搜索/连接之间切换时，同一个白色放大镜直接停止或恢复运动、居中归位，并保持完全不透明，不做淡入淡出。切换接收/成功/失败等不同图标或颜色时仍以 100 ms 淡出、140 ms 淡入，快速变化只保留最新目标，进度及语言刷新不重播；首次进页直接显示。离页取消自有透明度动画，不修改退场控件。动画与主机验证不能证明板上显示刷新没有阻塞。
- 非成功按钮为暗红 `#70362C` 的取消；服务确认 SUCCESS 后才变蓝，固件显示“重启(5s)”、素材显示“返回(5s)”。点击立即执行，5 秒到期自动执行；返回目标是 Home，不是菜单。倒计时按单调时钟计算，不等待图标动画，新传输或销毁会撤销旧倒计时；动态按钮自行翻译，避免全屏重译覆盖秒数。
- 连续搜索 30 秒未连接时显示“搜索超时”和红色 `trans_fail` 图标，隐藏进度，暗红按钮显示“取消(5s)”。点击立即停止服务并返回上一层菜单，未点击则 5 秒后执行相同动作；停止失败留页显示失败，可手动重试。连接或接收状态优先并取消超时倒计时，再次搜索重新计时；语言切换不重置期限。
- 快捷入口展开期间和接收页存在期间均抑制 USB 空闲 15 s 和插线自动进入充电页。接收页屏蔽 KEY 单按、双击及长按；等待、接收和失败只允许点取消，`svc_ota_disable()` 成功后才退出，停止失败则留页。成功后的按钮和 5 秒自动重启／返回保持不变。锁定或删除面板打开时同样抑制充电页入口。

### 统一返回、锁定和素材管理

全局 screen 栈、Home 的 Sheet 和 Menu Host 的局部栈各自保留职责；KEY 返回按当前可见层处理，一次只退一层：删除面板 → 菜单子页 → 抽屉 → 全局页面。删除面板返回等同“取消”，纯 Home 返回为空操作；接收 View 例外，屏蔽全部 KEY 事件，退出由页面按钮、搜索超时或成功倒计时执行。

- 展示页左右滑切换同类别素材；长按屏幕在 Home 图片 / GIF 之间切换。KEY 双击打开删除面板；上方勾选当前素材，左右浏览保留多选，底部删除 / 取消。未选择时不能删除；点击删除即最终确认，不再套确认弹窗。背景 panel 的 `bg_opa=192`，预览和按钮保持自身不透明度；GIF 使用静态帧预览。
- **KEY 长按锁定只在纯 Home 生效**：Sheet 在 HOME 停稳、没有弹层或删除面板。GIF、菜单子页、传输、充电及关机页长按不锁定，不使用“全局跳回首页再锁定”的逻辑。
- 锁定后拦截触摸，单按 / 双击不再导航；触摸或按键仅提示锁图标抖动并隐藏，再次长按 KEY 解锁。锁图标 `iconfont36/0xe616`，`TOP_MID (0, 26)`。锁定期间暂停自动充电页入口，维持 Home 展示。
- 充电入口统一调用 `ui_page_charge_enter(idle)`，左右手势、KEY 和拔线统一调用 `ui_page_charge_back(dir)`。`idle=true` 返回 Home 并清空全局栈；插线的 `idle=false` 返回原页。重复进入当前 charge 不改写进入原因，非 charge 调用 back 无操作。
- 关机文案使用旋钮右侧固定宽度的 label，文本居中，label 垂直居中；短中文和较长英文共用布局，拖动旋钮仍让文案淡出。

完整操作表和底部 LVGL 性能栏开关见根 README 的“用户操作”“关闭底部 LVGL 性能栏”。字体仍是待完成项：当前 CJK 及英文、中文混排视觉需要后续统一调整，本次不更换正文字体。

本地回归见 [tools/ui_tests](../../tools/ui_tests/README.md)。使用真实 LVGL 和软件输入/截图，服务以快照桩代替；不能替代板上 BLE、FPS、触摸和堆内存测试。

## 命名规范

| 前缀 | 用在哪 | 举例 |
|------|--------|------|
| `lv_lib_*` | `common/` 里自研的、基于 LVGL 但独立于官方 API 的可复用库 | `lv_lib_pm_goto`、`lv_lib_anim_fade_in` |
| `lv_i18n_*` | i18n 专用 | `lv_i18n_get`、`lv_i18n_set_lang` |
| `ui_page_*` | `pages/` 下的具体页面模块，对外只暴露 `pm_page_t` 实例和必要的 setter | `ui_page_home`、`ui_page_home_panel_set_battery` |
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
    void (*on_notify)(int id, const void *data); // 可选：当前页收到通知时的钩子
} lv_lib_pm_page_t;
```

`id` 的类型是 `int` 而不是某个枚举：`lv_lib_pm` 只依赖 LVGL，不认识业务层的事件类型，具体语义（`id` 取值有哪些、`data` 指向什么）由调用方在 [common/ui_notify.h](common/ui_notify.h) 里约定。四字段就此定型，不再增加——投递给当前页的事件（语言切换、设置项变化……）共用这一个 `on_notify` 钩子，此后新增一种通知只改 `ui_notify.h` 的枚举和 `ui.c` 里的 `on_app_event` switch，不必再给这个被所有页面共享的结构体加字段。

生命周期：`lv_lib_pm_register()` 只存指针，不调用 `build`。跳转时**先调用旧页 `destroy()`，再创建并 build 新 screen**，两者均在动画前完成；旧 screen 与 widget 由 LVGL 在动画后删除。`destroy()` 必须清空页面指针并停止自有 timer/动画，不能修改旧 widget 内容或推迟清理。详见根 README 的同名契约。

跳转 API，按场景选：

| 要做什么 | 用哪个 | 行为 |
|---|---|---|
| tab 之间横向切换、首页↔子页替换 | `lv_lib_pm_goto(name)` | 清空返回栈——因为旧的返回路径不再指向"回家"的路 |
| 按注册顺序循环切换（如左右滑页） | `lv_lib_pm_next()` / `lv_lib_pm_prev()` | 同样清空返回栈 |
| 往下钻取子菜单（设置→网络设置→WiFi详情） | `lv_lib_pm_push(name)` | 把当前页压栈，动画方向固定向左 |
| 子菜单返回上一级 | `lv_lib_pm_pop()` | 弹栈，动画方向固定向右（和 push 相反，视觉上有"退回"的感觉） |
| 判断该不该显示返回按钮 | `lv_lib_pm_can_pop()` | 栈非空才返回 true |

容量上限在 [lv_lib_pm.c](common/lv_lib_pm.c) 顶部：`LV_LIB_PM_MAX_PAGES`（现 24，页面总数上限）、`LV_LIB_PM_MAX_STACK`（现 8，返回栈深度，满了会静默丢弃最旧的一层而不是拒绝跳转）。页面/菜单层级继续变多就上调这两个数。

语言切换后要刷新当前页文字，走 `lv_lib_pm_notify(int id, const void *data)`（`ui.c` 里已经接好，页面自己不用管；页面侧只需在 `on_notify` 里判断 `id == UI_NOTIFY_LANG_CHANGED`）。

### `lv_lib_anim` — 动画（[lv_lib_animation.h](common/lv_lib_animation.h)）

- `lv_lib_anim_fade_to(obj, opa, ms, done_cb, user_data)` — 从当前透明度过渡到目标；完成回调及上下文属于各自动画，不共享全局回调。返回 false 时调用方负责降级。
- `lv_lib_anim_fade_cancel(obj)` — 只取消本库的透明度动画，不触发完成回调、不恢复透明度、不影响位移动画；离页可安全调用。取消后重新 `fade_to` 从当前透明度继续。

三个函数，都是对 `lv_anim` 的薄封装，不需要页面自己写 `lv_anim_t`：

- `lv_lib_anim_fade_in(obj, ms)` — 透明度 0→满，`ms` 毫秒。
- `lv_lib_anim_slide_in(obj, dir, ms)` — 从屏幕边缘滑入到当前对齐位置，`dir` 是 `LV_LIB_ANIM_DIR_{LEFT,RIGHT,TOP,BOTTOM}`。调用前必须已经 `lv_obj_align` 好目标位置，函数内部用 `lv_obj_update_layout` 读出目标坐标再动画过去。
- `lv_lib_anim_startup(obj, done_cb)` — 固定 600ms 淡入，动画结束后调 `done_cb`（可以是 `NULL`）。目前只有 `ui_page_startup` 用它跳到主页，也可以复用给别的"进场动画后自动跳转"场景。

### `lv_i18n` — 多语言（[lv_i18n.h](common/lv_i18n.h)，生成自 [i18n/strings.csv](i18n/strings.csv)）

`lv_i18n.h`/`lv_i18n.c` 不是手写文件——它们由 [i18n/gen_i18n.py](i18n/gen_i18n.py) 在构建时从 [i18n/strings.csv](i18n/strings.csv) 生成（CMake custom command，见 [CMakeLists.txt](CMakeLists.txt)），两个生成文件加了 `.gitignore`，`strings.csv` 才是提交的唯一数据源。运行时形态没变：还是 `[语言][键]` 二维字符串表，调用处用 `_(KEY)` 宏（展开成 `lv_i18n_get(KEY)`），键还是编译期检查的枚举，不是字符串——枚举名/成员由生成脚本从 CSV 的 `key` 列和表头语言列自动派生，删掉/改名一个键，所有调用点编译期就会报错，不会留到运行时才发现。

`strings.csv` 长这样，一行一个键、一列一种语言：

```csv
key,en,zh,ja
SETTINGS,Settings,设置,設定
BACK,Back,返回,戻る
```

新增一条词条：`strings.csv` 加一行，重新构建（或手动跑一次 `python i18n/gen_i18n.py i18n/strings.csv common` 让编辑器立刻认出新枚举），不用碰任何 `.c`/`.h`。

新增一种语言：表头加一列（如 `,ja`），把每一行对应格子填上——生成脚本会校验"每个键在每种已声明语言下都必须有值"，**漏填直接构建失败**，不会像手写表那样漏填一格却只是运行时静默显示空字符串。如果新语言引入了字体子集里没有的字符，生成脚本会在构建日志里打印出这些字符（对应 `lv_font_conv` 要传的 `-r`/`--symbols`），提示重新生成字体（见下面"字体子集"一节）；新语言的字体资产本身（用哪个字重、要不要专属设计）仍然是人的决定，脚本只负责别让你漏掉这一步的信息。

字体这一侧不是按语言选，是按**文字系统（script）**选（见 [fonts/ui_fonts.c](fonts/ui_fonts.c) 的 `ui_font_script_t`）：现在 `en` 归 `UI_FONT_SCRIPT_DEFAULT`（拉丁字母），`zh`/`ja` 共用 `UI_FONT_SCRIPT_CJK`（同一份 Han/假名字体）——多种语言只要写字用的是同一套字形，就可以共享一个 script、不用各自生成字体。加一种新语言时，先判断它该归到已有 script 还是需要新开一个：归已有 script 只需要在 `ui_fonts.c` 的 `s_lang_script` 表里补一行；确实需要新 script（比如以后的韩语、泰语）才需要新增枚举值 + 生成专属字体。RTL（阿拉伯语）、复杂连字整形（印地语天城文）这类语言，字体子集这套机制解决不了，需要另外引入 FreeType/HarfBuzz 之类的运行时整形。

`lv_i18n_set_lang()` 切换语言并广播 `APP_EVT_LANG_CHANGED`（这是 UI 唯一会主动往 `app_bridge` 发的东西，其余都是业务层往 UI 发）；UI 侧收到后统一走 `lv_lib_pm_notify(UI_NOTIFY_LANG_CHANGED, ...)`，不需要页面自己订阅事件。

用户切换语言使用 `ui_language_set()`，不要直接调用上述底层 setter。`common/ui_language.*` 是 UI 枚举与稳定语言码 `en/zh/ja` 的映射；先经 `svc_settings_language_set()` 同步提交 NVS，再切换 i18n 并广播。存储失败保留原语言并记录日志，不假装保存成功。开机 `ui_language_init()` 在页面创建前恢复服务保存的语言，缺失或非法值回退英语。NVS 属于 svc，不把持久化代码写入构建生成文件。新增语言时同步扩展 UI 映射和 svc 稳定码校验表。

这里的“失败保留原语言”指本次运行的缓存/UI；NVS 不是可回滚事务，`set` 后报错可能已写入新值，异常后的重启以实际读回值为准，不能据返回错误承诺 Flash 完全没变。

### `ui_helpers` — 页面组件工厂（[ui_helpers.h](common/ui_helpers.h)）

这几个函数只覆盖"默认样式"这个**常见场景**（统一字体、白色文字、居中标题、160x56按钮），不是必须无条件通过的强制关卡。页面里大多数文字控件走它们能省不少重复代码，但只要某个控件的字体/字号/颜色/布局跟默认值不一样，**不要硬掰工厂函数、也不要给它们加一堆样式参数**，直接跳到下面"样式跟默认值不一样怎么办"。

- `ui_style_screen(screen)` — 统一的深色背景 + 默认字体/文字颜色，每个页面的 `build()` 第一行都应该调用它。
- `ui_title(parent, key)` — 居中标题 label，`key` 是 `lv_i18n_key_t`。
- `ui_i18n_label(parent, key)` — 静态的多语言文本 label（比如"亮度"这种固定短语），效果等价于 `ui_label(parent, lv_i18n_get(key))`，但会额外打标签，让 `ui_retranslate()` 能自动刷新它。**只要文字是纯粹由某个 i18n key 决定的固定短语，就应该用它而不是 `ui_label`**。
- `ui_label(parent, text)` — 普通文本 label，传原始字符串。**专门给"运行时拼出来的动态文本"用**（比如把 i18n 短语和一个变化的数字拼在一起，见 `ui_page_home_panel.c` 的电量 label）——这种混合内容没法被自动刷新，页面必须自己在 `on_notify` 里（判断到 `UI_NOTIFY_LANG_CHANGED` 后）重新拼一次，所以它故意不打标签，避免被 `ui_retranslate()` 覆盖掉。
- `ui_button(parent, key, cb, user)` — 160x56 的按钮，居中文字来自 `key`，点击回调 `cb`。
- `ui_apply_font(label, role)` — 把 `role` 在当前语言对应 script 下的 `{font, line_space}`（见下面 `ui_fonts` 一节）应用到 `label`。工厂函数内部都调它；手写控件想用某个 role 的字体（包括工厂函数没有专用包装的 role）时，直接调它就行，不用重复 `ui_font_get()` 查表这段逻辑。
- `ui_i18n_tag(label, key, role)` — 打标签的原语，`ui_title`/`ui_i18n_label`/`ui_button` 内部都是调它。自己拼的、样式完全自定义的 label 只要调一下这个，就能纳入 `ui_retranslate()` 的自动刷新范围（文字 + 字体一起刷新），不需要为了"要被自动翻译"而委曲求全用工厂函数的默认样式。
- `ui_retranslate(root)` — 递归遍历 `root` 下所有子孙节点，把每个打过标签（不管是工厂函数打的还是手动 `ui_i18n_tag` 打的）的 label 刷新成当前语言的文字 + 对应 role 的字体/行距。**页面的 `on_notify` 收到 `UI_NOTIFY_LANG_CHANGED` 时应该优先调这个**，而不是手动维护一堆 `static lv_obj_t *` 指针 + 一条条 `if (ptr) lv_label_set_text(...)`——后者随着页面标签变多会线性膨胀，还容易在新增控件时忘记同步（编译不报错，运行时那个控件就是切不了语言）。调用方式固定是 `ui_retranslate(lv_screen_active())`（`lv_screen_active()` 拿到的就是当前正在显示的这个页面的 screen，因为 `on_notify` 只会在这个页面是当前页时被触发）。参考 `pages/system/ui_page_charge.c` 的生命周期处理。

新增页面通用样式（按钮尺寸、背景色）要改，改这几个函数就行，不要在各页面里各自为政——但这仅限于"默认值本身要调整"，不是要求所有控件都必须套这个默认值。

#### 样式跟默认值不一样怎么办（字体/字号/颜色因控件而异）

一个页面里经常会同时出现好几种字体/字号（比如标题 `36`、正文 `24`、caption `18`、一个大号数字表盘 `60`），工厂函数不可能覆盖所有组合，也不该为此堆参数把 `ui_title(parent, key, font, color, ...)` 越加越长。按需要的差异程度选一种：

1. **只是这一个控件的字体/颜色不一样，布局逻辑（居中、按钮尺寸）还想复用**：正常调用工厂函数，拿到返回的 `lv_obj_t *` 后自己再调一次 `ui_apply_font`/`lv_obj_set_style_text_color`。工厂函数设的默认样式和你后设的样式都是"局部样式"，后设的必定覆盖先设的，两者不冲突，标签也不会丢。
   ```c
   lv_obj_t *title = ui_title(screen, LV_I18N_APP_TITLE);
   ui_apply_font(title, UI_FONT_ROLE_CAPTION);   // 覆盖默认的 TITLE 角色，改用更小的 caption 字号
   ```
2. **整个控件的创建/布局都是定制的**（比如一个大号数字表盘、一段贴图、SquareLine 那种"这屏幕就是长这样"的自由布局）：不要往工厂函数里塞，直接用 `lv_label_create`/`lv_obj_set_style_*` 手写，跟 [PowerPico](https://github.com/No-Chicken/Power-Pico) 那种 SquareLine 导出代码的写法一样直接。如果这段文字是要跟着语言走的固定短语，创建完之后调一次 `ui_i18n_tag(label, key, role)`，`ui_retranslate()` 照样能刷新它（文字和字体都会跟着语言/role 走）——手写不等于放弃自动翻译。

**什么时候该完全抛开 `ui_helpers` 直接手写整屏（像 SquareLine 导出代码那样）**：视觉上足够特殊、跟"标准列表/表单页"差异很大的页面（欢迎页动画、图片画廊、大号表盘）可以整屏手写，这完全正常，不用勉强套工厂函数。但不建议把这变成**所有**页面的默认写法——SquareLine 导出代码之所以每个控件都平铺直叙、没有共用函数，是因为工具本身不知道哪些属性是"约定俗成的默认值"、哪些是"这一屏故意不同"，只能对每个控件都原样吐出全部属性；这是代码生成工具的产物特点，不是手写代码应该模仿的最佳实践。手写代码里，"深色背景""默认字体颜色""i18n 自动刷新""页面生命周期"这些确实是所有页面都要重复用到的东西，抽出来能省掉真实存在的重复劳动（尤其是 i18n 刷新——如果每屏都手写，退回到本文档最上面提到的"`on_notify` 随标签数量线性膨胀"那个问题）。取舍标准很简单：**样式/布局有分歧就手写那一个控件，i18n 刷新和整体主题这类真正到处一样的东西继续用共享机制**，两者不冲突，可以在同一个页面里混着用。

### `ui_fonts` — 字体角色 × 文字系统（[ui_fonts.h](fonts/ui_fonts.h) / [ui_fonts.c](fonts/ui_fonts.c)）

字体选择是 role（语义角色，如 `UI_FONT_ROLE_TITLE`/`UI_FONT_ROLE_BODY`）× script（文字系统，如 `UI_FONT_SCRIPT_DEFAULT`/`UI_FONT_SCRIPT_CJK`）两维的表，`ui_font_get(role)` 内部按当前语言查出对应 script 再取 `{font, line_space}`；`ui_apply_font()`/工厂函数/`ui_retranslate()` 都是通过它拿字体，不直接引用具体字体文件。script 分组和字体子集生成细节见根 README「字体子集与 Flash 占用」一节，不在这里重复。

新增一个视觉角色（新字号/新用途）：`ui_fonts.h` 的 `ui_font_role_t` 加枚举值，`ui_fonts.c` 的 `s_fonts` 表给每个 script 都填一行，页面里 `ui_apply_font(obj, 新role)`。忘记给某个 script 填行的后果：那个 script 下用这个 role 的控件字体是 `{0}`（`NULL` 字体指针），编译期不会报错，运行时 LVGL 直接崩或不渲染文字，容易漏。

## 与外部（业务层）通信

UI 层只能通过 `app_bridge` 组件和 `app`/业务任务打交道，**永远不允许 `#include` 任何 `app`/`task_*` 的头文件**，也不允许反过来被 `app` include（`ui` 和 `app` 是兄弟组件，互不知道对方存在，只共同认识 `app_bridge`）。

三条通道，选哪条看数据语义：

- **每个中间值都要送到（队列）**：业务侧 `app_ui_post(&msg)`，UI 侧在 `ui.c` 的 `lv_timer`（`ui_poll_timer`，每 50 ms）里 `app_ui_receive()` 抽干队列，回调**跑在 LVGL 任务里**，直接改 widget 不用加锁。**目前没有生产者**，`ui_poll_timer` 现在只读快照、不抽队列——电量原先走这条，按「漏掉中间值算不算出错」的判据移去了快照。适用的是传输进度条这类数据（跳过中间值会让进度条卡顿倒退）。新增这类数据时把 `app_ui_msg_t` 的占位成员换成 tagged union，方案见根 README 的 TODO。
- **只要最新一个（快照）**：连续变化的数据（IMU 姿态、电量）。业务侧 `app_snapshot_*_publish()` 覆盖写，页面在自己的 `lv_timer` 里 `app_snapshot_*_get()` 取当前值——**由消费者决定什么时候读**，这是它和队列的根本区别。函数名带 `snapshot` 是刻意的：让调用处一眼区别于 `svc_*`（那是请服务层做事，可能落到硬件）。重力控制小球这类场景走这条：游戏只关心「画这一帧时板子朝哪」，漏掉的样本没有意义，而 62 Hz 的生产者塞进 16 格队列必然溢出——更糟的是消费者会变成在追赶积压，延迟随时间累积。首次采样落地前返回 `ESP_ERR_NOT_FOUND`，这是正常状态，页面应该当「还没数据」处理而不是报错（电量还有个 -1，表示没装电池只插 USB，也是合法状态）。注意这条通道**不违反**下面硬性限制第 1 条：读的是内存里的一个结构体加一把只持有拷贝时长的锁，不是去 poll `svc` 发 I2C，所以每帧调是免费的。也**不构成** `ui → app` 依赖：`app_snapshot_*` 属于 `app_bridge`（`ui` 和 `app` 都依赖它的那个叶子组件），依赖边是 `ui → app_bridge ← app`，详见根 [../../README.md](../../README.md)「通道 3」。
- **按需读一次完整状态（svc get）**：没有任务在持续读、页面进来时才需要的数据。`svc_power_battery_get()` 是例子：返回电压 mV、充电阶段这些快照里没有的字段。它每次都真走 I2C，所以**只能在页面 `build()` 或 `on_notify` 里调，不能每帧调**。和快照的判据差别就一句：**已经有任务在持续读它了吗？** 有 → 快照，没有 → svc get。
- **离散广播（事件）**：业务侧 `app_event_post(id, data, size)`，UI 侧 `app_event_handler_register()` 注册的 handler **跑在 esp_event loop 任务**，不是 LVGL 任务——handler 里只要碰 LVGL API，**必须**先 `bsp_display_lock(0xFFFFFFFF)`，用完 `bsp_display_unlock()`，参考 `ui.c` 里 `on_app_event` 的写法。新增一种广播事件：在 `app_bridge.h` 的 `app_event_id_t` 加一个 id，在 `common/ui_notify.h` 的 `ui_notify_id_t` 加对应的通知 id，在 `ui.c` 的 `on_app_event` switch 里把两者接上，在 `ui_init()` 里 `app_event_handler_register()`（如果还没注册）。用户键短按/双击/长按、电源键短按、摇一摇走的是这条。

充电状态广播只在显示锁下复制 payload，由 `ui_poll_timer` 在 LVGL 任务消费、更新控件和切换页面，避免在小栈的事件任务上构建 Home。切屏期间保留最新待处理状态，动画结束后处理，不能因正在加载 screen 就丢弃拔线事件。

短按、双击、长按 KEY 也在显示锁下通过 `lv_async_call` 投递枚举值，由 LVGL 任务执行 `ui_input_key()`；不保留事件 payload 或页面指针。显示锁保证线程安全，但不能扩大 `sys_evt` 的栈，直接在事件回调中返回应用大厅曾触发栈溢出。切屏时收到的 KEY 仍忽略；其它普通通知继续持锁同步分发。

UI 层自己往外发的东西只有一个：`lv_i18n_set_lang()` 内部调用 `app_event_post(APP_EVT_LANG_CHANGED, ...)`。除此之外 UI 是纯被动的——只消费业务层发来的数据/事件，不主动触发业务逻辑（按钮点击如果需要触发业务动作，也应该走 `app_event_post`，不要指望 UI 直接调用业务函数）。

## UI 层的硬性限制

1. **不知道芯片/引脚/板子信息**。UI 允许使用的 BSP 接口只有 `bsp_display_lock()` / `bsp_display_unlock()`；一切硬件设置类调用走 `svc`（如亮度调节，见 `svc_settings_brightness_set()`），不能 include `boards/*/board.h`，不能出现具体引脚号或芯片型号判断。反过来，**会自己变的硬件数据（电量、姿态、按键）不许由 UI 去 poll `svc` 拿**——那等于把 I2C 读搬进 LVGL 任务，撞上下面第 5 条；这类数据一律由业务层通过 `app_bridge` 的三条通道之一交过来（快照那条是页面主动 `app_snapshot_*_get()` 读的，但读的是内存里的结构体、不发 I2C，所以不违反这一条）。完整的分层边界规则见根 [../../README.md](../../README.md) 的「边界」一节。
2. **不直接调用业务层代码**，只通过 `app_bridge` 通信（见上）。
3. **LVGL 不是线程安全的**：只有 `ui.c` 的 `ui_poll_timer` 回调和 `ui_init()` 本身（在 `bsp_display_lock` 保护下调用，见 `main.c`）能默认假设自己在 LVGL 任务里；任何从 esp_event handler 或别的任务碰 LVGL 的代码都必须显式 `bsp_display_lock`。
4. **页面之间不共享可变状态**。页面内的 `static` 变量只在该页面当前显示期间有效，`destroy()` 钩子必须清空指向已销毁 widget 的指针；不要用页面级 `static` 存"应该属于业务层"的数据（比如设置项的值），那种数据的持久化应该在 `app` 层做（NVS 等），UI 只负责显示当前值。
5. **`build()` 里不做耗时操作**。页面切换动画期间 `build()` 是同步跑在 LVGL 任务里的，塞文件 IO、网络请求等阻塞操作会卡住整个界面刷新；耗时操作应该放业务任务里做，做完通过 `app_bridge` 通知 UI 再来更新界面。
6. **注册表和返回栈都是定长的**（`LV_LIB_PM_MAX_PAGES=24`、`LV_LIB_PM_MAX_STACK=8`），页面/菜单层级规划超过这个量级时记得先调大常量，不要指望它们会自动扩容（不会，是静态数组）。

## 新增一个页面（速查）

以下步骤仅适用于全局 screen；菜单内部子页应实现 `ui_menu_view_t` 并由 Host 导航。

1. `pages/<group>/` 下新建 `ui_page_foo.c/.h`，`.h` 里只 `extern const lv_lib_pm_page_t ui_page_foo;`（+ 需要的话，页面自己的 setter 声明）。
2. `.c` 里实现 `build`（必须）、按需 `destroy`/`on_notify`，`build()` 第一行调 `ui_style_screen(screen)`，其余用 `ui_helpers` 工厂函数拼界面。纯静态文本一律用 `ui_title`/`ui_i18n_label`/`ui_button`（会自动打标签），`on_notify` 收到 `UI_NOTIFY_LANG_CHANGED` 时直接写 `ui_retranslate(lv_screen_active());` 一行即可；只有运行时动态拼字符串的 label（用了 `ui_label`）才需要在 `on_notify` 里手动补一行刷新逻辑，此时也不再需要为其它静态 label 保留 `static` 指针（无自有状态时可以省略 `destroy`）。
3. 定义 `const lv_lib_pm_page_t ui_page_foo = { .name = "foo", .build = build, .destroy = destroy, .on_notify = on_notify };`（没有的钩子填 `NULL`）。`on_notify` 里先判断 `id`，再决定要不要动作，参考 `pages/home/ui_page_home.c`（`on_notify` 里判断 `id != UI_NOTIFY_LANG_CHANGED` 就直接返回）和 `pages/system/ui_page_charge.c` 的实际写法：
   ```c
   static void on_notify(int id, const void *data)
   {
       (void)data;
       if (id != UI_NOTIFY_LANG_CHANGED) {
           return;
       }
       ui_retranslate(lv_screen_active());
   }
   ```
4. [ui.c](ui.c) 的 `ui_init()` 里 `lv_lib_pm_register(&ui_page_foo);`。
5. [CMakeLists.txt](CMakeLists.txt) 的 `SRCS` 加 `"pages/<group>/ui_page_foo.c"`。
6. 别的页面用 `lv_lib_pm_goto("foo")`（横向）或 `lv_lib_pm_push("foo")`（钻取子菜单，对应加个"返回"按钮调 `lv_lib_pm_pop()`）跳过来。

## 共用弹窗与图标（2026-10-02）

`common/ui_modal.h` 提供主页素材删除面板沿用的黑色192透明度全屏遮罩。`ui_modal_overlay_create`用于自定义内容，`ui_modal_buttons_create`提供等宽140×56、间距16的操作行，`ui_modal_confirm_create`组合标题、应用名、说明与确认/取消。主页素材选择删除和手机操作确认使用这些工厂。应用大厅删除与恢复出厂设置共用 `ui_modal_settings_confirm_create`：实色背景、60px 警告图标、标题与说明，140×58 的左右按钮；仅应用删除显示应用名。业务回调、忙碌状态、token、关闭时机仍由调用页面负责；模板不直接调用服务。动态说明改变时同步更新i18n tag，避免切换语言后恢复成初始说明。

图标由产品设计方统一在Figma设计，经iconfont/TTF导出C字体。新增图标需求先反馈设计方，不擅自用手绘、emoji或其他图标库替代。应用添加使用其提供的U+E61F、`ui_font_iconfont60`，导入时仅调整LVGL include路径；码点名称位于`fonts/ui_icons.h`。

大厅封面用可点击容器承接事件、内部`lv_image`显示像素；支持SDK提交210×210、≤64KiB单帧PNG，打包时生成210/150RGB565，两者均受包签名保护。原始PNG和商店宣传素材仍可由开发者上传商店；设备不在每次滑动中解析PNG。

交互设置位于 `ui_menu_settings.c`：操作列表和动作选择共用现有列表/左右返回/下拉 Home。设置图标使用 U+E621，映射值由 `svc_settings_action_get/set` 持有，UI 不维护第二份设置。`ui_page_home.c` 将三种主页输入分发到已有动作，锁屏状态优先走固定长按解锁。
