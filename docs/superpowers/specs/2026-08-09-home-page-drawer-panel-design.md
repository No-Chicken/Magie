# 主页 + 下拉设置栏移植设计

日期：2026-08-09
状态：已批准，待实施

## 目标

把 SquareLine 导出的原型（`C:\projects\SquareLine_Projects\Ebadge\export`）移植到 `esp32/components/ui` 现有框架里，并升级 LVGL 到 9.5 以启用背景模糊（frosted glass）。

移植不是照搬导出代码：命名要重写（导出的 `ui_Button1`/`ui_Label3` 之类无法阅读），图标要用 `define` 命名（导出代码里是裸 UTF-8 字节，后来人看到的是乱码），文件要按仓库既有的 `common/` + `pages/` 结构拆分。

交付分两个阶段，每个阶段结束后由人上板测试并自行 commit：

- **阶段一**：只升级 LVGL 9.4 → 9.5，保证现有工程照常编译运行。
- **阶段二**：移植主页与下拉栏。

## 原型现状（重要）

导出代码里**没有下拉交互**。`ui_HomePage.c` 把 `Panel1` + 两个按钮 + 两个滑块 + 电量 + 底部小白条全部居中堆在 `Container1` 里同时显示；下拉手势、动画、模糊三者都未实现。因此这部分属于设计，不属于移植。

主页本身只有壁纸。电量显示位于面板内（与效果图一致）。

## 控件语义与重命名

| 导出名 | 新名 | 含义 |
|---|---|---|
| `Container1` | sheet content | 下拉栏内容容器 |
| `Panel1` | `glass` | 半透明磨砂背板 |
| `Button1` | `btn_bluetooth` | 蓝牙开关 |
| `Button2` | `btn_power` | 关机 |
| `Slider1` | `slider_brightness` | 亮度 |
| `Slider2` | `slider_volume` | 音量 |
| `Label5` / `Label6` | `icon_charge` / `label_battery` | 充电图标 / 电量百分比 |
| `Button3` | `handle` | 底部装饰小白条（导出已移除 CLICKABLE） |

按钮保持**纯图标、不加文字**（与导出一致，不新增 i18n 词条）。

## LVGL 升级到 9.5

`esp32/main/idf_component.yml` 的 `"9.4.*"` → `"9.5.*"`。注册表已有 `lvgl/lvgl 9.5.0`；`esp_lvgl_adapter` 声明 `>=8,<10`，无冲突。

已逐个核对仓库用到的 API。唯一需注意的是 `common/lv_lib_pm.c:120` 的 `lv_scr_load_anim_t` / `LV_SCR_LOAD_ANIM_MOVE_LEFT`，它们在 9.5 仍由 `lv_api_map_v8.h` / `lv_api_map_v9_2.h` 提供兼容宏，无需改动。

模糊没有 Kconfig 开关，无条件编入；`blur_radius == 0` 时 `lv_draw_blur()` 入口直接返回，关闭时零开销。

模糊 API：`lv_obj_set_style_blur_backdrop()` / `lv_obj_set_style_blur_radius()` / `lv_obj_set_style_blur_quality()`。

## 显示模式改动（本设计唯一有硬性代价的部分）

LVGL 的模糊**就地读取当前绘制缓冲**，并裁剪到 `clip_area`（`src/draw/sw/lv_draw_sw_blur.c:64-68`）。当前板子是 PARTIAL 模式、466×50 条带（`bsp_eebadge.c:265`），466 高的面板会在每 50px 边界采样到被截断的邻域，产生接缝。

FULL 模式下 `layer->buf_area` 是整屏（`src/core/lv_refr.c:874`），这是模糊需要的。

改法：`tear_avoid_mode` 由 `NONE` 改为 `DOUBLE_FULL`。`render_mode` 不能直接设定，由 `display_manager_pick_render_mode()` 从 `tear_avoid_mode` 推导。

代价：

- **PSRAM**：两个全屏缓冲 434KB × 2 = 868KB（8MB PSRAM 充裕）。
- **帧成本**：FULL 模式每帧整屏重绘并整屏刷出。434KB 经 40MHz 四线 QSPI（约 20MB/s）约 **22ms/帧**，即便只动了一个滑块。上限约 45fps，且**全局生效**（含 settings 页），不只主页。这是模糊无接缝的必要代价。

**排除 `DOUBLE_DIRECT`**：DIRECT 的 `buf_area` 同样是整屏，但只重绘失效区、缓冲保留上一帧，模糊会在已模糊的像素上反复叠加，越拖越糊。FULL 每帧从头绘制，壁纸画一次、模糊一次，正确。

**无 PSRAM 分支**保持 PARTIAL 并关闭模糊（面板退化为纯半透明黑，视觉可接受）。沿用现有 `#if CONFIG_SPIRAM` 分支，不新增编译开关。

`rounder_event_cb` 在 FULL 模式下不再被调用（`lv_refr.c:314` 在派发 `INVALIDATE_AREA` 前已返回），466 为偶数本就满足对齐要求；该回调保留不动，无 PSRAM 的 PARTIAL 路径仍需要它。

## 文件划分

```
components/ui/
├── common/lv_lib_sheet.{c,h}      新增 — 通用下拉抽屉（跟手拖动 + 松手吸附）
├── fonts/font_icon_32.c           新增 — 重命名自 ui_font_iconfont32
├── fonts/font_icon_28.c           新增 — 重命名自 ui_font_iconfont28
├── fonts/ui_icons.h               新增 — 图标字体声明 + 码点 define
├── images/img_wallpaper_{1,2,3}.c 新增 — 三张壁纸，RGB565 无 alpha
├── pages/ui_page_home.{c,h}       新增 — 壁纸轮播 + 装配抽屉
├── pages/ui_page_home_panel.{c,h} 新增 — 面板内容与回调
└── pages/ui_page_main.{c,h}       删除 — 被 home 取代
```

依赖方向单向：`ui_page_home` → `lv_lib_sheet`（抽屉机制）+ `ui_page_home_panel`（面板内容）。`lv_lib_sheet` 只依赖 LVGL，不知道面板里装了什么，符合 README 的 `pages → common` 单向依赖约定与 `lv_lib_*` 前缀约定。

## 图标 define

从 `.fcfg` 解出五个码点，按 LVGL 自身 `lv_symbol_def.h` 的写法用十六进制字节加注释：

```c
/* fonts/ui_icons.h */
LV_FONT_DECLARE(font_icon_32);
LV_FONT_DECLARE(font_icon_28);

#define UI_ICON_BLUETOOTH   "\xEE\x98\x83"  /* U+E603 */
#define UI_ICON_BRIGHTNESS  "\xEE\x98\x84"  /* U+E604 */
#define UI_ICON_CHARGE      "\xEE\x98\x85"  /* U+E605 */
#define UI_ICON_POWER       "\xEE\x98\x86"  /* U+E606 */
#define UI_ICON_VOLUME      "\xEE\x98\x87"  /* U+E607 */
```

图标字体**不**进 `ui_fonts.c` 的 role×script 表——那张表的意义是"同一角色在不同文字系统下换字体"，而图标不随语言变化，塞进去会给每个 script 填同一份字体，是假的维度。

`font_icon_32` 覆盖全部五个码点，`font_icon_28` 只有充电图标（沿用导出的字体子集，不重新生成）。

## 抽屉接口

```c
lv_obj_t *lv_lib_sheet_create(lv_obj_t *parent, int32_t height);
lv_obj_t *lv_lib_sheet_get_content(lv_obj_t *sheet);
void      lv_lib_sheet_set_open(lv_obj_t *sheet, bool open, bool anim);
bool      lv_lib_sheet_is_open(lv_obj_t *sheet);
bool      lv_lib_sheet_is_dragging(lv_obj_t *sheet);
void      lv_lib_sheet_set_state_cb(lv_obj_t *sheet, lv_lib_sheet_state_cb_t cb);
```

`state_cb` 报三种状态：`DRAGGING` / `SETTLED_OPEN` / `SETTLED_CLOSED`。

## 交互

**下拉**：跟手拖动 + 松手吸附。主页向下拖，面板跟随手指；松手时超过半程展开、否则弹回。面板打开时向上拖关闭。

**模糊时机**：拖动过程中不模糊，静止后才模糊。面板用 `state_cb` 实现——`SETTLED_OPEN` 时设 `blur_radius = 18`，其余状态设 0。抽屉本身完全不知道模糊的存在。

**壁纸切换**：手势触发固定 250ms 平移动画（非跟手）。两个 `lv_image` 对象 A/B 轮换：收到左/右手势后把 B 的 src 设为下一张、置于屏幕外 ±466，对 A/B 的 x 同时跑动画，结束后交换角色。索引 0→1→2→0 循环，存于 `ui_page_home.c` 的 `static int`，不持久化（页面每次显示都是全新 build，从 settings 页返回会回到第一张）。

**手势冲突与轴锁定**：抽屉需垂直跟手，壁纸需水平切换，同处一屏。`lv_lib_sheet` 在 `LV_EVENT_PRESSED` 记起点，`LV_EVENT_PRESSING` 中位移超过 10px 阈值后，将本次手势锁定到位移较大的轴，另一轴至抬手前一律忽略。斜向拖动落到唯一确定的行为。

垂直锁定时抽屉跟手；水平锁定时抽屉不介入，交由 LVGL 内置的 `LV_EVENT_GESTURE` + `lv_indev_get_gesture_dir()` 处理（已选固定动画，无需跟手）。页面的 gesture 回调先查 `lv_lib_sheet_is_dragging()`，正在垂直拖动则直接返回，避免 LVGL 在垂直拖动途中报出一个水平方向。

**面板打开时水平手势整体忽略**，只保留向上关闭，使模糊背景无需在滑动中重算。

## 后端接线（UI 层为主，硬件留桩）

- **亮度** — 复用现有 `svc_settings_brightness_set/get`。
- **音量** — `svc_settings` 新增 `svc_settings_volume_set/get`，与亮度对称（RAM 缓存 + 防抖写 NVS），不碰硬件，等 ES8311 驱动就位再接。
- **电量** — 走 `app_events` 数据队列（高频通道）。`app_ui_msg_t.counter` 改名 `battery_percent`，`task_demo` 产生缓慢变化的假电量，`ui.c` 转发给 `ui_page_home_panel_set_battery()`。队列通道因此不会变成死代码：管路是真的，仅数据源是桩。
- **蓝牙** — 仅视觉：按钮加 `LV_OBJ_FLAG_CHECKABLE`，状态存于 widget 自身的 `LV_STATE_CHECKED`，不持久化。接入 BLE 后改为查询 svc。
- **关机** — `components/svc` 新增 `svc_power_off()`，内部先用 `esp_deep_sleep_start()`，注释标明后续换成 AXP2101 真关机。UI 不得直接调用 `esp_sleep_*`（README 硬性限制第 1 条：硬件设置类调用一律走 svc）。

## 壁纸资源

三张壁纸均转为 RGB565（无 alpha）编入固件，各 434KB，合计 1.30MB；现有固件 1.34MB，app 分区 8MB，余量充裕。

`demopic2`/`demopic3` 导出时已是 `LV_COLOR_FORMAT_NATIVE`（RGB565，434KB），直接重命名使用。仅 `demopic1` 是 `NATIVE_WITH_ALPHA`（651KB），需剥离 A8 平面。

`esp32/tools/` 下新增小脚本：截取前 466×466×2 字节、将 `header.cf` 改为 `LV_COLOR_FORMAT_NATIVE`，并断言结果字节数正好等于 434312（= 466×466×2；含 alpha 的原文件是 651468 = 466×466×3）。

脚本必须**校验 alpha 平面全为 `0xFF`** 再剥离，而不是假定如此——抽查过尾部是 `0xFF`，但未逐字节确认整个平面。若存在非 `0xFF` 字节则报错退出，由人决定如何处理（壁纸铺满全屏，本不该有透明像素；真出现说明导出设置有问题）。

## 顺带清理

- `ui_page_startup` 的跳转目标 `"main"` → `"home"`。
- `strings.csv` 删除仅 demo 页使用的 `COUNTER` 键。
- `ui_page_settings` 保留并继续注册；本次交付后主页无入口进入它，语言切换入口留待后续设计。

## 验证

仓库是 ESP-IDF 嵌入式工程，无单元测试框架，本次也不引入——UI 布局与手势手感无法靠单元测试验证。

验证方式：

1. `idf.py build` 零警告通过。
2. 上板逐项目视检查：三张壁纸左右循环切换、下拉跟手、松手吸附、静止后磨砂玻璃生效、亮度滑块实时跟手、音量滑块可推动且重启后保留、蓝牙按钮选中态切换、关机进入深睡、电量数字随假数据变化。
3. 现有 `bsp_selftest` 自检照常通过。

阶段一的验证独立且更简单：`idf.py build` 通过 + 上板确认现有三个页面（startup / main / settings）行为与升级前一致。
