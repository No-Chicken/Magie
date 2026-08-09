# 主页 + 下拉 Panel 移植实施计划

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 把 SquareLine 导出的主页 + 下拉设置栏移植到 `esp32/components/ui`，含壁纸左右轮播、跟手下拉抽屉、磨砂玻璃背景模糊。

**Architecture:** 三层拆分——`common/lv_lib_sheet` 提供与内容无关的通用抽屉机制（跟手拖动 + 松手吸附 + 轴锁定）；`pages/ui_page_home` 负责壁纸轮播并装配抽屉；`pages/ui_page_home_panel` 负责面板内控件与回调。硬件侧亮度复用既有 `svc_settings`，音量/关机新增 svc 接口，电量走 `app_events` 数据队列。

**Tech Stack:** LVGL 9.5.0，ESP-IDF v6.0.2，ESP32-S3（8MB PSRAM），RGB565 图片编入固件，背景模糊依赖 `DOUBLE_FULL` 渲染模式。

**Design doc:** [2026-08-09-home-page-drawer-panel-design.md](../specs/2026-08-09-home-page-drawer-panel-design.md)

## Global Constraints

- LVGL 9.5.0（阶段一已升级完成并测试通过）
- UI 层**不得** include `boards/*/board.h`、`app`/`task_*` 头文件，不得出现引脚号或芯片型号判断（README 硬性限制 #1）
- UI 层允许的 BSP 接口只有 `bsp_display_lock()` / `bsp_display_unlock()`；一切硬件设置类调用走 `svc`（README 硬性限制 #1）
- UI 层不直接调用业务层代码，只通过 `app_events` 通信（README 硬性限制 #2）
- 命名前缀：`common/` 里的可复用库用 `lv_lib_*`，页面用 `ui_page_*`，`ui_helpers` 工厂函数用 `ui_*`
- 依赖方向只能是 `pages → common`，`common/` 不得 include `pages/` 下任何东西
- 页面 `destroy()` 必须把指向已销毁 widget 的 `static` 指针清成 `NULL`
- 无单元测试框架，本计划不引入。验证 = `idf.py build` 零警告 + 上板目视检查
- 构建命令固定为 `cmd //c "$(cygpath -w /tmp/idfbuild.bat)" build`（该机器 `export.sh` 布局不兼容，`idf.py` 亦拒绝在 Git Bash 下运行）
- 文件引用用 markdown 链接格式，不用反引号
- 图标码点：`U+E603` 蓝牙 / `U+E604` 亮度 / `U+E605` 充电 / `U+E606` 关机 / `U+E607` 音量

**构建脚本**（若 `/tmp/idfbuild.bat` 不存在则先重建）：

```batch
@echo off
set MSYSTEM=
set MSYSCON=
set ESP_IDF_VERSION=6.0
set IDF_PATH=C:\esp\v6.0.2\esp-idf
set IDF_TOOLS_PATH=C:\Espressif\tools
set IDF_PYTHON_ENV_PATH=C:\Espressif\tools\python\v6.0.2\venv
set ESP_ROM_ELF_DIR=C:\Espressif\tools\esp-rom-elfs\20241011\
set PATH=C:\Espressif\tools\python\v6.0.2\venv\Scripts;C:\Espressif\tools\xtensa-esp-elf\esp-15.2.0_20251204\xtensa-esp-elf\bin;C:\Espressif\tools\cmake\4.0.3\bin;C:\Espressif\tools\ninja\1.12.1;C:\Espressif\tools\ccache\4.12.1\ccache-4.12.1-windows-x86_64;C:\Espressif\tools\idf-exe\1.0.3;%IDF_PATH%\tools;C:\Windows\system32;C:\Windows
cd /d C:\projects\Git_Projects\EEBadge\esp32
python %IDF_PATH%\tools\idf.py %*
```

---

### Task 1: 壁纸资源

**Files:**
- Create: `esp32/tools/convert_wallpaper.py`
- Create: `esp32/components/ui/images/img_wallpaper_{1,2,3}.c`（脚本生成）
- Create: `esp32/components/ui/images/ui_images.h`
- Modify: `esp32/components/ui/CMakeLists.txt`

**Interfaces:**
- Produces: `LV_IMAGE_DECLARE(img_wallpaper_1)`、`_2`、`_3`，各 466×466 RGB565、data_size 434312

- [ ] **Step 1: 写转换脚本**

创建 `esp32/tools/convert_wallpaper.py`：

```python
#!/usr/bin/env python3
"""把 SquareLine 导出的壁纸转成无 alpha 的 RGB565 C 数组。

demopic2/3 导出时已是 RGB565（434312 字节），原样搬运；
demopic1 是 RGB565A8（651468 = 434312 + 217156），剥掉 A8 平面。
剥离前校验 alpha 全为 0xFF，否则报错退出（不静默丢弃可见像素）。
"""
import re
import sys
from pathlib import Path

SRC_DIR = Path("C:/projects/SquareLine_Projects/Ebadge/export/images")
DST_DIR = Path(__file__).resolve().parent.parent / "components/ui/images"
W = H = 466
RGB565_SIZE = W * H * 2        # 434312
RGB565A8_SIZE = W * H * 3      # 651468


def parse_data(text):
    m = re.search(r"_data\[\]\s*=\s*\{(.*?)\};", text, re.S)
    if not m:
        raise ValueError("找不到 _data[] 数组")
    return [int(b, 16) for b in re.findall(r"0x[0-9A-Fa-f]{2}", m.group(1))]


def to_rgb565(name, data):
    if len(data) == RGB565_SIZE:
        print(f"{name}: 已是 RGB565，{len(data)} 字节")
        return data
    if len(data) != RGB565A8_SIZE:
        raise ValueError(f"{name}: 字节数 {len(data)} 既不是 {RGB565_SIZE} 也不是 {RGB565A8_SIZE}")
    rgb, alpha = data[:RGB565_SIZE], data[RGB565_SIZE:]
    bad = [(i, a) for i, a in enumerate(alpha) if a != 0xFF]
    if bad:
        raise ValueError(
            f"{name}: alpha 平面有 {len(bad)} 个非 0xFF 字节"
            f"（首个 alpha[{bad[0][0]}]={bad[0][1]:#04x}）。"
            "剥离会丢失可见的透明像素，请检查导出设置。"
        )
    print(f"{name}: 剥掉 {len(alpha)} 字节全不透明 alpha")
    return rgb


def emit(n, data):
    lines = [
        f"/* 壁纸 {n} —— 由 tools/convert_wallpaper.py 从 SquareLine 导出转换而来，请勿手改。",
        f"   466x466 RGB565（无 alpha），{len(data)} 字节。 */",
        '#include "lvgl.h"',
        "",
        "#ifndef LV_ATTRIBUTE_MEM_ALIGN",
        "#define LV_ATTRIBUTE_MEM_ALIGN",
        "#endif",
        "",
        f"static const LV_ATTRIBUTE_LARGE_CONST LV_ATTRIBUTE_MEM_ALIGN uint8_t img_wallpaper_{n}_data[] = {{",
    ]
    for i in range(0, len(data), 16):
        lines.append("    " + ", ".join(f"0x{b:02x}" for b in data[i:i + 16]) + ",")
    lines += [
        "};",
        "",
        f"const lv_image_dsc_t img_wallpaper_{n} = {{",
        "    .header = {",
        "        .magic  = LV_IMAGE_HEADER_MAGIC,",
        "        .cf     = LV_COLOR_FORMAT_RGB565,",
        f"        .w      = {W},",
        f"        .h      = {H},",
        f"        .stride = {W * 2},",
        "    },",
        f"    .data_size = {len(data)},",
        f"    .data      = img_wallpaper_{n}_data,",
        "};",
        "",
    ]
    out = DST_DIR / f"img_wallpaper_{n}.c"
    out.write_text("\n".join(lines), encoding="utf-8")
    print(f"  -> {out} ({len(data)} 字节)")


def main():
    DST_DIR.mkdir(parents=True, exist_ok=True)
    for n in (1, 2, 3):
        src = SRC_DIR / f"ui_img_demopic{n}_png.c"
        if not src.is_file():
            sys.exit(f"缺少输入文件：{src}")
        data = to_rgb565(src.name, parse_data(src.read_text(encoding="utf-8", errors="replace")))
        assert len(data) == RGB565_SIZE, f"输出应为 {RGB565_SIZE} 字节，实际 {len(data)}"
        emit(n, data)
    print("三张壁纸全部转换完成。")


if __name__ == "__main__":
    main()
```

- [ ] **Step 2: 跑脚本**

```bash
cd c:/projects/Git_Projects/EEBadge/esp32 && python tools/convert_wallpaper.py
```

预期输出（三个文件各 434312 字节）：

```
ui_img_demopic1_png.c: 剥掉 217156 字节全不透明 alpha
  -> .../img_wallpaper_1.c (434312 字节)
ui_img_demopic2_png.c: 已是 RGB565，434312 字节
  -> .../img_wallpaper_2.c (434312 字节)
ui_img_demopic3_png.c: 已是 RGB565，434312 字节
  -> .../img_wallpaper_3.c (434312 字节)
三张壁纸全部转换完成。
```

若 demopic1 报「alpha 平面有 N 个非 0xFF 字节」，**停下来问人**，不要改脚本绕过校验。

- [ ] **Step 3: 写图片声明头**

创建 `esp32/components/ui/images/ui_images.h`：

```c
/*
 * ui_images —— 编入固件的图片资源声明。
 *
 * 这些 .c 文件由 tools/convert_wallpaper.py 生成，不要手改；换壁纸就换
 * SquareLine 里的源图、重新导出、重跑脚本。
 */
#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

LV_IMAGE_DECLARE(img_wallpaper_1);
LV_IMAGE_DECLARE(img_wallpaper_2);
LV_IMAGE_DECLARE(img_wallpaper_3);

#ifdef __cplusplus
}
#endif
```

- [ ] **Step 4: 加进构建**

编辑 `esp32/components/ui/CMakeLists.txt`：在 `"fonts/ui_fonts.c"` 那一行之后插入三行源文件，并在 `INCLUDE_DIRS` 的 `"fonts"` 之后加一行 `"images"`：

```cmake
        "images/img_wallpaper_1.c"
        "images/img_wallpaper_2.c"
        "images/img_wallpaper_3.c"
```

```cmake
        "images"
```

- [ ] **Step 5: 构建验证**

```bash
cd c:/projects/Git_Projects/EEBadge/esp32 && cmd //c "$(cygpath -w /tmp/idfbuild.bat)" build 2>&1 | tail -25
```

预期：零警告通过。固件从 ~1.37MB 增长到 ~2.67MB（+1.30MB = 三张 434312 字节壁纸）。此时壁纸还没有被任何页面引用，但 `LV_ATTRIBUTE_LARGE_CONST` 的 const 数组不会被链接器丢掉。

- [ ] **Step 6: 提交**

```bash
cd c:/projects/Git_Projects/EEBadge && git add esp32/tools/convert_wallpaper.py esp32/components/ui/images/ esp32/components/ui/CMakeLists.txt && git commit -m "feat(ui): add three RGB565 wallpapers and conversion script"
```

---

### Task 2: 图标字体与码点 define

**Files:**
- Create: `esp32/components/ui/fonts/font_icon_32.c`（从导出文件改造）
- Create: `esp32/components/ui/fonts/font_icon_28.c`（从导出文件改造）
- Create: `esp32/components/ui/fonts/ui_icons.h`
- Modify: `esp32/components/ui/CMakeLists.txt`

**Interfaces:**
- Produces: `font_icon_32`（覆盖 U+E603..U+E607）、`font_icon_28`（仅 U+E605）
- Produces: `UI_ICON_BLUETOOTH`、`UI_ICON_BRIGHTNESS`、`UI_ICON_CHARGE`、`UI_ICON_POWER`、`UI_ICON_VOLUME`

- [ ] **Step 1: 拷贝并改造两个字体文件**

```bash
cd c:/projects/Git_Projects/EEBadge/esp32/components/ui/fonts
cp "C:/projects/SquareLine_Projects/Ebadge/export/fonts/ui_font_iconfont32.c" font_icon_32.c
cp "C:/projects/SquareLine_Projects/Ebadge/export/fonts/ui_font_iconfont28.c" font_icon_28.c
```

两个文件都要做四处改动（导出代码 `#include "../ui.h"` 指向 SquareLine 自己的 ui.h，本仓库没有）：

1. `#include "../ui.h"` → `#include "lvgl.h"`
2. 符号名 `ui_font_iconfont32` → `font_icon_32`（`font_icon_28` 同理），**全文替换**
3. 条件编译宏 `UI_FONT_ICONFONT32` → `FONT_ICON_32`（`FONT_ICON_28` 同理），全文替换
4. 文件头注释加一行说明来源

用 sed 批量做（`-i` 原地改）：

```bash
cd c:/projects/Git_Projects/EEBadge/esp32/components/ui/fonts
sed -i 's|#include "../ui.h"|#include "lvgl.h"|; s/ui_font_iconfont32/font_icon_32/g; s/UI_FONT_ICONFONT32/FONT_ICON_32/g' font_icon_32.c
sed -i 's|#include "../ui.h"|#include "lvgl.h"|; s/ui_font_iconfont28/font_icon_28/g; s/UI_FONT_ICONFONT28/FONT_ICON_28/g' font_icon_28.c
```

- [ ] **Step 2: 确认改造结果**

```bash
cd c:/projects/Git_Projects/EEBadge/esp32/components/ui/fonts
grep -c "ui_font_iconfont\|../ui.h" font_icon_32.c font_icon_28.c
grep -n "lv_font_t font_icon_32\|lv_font_t font_icon_28\|#include" font_icon_32.c font_icon_28.c | head
```

预期：第一条命令两个文件都是 `0`（旧符号已清干净）；第二条能看到 `#include "lvgl.h"` 和 `const lv_font_t font_icon_32 = {` / `font_icon_28`。

- [ ] **Step 3: 写图标码点头文件**

创建 `esp32/components/ui/fonts/ui_icons.h`：

```c
/*
 * ui_icons —— 图标字体 + 码点名字。
 *
 * 为什么要有这些 define：图标在字体里就是私有区（PUA）码点，直接写
 * lv_label_set_text(label, "\xEE\x98\x83") 的话，后来读代码的人只看到一串
 * 乱码字节，不知道那是蓝牙还是关机。SquareLine 导出的代码就是这样。
 *
 * 图标字体刻意不进 fonts/ui_fonts.c 的 role x script 表：那张表解决的是
 * 「同一语义角色在不同文字系统下要换字体」，而图标不随语言变化，塞进去等于
 * 给每个 script 填同一份字体，是个假维度。
 *
 * 字体子集沿用 SquareLine 导出的范围，没有重新生成：
 *   font_icon_32 —— U+E603..U+E607 全部五个（48px 字号，bpp 4）
 *   font_icon_28 —— 只有 U+E605 充电图标（28px 字号，bpp 4）
 * 要给 28 号加图标，得回 SquareLine 改字体范围重新导出，不能只改这里。
 */
#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

LV_FONT_DECLARE(font_icon_32);
LV_FONT_DECLARE(font_icon_28);

/* UTF-8 编码的私有区码点。写法和 LVGL 自己的 lv_symbol_def.h 一致：
   十六进制字节 + 注释标出码点，避免源文件里出现不可读字符。 */
#define UI_ICON_BLUETOOTH   "\xEE\x98\x83"  /* U+E603 蓝牙 */
#define UI_ICON_BRIGHTNESS  "\xEE\x98\x84"  /* U+E604 亮度 */
#define UI_ICON_CHARGE      "\xEE\x98\x85"  /* U+E605 充电 */
#define UI_ICON_POWER       "\xEE\x98\x86"  /* U+E606 关机 */
#define UI_ICON_VOLUME      "\xEE\x98\x87"  /* U+E607 音量 */

#ifdef __cplusplus
}
#endif
```

- [ ] **Step 4: 加进构建**

编辑 `esp32/components/ui/CMakeLists.txt`，在 `"fonts/ui_fonts.c"` 之后加两行：

```cmake
        "fonts/font_icon_32.c"
        "fonts/font_icon_28.c"
```

- [ ] **Step 5: 构建验证**

```bash
cd c:/projects/Git_Projects/EEBadge/esp32 && cmd //c "$(cygpath -w /tmp/idfbuild.bat)" build 2>&1 | tail -25
```

预期：零警告通过，固件再增长约 32KB。

- [ ] **Step 6: 提交**

```bash
cd c:/projects/Git_Projects/EEBadge && git add esp32/components/ui/fonts/ esp32/components/ui/CMakeLists.txt && git commit -m "feat(ui): add icon fonts with named codepoint defines"
```

---

### Task 3: 修 `ui_retranslate()` 的 user_data 误判

**背景（为什么这个任务必须在 Task 4 之前做）：** [ui_helpers.c:79-85](../../../esp32/components/ui/common/ui_helpers.c#L79-L85) 现在把**任意**对象上非空的 `user_data` 都当成 i18n 标签，直接对它调 `lv_label_set_text()`。现有页面碰巧没有在非 label 上放 `user_data`，所以还没出事；但 Task 4 的抽屉要用 LVGL 的惯用做法（`user_data` 存自己的上下文结构体），一旦切语言就会把一个非 label 对象喂给 `lv_label_set_text()`。这是既有代码里的潜在 bug，正好在这次要碰它的时候顺手修掉。

**Files:**
- Modify: `esp32/components/ui/common/ui_helpers.c`

**Interfaces:**
- Produces: `ui_retranslate()` 只处理 label 类对象，其它对象的 `user_data` 归各自模块所有

- [ ] **Step 1: 加类型检查**

编辑 `esp32/components/ui/common/ui_helpers.c` 的 `ui_retranslate()`，把

```c
        intptr_t tag = (intptr_t)lv_obj_get_user_data(child);
        if (tag) {
```

改成

```c
        /* 只有 label 的 user_data 才是 i18n 标签。别的控件（比如 lv_lib_sheet
           的抽屉对象）也会用 user_data 存自己的上下文，误认成标签会把上下文
           指针当 (key, role) 解出来，再拿非 label 对象去调 lv_label_set_text()。 */
        intptr_t tag = lv_obj_check_type(child, &lv_label_class)
                       ? (intptr_t)lv_obj_get_user_data(child)
                       : 0;
        if (tag) {
```

- [ ] **Step 2: 补一句注释说明 user_data 的所有权**

在 `esp32/components/ui/common/ui_helpers.c` 顶部注释块的末尾（`*/` 之前）加一段：

```
 *
 * user_data 的约定：ui_i18n_tag() 只写 label 的 user_data。非 label 控件的
 * user_data 属于创建它的模块，ui_retranslate() 不碰（靠 lv_obj_check_type()
 * 判断），所以 common/ 里别的库可以放心用 user_data 存自己的上下文。
```

- [ ] **Step 3: 构建验证**

```bash
cd c:/projects/Git_Projects/EEBadge/esp32 && cmd //c "$(cygpath -w /tmp/idfbuild.bat)" build 2>&1 | tail -20
```

预期：零警告通过。`lv_label_class` 由 `ui_helpers.h` 已经 include 的 `lvgl.h` 提供，不需要新增 include。

- [ ] **Step 4: 提交**

```bash
cd c:/projects/Git_Projects/EEBadge && git add esp32/components/ui/common/ui_helpers.c && git commit -m "fix(ui): only treat label user_data as an i18n tag in ui_retranslate"
```

---

### Task 4: `lv_lib_sheet` 通用下拉抽屉

**Files:**
- Create: `esp32/components/ui/common/lv_lib_sheet.h`
- Create: `esp32/components/ui/common/lv_lib_sheet.c`
- Modify: `esp32/components/ui/CMakeLists.txt`

**Interfaces:**
- Produces:
  ```c
  typedef enum { LV_LIB_SHEET_DRAGGING, LV_LIB_SHEET_SETTLED_OPEN, LV_LIB_SHEET_SETTLED_CLOSED } lv_lib_sheet_state_t;
  typedef void (*lv_lib_sheet_state_cb_t)(lv_obj_t *sheet, lv_lib_sheet_state_t state);
  lv_obj_t *lv_lib_sheet_create(lv_obj_t *parent, int32_t height);
  lv_obj_t *lv_lib_sheet_get_content(lv_obj_t *sheet);
  void      lv_lib_sheet_set_open(lv_obj_t *sheet, bool open, bool anim);
  bool      lv_lib_sheet_is_open(lv_obj_t *sheet);
  bool      lv_lib_sheet_is_dragging(lv_obj_t *sheet);
  void      lv_lib_sheet_set_state_cb(lv_obj_t *sheet, lv_lib_sheet_state_cb_t cb);
  ```
- Consumes: 无（只依赖 LVGL）

- [ ] **Step 1: 写头文件**

创建 `esp32/components/ui/common/lv_lib_sheet.h`：

```c
/*
 * lv_lib_sheet —— 从屏幕顶部下拉的抽屉面板（跟手拖动 + 松手吸附）。
 *
 * 只管「怎么动」，完全不知道抽屉里装了什么：内容由调用方往
 * lv_lib_sheet_get_content() 返回的容器里自己塞。想知道该不该开背景模糊之类
 * 的，注册 state_cb 听状态变化，抽屉本身不认识模糊这个概念。
 *
 * 手势轴锁定：抽屉要竖着拖，而同一个页面上往往还有横向滑动（比如换壁纸）。
 * 按下后位移超过 LV_LIB_SHEET_DRAG_THRESHOLD 时，本次手势被锁定到位移更大的
 * 那个轴上，另一个轴直到抬手都不再响应。所以斜着划一定只会触发一件事。横向
 * 锁定时抽屉完全不介入，页面可以照常用 LV_EVENT_GESTURE；页面在自己的手势
 * 回调里应该先问一句 lv_lib_sheet_is_dragging()，正在竖拖就别再处理横向。
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/** 手势被判定为「拖动」所需的最小位移（像素）。低于它不锁轴，避免点击被误判成拖。 */
#define LV_LIB_SHEET_DRAG_THRESHOLD  (10)

/** 吸附动画时长（毫秒）。 */
#define LV_LIB_SHEET_ANIM_MS         (250)

typedef enum {
    LV_LIB_SHEET_DRAGGING = 0,     /*!< 正跟手移动，位置每帧在变 */
    LV_LIB_SHEET_SETTLED_OPEN,     /*!< 已停稳在完全展开位置 */
    LV_LIB_SHEET_SETTLED_CLOSED,   /*!< 已停稳在完全收起位置 */
} lv_lib_sheet_state_t;

typedef void (*lv_lib_sheet_state_cb_t)(lv_obj_t *sheet, lv_lib_sheet_state_t state);

/**
 * @brief 在 parent（通常是页面的 screen）上建一个下拉抽屉，初始为收起状态。
 *
 * 抽屉宽度跟随 parent，高度由 height 指定；收起时整体位于屏幕上方之外。
 * 手势监听挂在 parent 上（收起时抽屉在屏幕外，自己收不到触摸），因此
 * parent 上覆盖全屏的子对象（壁纸等）必须去掉 LV_OBJ_FLAG_CLICKABLE，
 * 否则触摸会被它们吃掉、传不到 parent。
 *
 * @param parent  抽屉的父对象，一般是 screen
 * @param height  抽屉高度（像素）
 * @return 抽屉对象；失败返回 NULL
 */
lv_obj_t *lv_lib_sheet_create(lv_obj_t *parent, int32_t height);

/** @brief 取放内容的容器。往这里加子控件，不要直接往抽屉对象上加。 */
lv_obj_t *lv_lib_sheet_get_content(lv_obj_t *sheet);

/** @brief 直接设开合状态。anim 为 true 时走 LV_LIB_SHEET_ANIM_MS 的动画。 */
void lv_lib_sheet_set_open(lv_obj_t *sheet, bool open, bool anim);

/** @brief 是否处于（或正在动画去往）展开状态。 */
bool lv_lib_sheet_is_open(lv_obj_t *sheet);

/** @brief 当前是否正在竖向跟手拖动。页面的横向手势回调应先查这个。 */
bool lv_lib_sheet_is_dragging(lv_obj_t *sheet);

/** @brief 注册状态回调，可传 NULL 取消。 */
void lv_lib_sheet_set_state_cb(lv_obj_t *sheet, lv_lib_sheet_state_cb_t cb);

#ifdef __cplusplus
}
#endif
```

- [ ] **Step 2: 写实现**

创建 `esp32/components/ui/common/lv_lib_sheet.c`：

```c
#include "lv_lib_sheet.h"

/*
 * 上下文挂在抽屉对象的 user_data 上（LVGL 的惯用做法），随 LV_EVENT_DELETE
 * 释放，所以调用方不需要手动清理——页面切换时 screen 连子对象一起被删，
 * 抽屉的上下文跟着一起没。
 *
 * 注意 common/ui_helpers.c 的 ui_retranslate() 会遍历整棵树看 user_data；它
 * 用 lv_obj_check_type() 只认 label，所以这里的上下文指针不会被误解成 i18n
 * 标签（见该文件顶部关于 user_data 所有权的注释）。
 */
typedef struct {
    lv_obj_t                *content;
    int32_t                  height;
    bool                     open;          /*!< 目标状态（动画中就是动画终点） */
    bool                     pressing;      /*!< 手指还在屏幕上 */
    bool                     axis_locked;   /*!< 本次手势的轴已确定 */
    bool                     vertical;      /*!< axis_locked 为 true 时有效 */
    lv_point_t               press_point;   /*!< 按下时的触摸坐标 */
    int32_t                  press_y;       /*!< 按下时抽屉的 y */
    lv_lib_sheet_state_cb_t  state_cb;
} sheet_ctx_t;

static sheet_ctx_t *ctx_of(lv_obj_t *sheet)
{
    return sheet ? (sheet_ctx_t *)lv_obj_get_user_data(sheet) : NULL;
}

/* 收起时的 y（完全移出屏幕上方）；展开时的 y 固定为 0。 */
static int32_t closed_y(const sheet_ctx_t *ctx)
{
    return -ctx->height;
}

static void notify(lv_obj_t *sheet, sheet_ctx_t *ctx, lv_lib_sheet_state_t state)
{
    if (ctx->state_cb) {
        ctx->state_cb(sheet, state);
    }
}

static void anim_done_cb(lv_anim_t *a)
{
    lv_obj_t *sheet = (lv_obj_t *)a->var;
    sheet_ctx_t *ctx = ctx_of(sheet);
    if (!ctx) {
        return;
    }
    notify(sheet, ctx, ctx->open ? LV_LIB_SHEET_SETTLED_OPEN
                                 : LV_LIB_SHEET_SETTLED_CLOSED);
}

static void move_to(lv_obj_t *sheet, sheet_ctx_t *ctx, bool open, bool anim)
{
    int32_t target = open ? 0 : closed_y(ctx);
    ctx->open = open;

    lv_anim_delete(sheet, (lv_anim_exec_xcb_t)lv_obj_set_y);

    if (!anim) {
        lv_obj_set_y(sheet, target);
        notify(sheet, ctx, open ? LV_LIB_SHEET_SETTLED_OPEN
                                : LV_LIB_SHEET_SETTLED_CLOSED);
        return;
    }

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, sheet);
    lv_anim_set_exec_cb(&a, (lv_anim_exec_xcb_t)lv_obj_set_y);
    lv_anim_set_values(&a, lv_obj_get_y(sheet), target);
    lv_anim_set_duration(&a, LV_LIB_SHEET_ANIM_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_completed_cb(&a, anim_done_cb);
    lv_anim_start(&a);
}

/* 手势处理挂在 parent 上，用 user_data 把抽屉对象带进来。 */
static void parent_event_cb(lv_event_t *e)
{
    lv_obj_t *sheet = (lv_obj_t *)lv_event_get_user_data(e);
    sheet_ctx_t *ctx = ctx_of(sheet);
    if (!ctx) {
        return;
    }

    lv_indev_t *indev = lv_indev_active();
    if (!indev) {
        return;
    }

    switch (lv_event_get_code(e)) {
    case LV_EVENT_PRESSED:
        lv_indev_get_point(indev, &ctx->press_point);
        ctx->press_y     = lv_obj_get_y(sheet);
        ctx->pressing    = true;
        ctx->axis_locked = false;
        ctx->vertical    = false;
        break;

    case LV_EVENT_PRESSING: {
        if (!ctx->pressing) {
            break;
        }
        lv_point_t now;
        lv_indev_get_point(indev, &now);
        int32_t dx = now.x - ctx->press_point.x;
        int32_t dy = now.y - ctx->press_point.y;

        if (!ctx->axis_locked) {
            int32_t adx = dx < 0 ? -dx : dx;
            int32_t ady = dy < 0 ? -dy : dy;
            if (adx < LV_LIB_SHEET_DRAG_THRESHOLD && ady < LV_LIB_SHEET_DRAG_THRESHOLD) {
                break;                      /* 位移还太小，先不认定方向 */
            }
            ctx->axis_locked = true;
            ctx->vertical    = (ady > adx);  /* 相等算横向：让页面的换壁纸赢 */
        }
        if (!ctx->vertical) {
            break;                          /* 本次手势归横向，抽屉不介入 */
        }

        /* 跟手：夹在完全收起与完全展开之间。 */
        int32_t y = ctx->press_y + dy;
        int32_t lo = closed_y(ctx);
        if (y < lo) {
            y = lo;
        } else if (y > 0) {
            y = 0;
        }
        lv_obj_set_y(sheet, y);
        notify(sheet, ctx, LV_LIB_SHEET_DRAGGING);
        break;
    }

    case LV_EVENT_RELEASED:
    case LV_EVENT_PRESS_LOST:
        if (ctx->pressing && ctx->axis_locked && ctx->vertical) {
            /* 过半吸附展开，否则收回。 */
            bool open = lv_obj_get_y(sheet) > closed_y(ctx) / 2;
            move_to(sheet, ctx, open, true);
        }
        ctx->pressing    = false;
        ctx->axis_locked = false;
        ctx->vertical    = false;
        break;

    default:
        break;
    }
}

static void sheet_delete_cb(lv_event_t *e)
{
    lv_obj_t *sheet = (lv_obj_t *)lv_event_get_target(e);
    sheet_ctx_t *ctx = ctx_of(sheet);
    if (ctx) {
        lv_obj_set_user_data(sheet, NULL);
        lv_free(ctx);
    }
}

lv_obj_t *lv_lib_sheet_create(lv_obj_t *parent, int32_t height)
{
    if (!parent || height <= 0) {
        return NULL;
    }

    sheet_ctx_t *ctx = lv_malloc_zeroed(sizeof(sheet_ctx_t));
    if (!ctx) {
        return NULL;
    }

    lv_obj_t *sheet = lv_obj_create(parent);
    lv_obj_remove_style_all(sheet);
    lv_obj_set_width(sheet, lv_pct(100));
    lv_obj_set_height(sheet, height);
    lv_obj_set_x(sheet, 0);
    lv_obj_remove_flag(sheet, LV_OBJ_FLAG_SCROLLABLE);
    /* 抽屉展开后盖住整屏，触摸会先落到它身上；冒泡上去，手势处理仍然只在
       parent 那一份回调里，不必两处各写一遍。 */
    lv_obj_add_flag(sheet, LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_GESTURE_BUBBLE);

    ctx->height  = height;
    ctx->open    = false;
    ctx->content = sheet;   /* 先占位，紧接着换成真正的内容容器 */
    lv_obj_set_user_data(sheet, ctx);
    lv_obj_set_y(sheet, closed_y(ctx));

    /* 内容容器：调用方往这里塞控件。铺满抽屉、无自身样式，
       并且不可点击——空白处的触摸要能落到抽屉上进而冒泡给 parent。 */
    lv_obj_t *content = lv_obj_create(sheet);
    lv_obj_remove_style_all(content);
    lv_obj_set_size(content, lv_pct(100), lv_pct(100));
    lv_obj_remove_flag(content, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    ctx->content = content;

    lv_obj_add_event_cb(sheet, sheet_delete_cb, LV_EVENT_DELETE, NULL);
    lv_obj_add_event_cb(parent, parent_event_cb, LV_EVENT_PRESSED, sheet);
    lv_obj_add_event_cb(parent, parent_event_cb, LV_EVENT_PRESSING, sheet);
    lv_obj_add_event_cb(parent, parent_event_cb, LV_EVENT_RELEASED, sheet);
    lv_obj_add_event_cb(parent, parent_event_cb, LV_EVENT_PRESS_LOST, sheet);

    return sheet;
}

lv_obj_t *lv_lib_sheet_get_content(lv_obj_t *sheet)
{
    sheet_ctx_t *ctx = ctx_of(sheet);
    return ctx ? ctx->content : NULL;
}

void lv_lib_sheet_set_open(lv_obj_t *sheet, bool open, bool anim)
{
    sheet_ctx_t *ctx = ctx_of(sheet);
    if (ctx) {
        move_to(sheet, ctx, open, anim);
    }
}

bool lv_lib_sheet_is_open(lv_obj_t *sheet)
{
    sheet_ctx_t *ctx = ctx_of(sheet);
    return ctx ? ctx->open : false;
}

bool lv_lib_sheet_is_dragging(lv_obj_t *sheet)
{
    sheet_ctx_t *ctx = ctx_of(sheet);
    return ctx ? (ctx->pressing && ctx->axis_locked && ctx->vertical) : false;
}

void lv_lib_sheet_set_state_cb(lv_obj_t *sheet, lv_lib_sheet_state_cb_t cb)
{
    sheet_ctx_t *ctx = ctx_of(sheet);
    if (ctx) {
        ctx->state_cb = cb;
    }
}
```

- [ ] **Step 3: 加进构建**

编辑 `esp32/components/ui/CMakeLists.txt`，在 `"common/ui_helpers.c"` 之后加一行：

```cmake
        "common/lv_lib_sheet.c"
```

- [ ] **Step 4: 构建验证**

```bash
cd c:/projects/Git_Projects/EEBadge/esp32 && cmd //c "$(cygpath -w /tmp/idfbuild.bat)" build 2>&1 | tail -25
```

预期：零警告通过。此时抽屉还没有被任何页面用到，只验证能编译链接。

若报 `lv_anim_delete` 或 `lv_anim_path_ease_out` 未声明，检查是否漏了 `lvgl.h`（`lv_lib_sheet.h` 已 include）。

- [ ] **Step 5: 提交**

```bash
cd c:/projects/Git_Projects/EEBadge && git add esp32/components/ui/common/lv_lib_sheet.* esp32/components/ui/CMakeLists.txt && git commit -m "feat(ui): add lv_lib_sheet drag-to-follow drawer with axis lock"
```

---

### Task 5: svc 音量与关机

**Files:**
- Modify: `esp32/components/svc/include/svc_settings.h`
- Modify: `esp32/components/svc/svc_settings.c`
- Create: `esp32/components/svc/include/svc_power.h`
- Create: `esp32/components/svc/svc_power.c`
- Modify: `esp32/components/svc/CMakeLists.txt`

**Interfaces:**
- Produces: `int svc_settings_volume_get(void)`（0..100，默认 50）
- Produces: `esp_err_t svc_settings_volume_set(int percent)`
- Produces: `void svc_power_off(void)`

- [ ] **Step 1: 声明音量接口**

编辑 `esp32/components/svc/include/svc_settings.h`，在 `svc_settings_brightness_set()` 声明之后追加：

```c
/**
 * @brief 读当前音量百分比（0..100）。
 *
 * 读 RAM 缓存，不访问硬件，可在页面 build() 中直接调用。
 * @return 当前音量；svc 尚未初始化时返回默认值 50。
 */
int svc_settings_volume_get(void);

/**
 * @brief 设音量：更新缓存并防抖持久化到 NVS。
 *
 * 入参自动钳制到 0..100。可从任意任务调用。
 *
 * 注意：目前**不碰硬件**。ES8311 编解码器的驱动还没有做（board.h 里只有
 * I2S 引脚和 NS4150B 使能脚的定义），所以这个值现在只是被记住，不会真的
 * 改变输出音量。等音频驱动就位后，在本函数里补一句 bsp 调用即可，UI 侧
 * 不用改。音量下限是 0 而不是像亮度那样的 5：静音是合理的用户意图，
 * 而全黑屏不是。
 *
 * @return ESP_OK；svc 未就绪时返回 ESP_ERR_INVALID_STATE（值不会被记住）。
 */
esp_err_t svc_settings_volume_set(int percent);
```

- [ ] **Step 2: 实现音量**

编辑 `esp32/components/svc/svc_settings.c`：

在 `#define SVC_NVS_KEY_BRIGHTNESS   "brightness"` 之后加：

```c
#define SVC_NVS_KEY_VOLUME       "volume"
```

在 `#define SVC_BRIGHTNESS_DEFAULT   (100)` 之后加：

```c
/* 下限 0（与亮度不同）：静音是合理的用户意图，而全黑屏会让用户没法操作回来。 */
#define SVC_VOLUME_MIN           (0)
#define SVC_VOLUME_MAX           (100)
#define SVC_VOLUME_DEFAULT       (50)
```

在 `static bool s_brightness_dirty;` 之后加：

```c
static int  s_volume = SVC_VOLUME_DEFAULT;
static bool s_volume_dirty;
```

在 `clamp_brightness()` 之后加：

```c
static int clamp_volume(int percent)
{
    if (percent < SVC_VOLUME_MIN) {
        return SVC_VOLUME_MIN;
    }
    if (percent > SVC_VOLUME_MAX) {
        return SVC_VOLUME_MAX;
    }
    return percent;
}
```

把 `persist_cb()` 整个函数体替换成下面这版（两个设置项共用同一个防抖窗口，一次开 NVS 写完两个键）：

```c
/* 防抖窗口到期：把停稳的值写进 flash。亮度和音量共用一个窗口和一次
   nvs_open —— 用户不会同时拖两个滑块，分开写只是多一次开销。 */
static void persist_cb(void *arg)
{
    (void)arg;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool bright_dirty = s_brightness_dirty;
    bool vol_dirty    = s_volume_dirty;
    int  bright_value = s_brightness;
    int  vol_value    = s_volume;
    xSemaphoreGive(s_lock);

    if (!bright_dirty && !vol_dirty) {
        return;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(SVC_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "persist failed: %s, settings pending", esp_err_to_name(err));
        return;
    }

    esp_err_t bright_err = ESP_OK;
    esp_err_t vol_err    = ESP_OK;
    if (bright_dirty) {
        bright_err = nvs_set_i32(handle, SVC_NVS_KEY_BRIGHTNESS, bright_value);
    }
    if (vol_dirty) {
        vol_err = nvs_set_i32(handle, SVC_NVS_KEY_VOLUME, vol_value);
    }
    err = nvs_commit(handle);
    nvs_close(handle);

    if (err != ESP_OK) {
        /* dirty 保留 true，待下次用户改动时重新触发写入。不在此处自动重试：
           若 NVS 持续不可用，会变成无界重试循环。采用最佳努力持久化策略。 */
        ESP_LOGW(TAG, "commit failed: %s, settings pending", esp_err_to_name(err));
        return;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    /* 只在值没再变过时清 dirty：写盘期间用户可能又拖了滑块，
       那份新值还欠一次写入。 */
    if (bright_dirty && bright_err == ESP_OK && s_brightness == bright_value) {
        s_brightness_dirty = false;
        ESP_LOGI(TAG, "persisted brightness=%d", bright_value);
    }
    if (vol_dirty && vol_err == ESP_OK && s_volume == vol_value) {
        s_volume_dirty = false;
        ESP_LOGI(TAG, "persisted volume=%d", vol_value);
    }
    xSemaphoreGive(s_lock);
}
```

在 `svc_init()` 里，`nvs_open(... NVS_READONLY ...)` 那一段读回逻辑改成同时读音量——把原来的整块

```c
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
```

替换成：

```c
    int32_t stored_bright = SVC_BRIGHTNESS_DEFAULT;
    int32_t stored_vol    = SVC_VOLUME_DEFAULT;
    nvs_handle_t handle;
    if (nvs_open(SVC_NVS_NAMESPACE, NVS_READONLY, &handle) == ESP_OK) {
        int32_t value = 0;
        if (nvs_get_i32(handle, SVC_NVS_KEY_BRIGHTNESS, &value) == ESP_OK) {
            stored_bright = value;
        } else {
            ESP_LOGI(TAG, "no stored brightness, using default %d",
                     SVC_BRIGHTNESS_DEFAULT);
        }
        if (nvs_get_i32(handle, SVC_NVS_KEY_VOLUME, &value) == ESP_OK) {
            stored_vol = value;
        } else {
            ESP_LOGI(TAG, "no stored volume, using default %d", SVC_VOLUME_DEFAULT);
        }
        nvs_close(handle);
    } else {
        ESP_LOGW(TAG, "nvs namespace unavailable, using defaults");
    }

    s_brightness       = clamp_brightness((int)stored_bright);
    s_brightness_dirty = false;
    s_volume           = clamp_volume((int)stored_vol);
    s_volume_dirty     = false;
    s_ready            = true;
```

把 `svc_init()` 末尾的日志

```c
    ESP_LOGI(TAG, "ready, brightness=%d", s_brightness);
```

改成

```c
    ESP_LOGI(TAG, "ready, brightness=%d volume=%d", s_brightness, s_volume);
```

在文件末尾追加两个 getter/setter：

```c
int svc_settings_volume_get(void)
{
    if (!s_ready) {
        return SVC_VOLUME_DEFAULT;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int value = s_volume;
    xSemaphoreGive(s_lock);
    return value;
}

esp_err_t svc_settings_volume_set(int percent)
{
    if (!s_ready) {
        /* 与亮度不同，这里直接返回错误：亮度那条降级路径的意义是「存储坏了
           也要能调背光」，而音量目前根本没有硬件出口，没有可降级的动作。 */
        ESP_LOGW(TAG, "svc not ready, volume ignored");
        return ESP_ERR_INVALID_STATE;
    }
    int value = clamp_volume(percent);

    /* TODO(audio): ES8311 驱动就位后，在这里把 value 写进编解码器。
       目前只记住数值，不产生实际音量变化。 */

    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool changed = (value != s_volume);
    s_volume = value;
    if (changed) {
        s_volume_dirty = true;
    }
    xSemaphoreGive(s_lock);

    if (changed) {
        esp_timer_stop(s_persist_timer);
        esp_timer_start_once(s_persist_timer, SVC_PERSIST_DEBOUNCE_US);
    }
    return ESP_OK;
}
```

- [ ] **Step 3: 写关机服务**

创建 `esp32/components/svc/include/svc_power.h`：

```c
/*
 * svc_power —— 电源动作。
 *
 * 单独一个文件而不是塞进 svc_settings：关机是一次性动作，不是「有当前值的
 * 设置项」，两者的生命周期和所有权模型不一样。
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 关机。不返回。
 *
 * 目前的实现是进入深度睡眠（唤醒源未配置，等价于需要按复位键才能回来）。
 * 板子上的 AXP2101 PMIC 支持真正切断电源，但驱动还没有做（board.h 里只有
 * I2C 地址），等驱动就位后把实现换掉即可，调用方不用改。
 *
 * 存在这个模块的原因是 UI 层不允许直接调用 esp_sleep_* 之类的硬件接口
 * （见 components/ui/README.md 的硬性限制第 1 条）。
 */
void svc_power_off(void);

#ifdef __cplusplus
}
#endif
```

创建 `esp32/components/svc/svc_power.c`：

```c
#include "svc_power.h"

#include "esp_log.h"
#include "esp_sleep.h"

static const char *TAG = "svc_power";

void svc_power_off(void)
{
    ESP_LOGI(TAG, "powering off (deep sleep)");
    /* TODO(pmic): 换成 AXP2101 真关机，驱动就位后替换这一行。 */
    esp_deep_sleep_start();
}
```

- [ ] **Step 4: 加进构建**

编辑 `esp32/components/svc/CMakeLists.txt`，把 `SRCS` 与 `PRIV_REQUIRES` 两行改成：

```cmake
    SRCS "svc_settings.c" "svc_power.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES bsp_eebadge nvs_flash esp_timer esp_hw_support)
```

（`esp_deep_sleep_start()` 来自 `esp_hw_support` 的 `esp_sleep.h`。）

- [ ] **Step 5: 构建验证**

```bash
cd c:/projects/Git_Projects/EEBadge/esp32 && cmd //c "$(cygpath -w /tmp/idfbuild.bat)" build 2>&1 | tail -25
```

预期：零警告通过。

- [ ] **Step 6: 提交**

```bash
cd c:/projects/Git_Projects/EEBadge && git add esp32/components/svc/ && git commit -m "feat(svc): add volume setting and power-off action"
```

---

### Task 6: 电量数据通路

**Files:**
- Modify: `esp32/components/app_events/include/app_events.h`
- Modify: `esp32/components/app/tasks/task_demo.c`

**Interfaces:**
- Produces: `app_ui_msg_t.battery_percent`（int32_t，0..100）替代原来的 `counter`
- Produces: `task_demo` 周期性推送假电量

- [ ] **Step 1: 改消息结构**

编辑 `esp32/components/app_events/include/app_events.h`，把

```c
/** Data pushed from business tasks to the UI. Extend as the app grows. */
typedef struct {
    int32_t counter;   /*!< demo value shown on the main page */
} app_ui_msg_t;
```

改成

```c
/** Data pushed from business tasks to the UI. Extend as the app grows. */
typedef struct {
    int32_t battery_percent;   /*!< 电池电量 0..100，显示在下拉栏里 */
} app_ui_msg_t;
```

- [ ] **Step 2: 改 demo 任务**

把 `esp32/components/app/tasks/task_demo.c` 整个文件替换成：

```c
#include "task_demo.h"
#include "app_events.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/*
 * 假电量数据源。
 *
 * AXP2101 PMIC 的驱动还没有做（board.h 里只有 I2C 地址），所以这里先产生一条
 * 缓慢变化的曲线，让 UI 侧的整条数据通路（队列 -> ui_poll_timer -> 页面
 * setter）是真的在跑，而不是留一段等驱动才能验证的死代码。等 PMIC 驱动就位，
 * 把这个任务换成真实读数即可，UI 侧一行都不用改。
 */
#define BATTERY_MIN   (20)
#define BATTERY_MAX   (100)

static void demo_task(void *arg)
{
    (void)arg;
    int32_t percent = BATTERY_MAX;
    int32_t step    = -1;
    while (1) {
        app_ui_msg_t msg = { .battery_percent = percent };
        app_ui_post(&msg);              /* lock-free queue channel */

        percent += step;
        if (percent <= BATTERY_MIN) {
            step = 1;                   /* 往回涨，模拟充电 */
        } else if (percent >= BATTERY_MAX) {
            step = -1;
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

void task_demo_start(void)
{
    xTaskCreate(demo_task, "demo", 3072, NULL, 4, NULL);
}
```

- [ ] **Step 3: 构建验证（预期失败）**

```bash
cd c:/projects/Git_Projects/EEBadge/esp32 && cmd //c "$(cygpath -w /tmp/idfbuild.bat)" build 2>&1 | grep -i "error\|counter" | head
```

预期：**编译失败**，`components/ui/ui.c` 里 `msg.counter` 和 `ui_page_main_set_counter` 报错——`ui_page_main` 要到 Task 8 才删掉。这是预期的中间状态，说明改动确实波及到了该波及的地方。

- [ ] **Step 4: 临时让 ui.c 编过**

编辑 `esp32/components/ui/ui.c` 的 `ui_poll_timer()`，把

```c
        ui_page_main_set_counter(msg.counter);
```

改成

```c
        (void)msg;   /* 电量的接收方在 Task 7 建好 home 面板后接上 */
```

（Task 8 会把这里换成 `ui_page_home_panel_set_battery(msg.battery_percent);`。）

- [ ] **Step 5: 构建验证**

```bash
cd c:/projects/Git_Projects/EEBadge/esp32 && cmd //c "$(cygpath -w /tmp/idfbuild.bat)" build 2>&1 | tail -20
```

预期：零警告通过。此时电量数据在队列里流动但没人显示，属于预期的中间状态。

- [ ] **Step 6: 提交**

```bash
cd c:/projects/Git_Projects/EEBadge && git add esp32/components/app_events/include/app_events.h esp32/components/app/tasks/task_demo.c esp32/components/ui/ui.c && git commit -m "refactor(app): replace demo counter with battery percent in UI queue"
```

---

### Task 7: 显示模式切到 FULL（背景模糊的前提）

**Files:**
- Modify: `esp32/components/bsp_eebadge/bsp_eebadge.c`

**Interfaces:**
- Produces: 有 PSRAM 时 `lv_display_get_render_mode()` 返回 `LV_DISPLAY_RENDER_MODE_FULL`

**为什么必须改：** LVGL 的模糊是**就地读取当前绘制缓冲**、并裁剪到 `clip_area` 的（`lv_draw_sw_blur.c:64-68`）。现在是 PARTIAL 模式、466×50 条带，一个 466 高的面板会在每 50px 边界采样到被截断的邻域，出现接缝。FULL 模式下 `layer->buf_area` 是整屏（`lv_refr.c:874`），才是模糊需要的。

**代价（已在设计评审中接受）：** 两个全屏缓冲 434312×2 = 868KB PSRAM；FULL 模式每帧整屏重绘并整屏刷出，434KB 走 40MHz 四线 QSPI（约 20MB/s）约 22ms/帧，即便只动了一个滑块。上限约 45fps，且**全局生效**（含 settings 页）。

- [ ] **Step 1: 改 tear_avoid_mode**

编辑 `esp32/components/bsp_eebadge/bsp_eebadge.c` 的 `bsp_display_start()`，把

```c
        .tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_NONE,
```

改成

```c
        /* 渲染模式不能直接设，适配器从 tear_avoid_mode 推导
           （display_manager_pick_render_mode）：DOUBLE_FULL -> RENDER_MODE_FULL，
           NONE -> RENDER_MODE_PARTIAL。
           为什么要 FULL：LVGL 的背景模糊就地读当前绘制缓冲并裁剪到 clip_area，
           PARTIAL 的 466x50 条带会让 466 高的面板在每条边界处采样到被截断的
           邻域，出现接缝；FULL 模式下缓冲区就是整屏。
           代价：两个全屏缓冲 434312x2 = 868KB PSRAM，且每帧整屏重绘 + 整屏
           刷出（约 22ms/帧 @40MHz QSPI），即便只有一个滑块在动。
           不用 DOUBLE_DIRECT：DIRECT 的缓冲区也是整屏，但它只重绘失效区、
           缓冲保留上一帧内容，模糊会在已模糊的像素上反复叠加，越拖越糊。
           无 PSRAM 的板子留在 PARTIAL：868KB 装不进内部 SRAM。那条路径下
           面板退化成纯半透明黑（见 ui_page_home_panel.c 的运行时判断）。 */
#if CONFIG_SPIRAM
        .tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_DOUBLE_FULL,
#else
        .tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_NONE,
#endif
```

- [ ] **Step 2: 给 rounder 回调补一句注释**

`rounder_event_cb` 在 FULL 模式下不再被调用（`lv_refr.c:314` 在派发 `INVALIDATE_AREA` 之前就返回了），但无 PSRAM 的 PARTIAL 路径仍需要它。在该函数上方的注释里补一句，免得后来人以为是死代码：

把

```c
/* CO5300 requires refresh areas aligned to a 2-pixel boundary. */
```

改成

```c
/* CO5300 requires refresh areas aligned to a 2-pixel boundary.
   注意：只有 PARTIAL 模式会走到这里（FULL 模式下 LVGL 在派发
   LV_EVENT_INVALIDATE_AREA 之前就直接整屏重绘了）。有 PSRAM 的板子现在是
   FULL 模式，所以这个回调实际只在无 PSRAM 的降级路径上生效——不是死代码，
   别删。466 本身是偶数，整屏刷出天然满足对齐要求。 */
```

- [ ] **Step 3: 构建验证**

```bash
cd c:/projects/Git_Projects/EEBadge/esp32 && cmd //c "$(cygpath -w /tmp/idfbuild.bat)" build 2>&1 | tail -20
```

预期：零警告通过。

- [ ] **Step 4: 上板确认（这一步必须实测，不能只看编译）**

刷进板子，串口应能看到显示正常启动、现有页面（startup → main → settings）都能显示和操作。

```bash
cd c:/projects/Git_Projects/EEBadge/esp32 && cmd //c "$(cygpath -w /tmp/idfbuild.bat)" -p COM11 flash monitor
```

重点看两件事：

1. 界面**没有变黑/花屏**——868KB PSRAM 分配失败的话适配器会报错，串口会有 `register display failed` 之类的日志。
2. 交互**明显变慢但可用**（每帧 22ms）。这是预期代价，不是 bug。

若 PSRAM 分配失败，停下来问人：备选是改用 `TE_SYNC`（单缓冲 434KB，需要接 GPIO9 的 TE 信号）。

- [ ] **Step 5: 提交**

```bash
cd c:/projects/Git_Projects/EEBadge && git add esp32/components/bsp_eebadge/bsp_eebadge.c && git commit -m "feat(bsp): switch to FULL render mode to enable backdrop blur"
```

---

### Task 8: 主页 + 面板

**Files:**
- Create: `esp32/components/ui/pages/ui_page_home.h`
- Create: `esp32/components/ui/pages/ui_page_home.c`
- Create: `esp32/components/ui/pages/ui_page_home_panel.h`
- Create: `esp32/components/ui/pages/ui_page_home_panel.c`
- Delete: `esp32/components/ui/pages/ui_page_main.h`
- Delete: `esp32/components/ui/pages/ui_page_main.c`
- Modify: `esp32/components/ui/pages/ui_page_startup.c`
- Modify: `esp32/components/ui/ui.c`
- Modify: `esp32/components/ui/i18n/strings.csv`
- Modify: `esp32/components/ui/CMakeLists.txt`

**Interfaces:**
- Consumes: `lv_lib_sheet_*`（Task 4）、`ui_images.h`（Task 1）、`ui_icons.h`（Task 2）、`svc_settings_volume_*` / `svc_power_off`（Task 5）、`app_ui_msg_t.battery_percent`（Task 6）
- Produces: `extern const lv_lib_pm_page_t ui_page_home;`（页面名 `"home"`）
- Produces: `lv_obj_t *ui_page_home_panel_create(lv_obj_t *sheet_content);`
- Produces: `void ui_page_home_panel_set_blur(lv_obj_t *panel, bool on);`
- Produces: `void ui_page_home_panel_set_battery(int32_t percent);`
- Produces: `void ui_page_home_panel_reset(void);`

- [ ] **Step 1: 写面板头文件**

创建 `esp32/components/ui/pages/ui_page_home_panel.h`：

```c
/*
 * ui_page_home_panel —— 下拉栏里的内容（磨砂背板 + 蓝牙/关机按钮 +
 * 亮度/音量滑块 + 电量）。
 *
 * 单独一个文件而不是塞进 ui_page_home.c：页面负责「壁纸轮播 + 装配抽屉」，
 * 面板负责「面板里有什么控件、点了怎么办」，两件事的改动原因不同。抽屉机制
 * 本身又在 common/lv_lib_sheet.*，三层各自独立。
 *
 * 这不是一个 lv_lib_pm 页面，只是 ui_page_home 的私有子模块，所以不导出
 * lv_lib_pm_page_t。
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 在抽屉的内容容器里建出面板全部控件。
 *
 * @param sheet_content  lv_lib_sheet_get_content() 的返回值
 * @return 磨砂背板对象（传给 ui_page_home_panel_set_blur()）；失败返回 NULL
 */
lv_obj_t *ui_page_home_panel_create(lv_obj_t *sheet_content);

/**
 * @brief 开关背景模糊。
 *
 * 拖动过程中关掉、停稳后打开：整屏软件模糊在 S3 上不便宜，跟手阶段要把
 * 每帧开销让给位置更新。关掉的实现是把 blur_radius 设为 0，LVGL 在
 * lv_draw_blur() 入口就会提前返回，等于零成本。
 *
 * 无 PSRAM 的板子上显示是 PARTIAL 模式，模糊会有条带接缝，此时本函数
 * 不开模糊（内部查 lv_display_get_render_mode() 判断）。
 */
void ui_page_home_panel_set_blur(lv_obj_t *panel, bool on);

/**
 * @brief 更新电量显示。由 ui.c 的 ui_poll_timer 在 LVGL 任务里调用。
 *
 * 面板不在当前页时是安全的空操作（内部静态指针为 NULL）。
 */
void ui_page_home_panel_set_battery(int32_t percent);

/**
 * @brief 清空模块内的 widget 指针。页面 destroy() 时必须调用。
 *
 * screen 被销毁后那些指针就是野指针，而电量 setter 可能随时被队列驱动调用。
 */
void ui_page_home_panel_reset(void);

#ifdef __cplusplus
}
#endif
```

- [ ] **Step 2: 写面板实现**

创建 `esp32/components/ui/pages/ui_page_home_panel.c`：

```c
#include "ui_page_home_panel.h"

#include "ui_icons.h"
#include "svc_settings.h"
#include "svc_power.h"

/* 面板尺寸与配色照搬 SquareLine 导出的视觉，只是换成了可读的名字。 */
#define PANEL_SIZE          (466)
#define PANEL_BG_OPA        (230)     /* 半透明才能看见背后被模糊的壁纸 */
#define BLUR_RADIUS         (18)

#define BTN_SIZE            (80)
#define BTN_COLOR           (0x646464)
#define BTN_X               (-115)
#define BTN_BLUETOOTH_Y     (80)
#define BTN_POWER_Y         (-80)

#define SLIDER_W            (70)
#define SLIDER_H            (280)
#define SLIDER_BRIGHT_X     (10)
#define SLIDER_VOLUME_X     (120)
#define SLIDER_ICON_Y       (105)

#define BATTERY_ICON_X      (-25)
#define BATTERY_LABEL_X     (20)
#define BATTERY_Y           (25)
#define CHARGE_COLOR        (0x36FE34)

/* 只有电量 label 需要跨调用保留：它由业务队列驱动更新。其余控件建完就不用
   再拿了，所以不留静态指针（少一处 destroy 要清的东西）。 */
static lv_obj_t *s_battery_label;

static void brightness_cb(lv_event_t *e)
{
    lv_obj_t *slider = (lv_obj_t *)lv_event_get_target(e);
    /* 同步调用：面板亮度立刻跟手。svc 内部取的显示锁是递归的，而这里已经
       在 LVGL 任务里持有它，所以不会死锁。 */
    svc_settings_brightness_set((int)lv_slider_get_value(slider));
}

static void volume_cb(lv_event_t *e)
{
    lv_obj_t *slider = (lv_obj_t *)lv_event_get_target(e);
    svc_settings_volume_set((int)lv_slider_get_value(slider));
}

static void power_cb(lv_event_t *e)
{
    (void)e;
    svc_power_off();   /* 不返回 */
}

/* 竖向滑块：底部为 0、顶部为满，和视觉上「往上推变大」一致。 */
static lv_obj_t *make_slider(lv_obj_t *parent, int32_t x, int32_t min, int32_t max,
                             int32_t value, const char *icon, lv_event_cb_t cb)
{
    lv_obj_t *slider = lv_slider_create(parent);
    lv_slider_set_orientation(slider, LV_SLIDER_ORIENTATION_VERTICAL);
    lv_slider_set_range(slider, min, max);
    lv_slider_set_value(slider, value, LV_ANIM_OFF);
    lv_obj_set_size(slider, SLIDER_W, SLIDER_H);
    lv_obj_set_align(slider, LV_ALIGN_CENTER);
    lv_obj_set_x(slider, x);
    lv_obj_set_y(slider, 0);

    lv_obj_set_style_radius(slider, 20, LV_PART_MAIN);
    lv_obj_set_style_bg_color(slider, lv_color_hex(0x000000), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(slider, lv_color_hex(BTN_COLOR), LV_PART_MAIN);
    lv_obj_set_style_border_opa(slider, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(slider, 4, LV_PART_MAIN);

    lv_obj_set_style_radius(slider, 10, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(slider, lv_color_hex(0xFFFFFF), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_INDICATOR);

    /* 旋钮设成全透明：视觉上只靠白色指示条表达当前值（导出稿就是这样）。 */
    lv_obj_set_style_bg_opa(slider, LV_OPA_TRANSP, LV_PART_KNOB);

    lv_obj_add_event_cb(slider, cb, LV_EVENT_VALUE_CHANGED, NULL);

    /* 图标压在滑块下部。它是滑块的子对象，所以不能可点击，否则会挡住拖动。 */
    lv_obj_t *label = lv_label_create(slider);
    lv_label_set_text(label, icon);
    lv_obj_set_style_text_font(label, &font_icon_32, LV_PART_MAIN);
    lv_obj_set_style_text_color(label, lv_color_hex(BTN_COLOR), LV_PART_MAIN);
    lv_obj_set_align(label, LV_ALIGN_CENTER);
    lv_obj_set_y(label, SLIDER_ICON_Y);
    lv_obj_remove_flag(label, LV_OBJ_FLAG_CLICKABLE);

    return slider;
}

static lv_obj_t *make_icon_button(lv_obj_t *parent, int32_t y, const char *icon,
                                  lv_event_cb_t cb, bool checkable)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_size(btn, BTN_SIZE, BTN_SIZE);
    lv_obj_set_align(btn, LV_ALIGN_CENTER);
    lv_obj_set_x(btn, BTN_X);
    lv_obj_set_y(btn, y);
    lv_obj_remove_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(btn, lv_color_hex(BTN_COLOR), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, LV_PART_MAIN);
    if (checkable) {
        lv_obj_add_flag(btn, LV_OBJ_FLAG_CHECKABLE);
    }
    if (cb) {
        lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, NULL);
    }

    lv_obj_t *label = lv_label_create(btn);
    lv_label_set_text(label, icon);
    lv_obj_set_style_text_font(label, &font_icon_32, LV_PART_MAIN);
    lv_obj_center(label);
    return btn;
}

lv_obj_t *ui_page_home_panel_create(lv_obj_t *sheet_content)
{
    if (!sheet_content) {
        return NULL;
    }

    /* 磨砂背板。铺满抽屉，半透明，模糊由 set_blur() 后续开关。 */
    lv_obj_t *glass = lv_obj_create(sheet_content);
    lv_obj_set_size(glass, PANEL_SIZE, PANEL_SIZE);
    lv_obj_set_align(glass, LV_ALIGN_CENTER);
    lv_obj_remove_flag(glass, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(glass, lv_color_hex(0x000000), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(glass, PANEL_BG_OPA, LV_PART_MAIN);
    lv_obj_set_style_border_width(glass, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(glass, 0, LV_PART_MAIN);
    /* 背板本身不吃触摸：空白处下滑要能冒泡到抽屉去关闭它。 */
    lv_obj_remove_flag(glass, LV_OBJ_FLAG_CLICKABLE);

    make_icon_button(glass, BTN_BLUETOOTH_Y, UI_ICON_BLUETOOTH, NULL, true);
    make_icon_button(glass, BTN_POWER_Y, UI_ICON_POWER, power_cb, false);

    make_slider(glass, SLIDER_BRIGHT_X, 5, 100,
                svc_settings_brightness_get(), UI_ICON_BRIGHTNESS, brightness_cb);
    make_slider(glass, SLIDER_VOLUME_X, 0, 100,
                svc_settings_volume_get(), UI_ICON_VOLUME, volume_cb);

    /* 电量：充电图标 + 百分比数字。 */
    lv_obj_t *charge = lv_label_create(glass);
    lv_label_set_text(charge, UI_ICON_CHARGE);
    lv_obj_set_style_text_font(charge, &font_icon_28, LV_PART_MAIN);
    lv_obj_set_style_text_color(charge, lv_color_hex(CHARGE_COLOR), LV_PART_MAIN);
    lv_obj_set_align(charge, LV_ALIGN_TOP_MID);
    lv_obj_set_x(charge, BATTERY_ICON_X);
    lv_obj_set_y(charge, BATTERY_Y);

    s_battery_label = lv_label_create(glass);
    lv_label_set_text(s_battery_label, "--%");
    ui_apply_font(s_battery_label, UI_FONT_ROLE_BODY);
    lv_obj_set_align(s_battery_label, LV_ALIGN_TOP_MID);
    lv_obj_set_x(s_battery_label, BATTERY_LABEL_X);
    lv_obj_set_y(s_battery_label, BATTERY_Y);

    /* 底部装饰小白条，纯视觉提示「这里能拖」，不可点击。 */
    lv_obj_t *handle = lv_obj_create(glass);
    lv_obj_set_size(handle, 45, 5);
    lv_obj_set_align(handle, LV_ALIGN_BOTTOM_MID);
    lv_obj_set_y(handle, -15);
    lv_obj_remove_flag(handle, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(handle, lv_color_hex(0x808080), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(handle, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(handle, 0, LV_PART_MAIN);

    return glass;
}

void ui_page_home_panel_set_blur(lv_obj_t *panel, bool on)
{
    if (!panel) {
        return;
    }

    /* PARTIAL 模式（无 PSRAM 的降级路径）下模糊会有条带接缝：LVGL 就地读绘制
       缓冲，而那时缓冲只有 466x50。这种板子上一律不开模糊，面板保持纯半透明
       黑——比显示出接缝好。 */
    lv_display_t *disp = lv_display_get_default();
    if (on && disp && lv_display_get_render_mode(disp) != LV_DISPLAY_RENDER_MODE_FULL) {
        on = false;
    }

    lv_obj_set_style_blur_backdrop(panel, on, LV_PART_MAIN);
    /* radius 0 时 lv_draw_blur() 入口直接返回，所以关掉是零开销的。 */
    lv_obj_set_style_blur_radius(panel, on ? BLUR_RADIUS : 0, LV_PART_MAIN);
}

void ui_page_home_panel_set_battery(int32_t percent)
{
    if (s_battery_label) {
        lv_label_set_text_fmt(s_battery_label, "%d%%", (int)percent);
    }
}

void ui_page_home_panel_reset(void)
{
    s_battery_label = NULL;   /* widget 随 screen 一起已被 LVGL 销毁 */
}
```

注意 `ui_apply_font` / `UI_FONT_ROLE_BODY` 来自 `ui_helpers.h`，而 `ui_page_home_panel.c` 没有直接 include 它——加上：在 `#include "svc_power.h"` 之后补一行 `#include "ui_helpers.h"`。

- [ ] **Step 3: 写主页头文件**

创建 `esp32/components/ui/pages/ui_page_home.h`：

```c
/*
 * ui_page_home —— 主页：全屏壁纸 + 顶部下拉设置栏。
 *
 * 职责只有两件：壁纸左右轮播，以及把 lv_lib_sheet 抽屉和
 * ui_page_home_panel 面板装到一起。抽屉怎么跟手在 common/lv_lib_sheet.*，
 * 面板里有什么控件在 pages/ui_page_home_panel.*。
 */
#pragma once

#include "lv_lib_pm.h"

#ifdef __cplusplus
extern "C" {
#endif

extern const lv_lib_pm_page_t ui_page_home;

#ifdef __cplusplus
}
#endif
```

- [ ] **Step 4: 写主页实现**

创建 `esp32/components/ui/pages/ui_page_home.c`：

```c
#include "ui_page_home.h"
#include "ui_page_home_panel.h"

#include "lv_lib_sheet.h"
#include "ui_helpers.h"
#include "ui_images.h"
#include "ui_notify.h"

#define WALLPAPER_COUNT   (3)
#define SCREEN_W          (466)
#define SLIDE_MS          (250)

/* 壁纸索引跨页面重建不保留（设计决定：不记住、重启回第一张）。它是 static
   而不是 svc 设置项，因为这是纯展示状态、不持久化。 */
static uint8_t s_wallpaper_idx;

/* A/B 两个 image 对象轮换做平移动画：A 是当前显示的，B 是滑进来的那张。
   动画结束后交换角色。 */
static lv_obj_t *s_img_a;
static lv_obj_t *s_img_b;
static lv_obj_t *s_sheet;
static lv_obj_t *s_panel;
static bool      s_sliding;

static const lv_image_dsc_t *wallpaper_at(uint8_t idx)
{
    switch (idx) {
    case 0:  return &img_wallpaper_1;
    case 1:  return &img_wallpaper_2;
    default: return &img_wallpaper_3;
    }
}

/* 抽屉状态 -> 模糊开关。拖动时不模糊，停稳在展开位置才模糊。 */
static void sheet_state_cb(lv_obj_t *sheet, lv_lib_sheet_state_t state)
{
    (void)sheet;
    ui_page_home_panel_set_blur(s_panel, state == LV_LIB_SHEET_SETTLED_OPEN);
}

static void slide_done_cb(lv_anim_t *a)
{
    (void)a;
    /* B 滑到了屏幕中央，它现在就是「当前」那张；交换指针，下次再用 B 当新的。 */
    lv_obj_t *tmp = s_img_a;
    s_img_a = s_img_b;
    s_img_b = tmp;
    s_sliding = false;
}

static void slide_to(uint8_t next_idx, bool from_right)
{
    if (s_sliding || !s_img_a || !s_img_b) {
        return;
    }
    s_sliding = true;
    s_wallpaper_idx = next_idx;

    int32_t off = from_right ? SCREEN_W : -SCREEN_W;

    lv_image_set_src(s_img_b, wallpaper_at(next_idx));
    lv_obj_set_x(s_img_b, off);

    /* 两张一起动：旧的滑出、新的滑入。只给新的挂 completed_cb，避免交换
       指针的逻辑跑两遍。 */
    lv_anim_t out;
    lv_anim_init(&out);
    lv_anim_set_var(&out, s_img_a);
    lv_anim_set_exec_cb(&out, (lv_anim_exec_xcb_t)lv_obj_set_x);
    lv_anim_set_values(&out, 0, -off);
    lv_anim_set_duration(&out, SLIDE_MS);
    lv_anim_set_path_cb(&out, lv_anim_path_ease_out);
    lv_anim_start(&out);

    lv_anim_t in;
    lv_anim_init(&in);
    lv_anim_set_var(&in, s_img_b);
    lv_anim_set_exec_cb(&in, (lv_anim_exec_xcb_t)lv_obj_set_x);
    lv_anim_set_values(&in, off, 0);
    lv_anim_set_duration(&in, SLIDE_MS);
    lv_anim_set_path_cb(&in, lv_anim_path_ease_out);
    lv_anim_set_completed_cb(&in, slide_done_cb);
    lv_anim_start(&in);
}

static void gesture_cb(lv_event_t *e)
{
    (void)e;

    /* 抽屉正在竖向跟手时不处理横向：LVGL 的手势判定可能在竖拖途中也报出一个
       方向来。抽屉自己的轴锁定管不到这里，因为 LV_EVENT_GESTURE 是 LVGL 内部
       独立算出来的。 */
    if (lv_lib_sheet_is_dragging(s_sheet)) {
        return;
    }
    /* 面板打开时横向手势整体忽略：只留向上关闭。这样模糊背景不必在滑动中重算。 */
    if (lv_lib_sheet_is_open(s_sheet)) {
        return;
    }

    lv_indev_t *indev = lv_indev_active();
    if (!indev) {
        return;
    }

    switch (lv_indev_get_gesture_dir(indev)) {
    case LV_DIR_LEFT:   /* 手指往左划 -> 看下一张 */
        slide_to((uint8_t)((s_wallpaper_idx + 1) % WALLPAPER_COUNT), true);
        break;
    case LV_DIR_RIGHT:  /* 手指往右划 -> 看上一张 */
        slide_to((uint8_t)((s_wallpaper_idx + WALLPAPER_COUNT - 1) % WALLPAPER_COUNT), false);
        break;
    default:
        break;
    }
}

static void build(lv_obj_t *screen)
{
    ui_style_screen(screen);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

    s_sliding = false;

    /* 两张壁纸都建出来，B 先停在屏幕右侧外面等着。两者都不可点击——
       触摸要能落到 screen 上，抽屉的手势回调挂在那儿。 */
    s_img_a = lv_image_create(screen);
    lv_image_set_src(s_img_a, wallpaper_at(s_wallpaper_idx));
    lv_obj_set_align(s_img_a, LV_ALIGN_CENTER);
    lv_obj_set_x(s_img_a, 0);
    lv_obj_remove_flag(s_img_a, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    s_img_b = lv_image_create(screen);
    lv_image_set_src(s_img_b, wallpaper_at(s_wallpaper_idx));
    lv_obj_set_align(s_img_b, LV_ALIGN_CENTER);
    lv_obj_set_x(s_img_b, SCREEN_W);
    lv_obj_remove_flag(s_img_b, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    /* 抽屉最后建，保证它在 z 序最上层（LVGL 里后建的子对象在上面）。 */
    s_sheet = lv_lib_sheet_create(screen, SCREEN_W);
    s_panel = ui_page_home_panel_create(lv_lib_sheet_get_content(s_sheet));
    lv_lib_sheet_set_state_cb(s_sheet, sheet_state_cb);
    ui_page_home_panel_set_blur(s_panel, false);   /* 初始收起，不模糊 */

    lv_obj_add_event_cb(screen, gesture_cb, LV_EVENT_GESTURE, NULL);
}

static void destroy(void)
{
    /* screen 及其子对象由页面管理器销毁，这里只负责把指针清空，
       否则电量 setter 之类的回调会写到野指针上。 */
    s_img_a = NULL;
    s_img_b = NULL;
    s_sheet = NULL;
    s_panel = NULL;
    s_sliding = false;
    ui_page_home_panel_reset();
}

static void on_notify(int id, const void *data)
{
    (void)data;
    if (id != UI_NOTIFY_LANG_CHANGED) {
        return;
    }
    /* 面板里全是图标和数字，没有 i18n 文本；调一下保持和其它页面一致，
       以后加了带 i18n key 的 label 也不用再想起来补。 */
    ui_retranslate(lv_screen_active());
}

const lv_lib_pm_page_t ui_page_home = {
    .name = "home",
    .build = build,
    .destroy = destroy,
    .on_notify = on_notify,
};
```

- [ ] **Step 5: 删掉旧主页、接上新主页**

```bash
cd c:/projects/Git_Projects/EEBadge/esp32/components/ui/pages && rm ui_page_main.c ui_page_main.h
```

编辑 `esp32/components/ui/pages/ui_page_startup.c`，把

```c
    lv_lib_pm_goto("main");
```

改成

```c
    lv_lib_pm_goto("home");
```

编辑 `esp32/components/ui/ui.c`：

把 `#include "pages/ui_page_main.h"` 换成

```c
#include "pages/ui_page_home.h"
#include "pages/ui_page_home_panel.h"
```

把 Task 6 里临时写的

```c
        (void)msg;   /* 电量的接收方在 Task 7 建好 home 面板后接上 */
```

换成

```c
        ui_page_home_panel_set_battery(msg.battery_percent);
```

把

```c
    lv_lib_pm_register(&ui_page_main);
```

换成

```c
    lv_lib_pm_register(&ui_page_home);
```

- [ ] **Step 6: 删掉只有 demo 页用的 i18n 词条**

编辑 `esp32/components/ui/i18n/strings.csv`，删掉这一行：

```csv
COUNTER,Counter,计数,カウンター
```

- [ ] **Step 7: 更新构建清单**

编辑 `esp32/components/ui/CMakeLists.txt`，把 `"pages/ui_page_main.c"` 换成两行：

```cmake
        "pages/ui_page_home.c"
        "pages/ui_page_home_panel.c"
```

`REQUIRES` 那行不用改：`svc` 已经在里面了（`svc_power.h` 和 `svc_settings.h` 同属 svc 组件）。

- [ ] **Step 8: 构建验证**

```bash
cd c:/projects/Git_Projects/EEBadge/esp32 && cmd //c "$(cygpath -w /tmp/idfbuild.bat)" build 2>&1 | tail -30
```

预期：零警告通过。固件约 2.7MB。

常见错误对照：
- `undefined reference to ui_page_main` —— `ui.c` 里还有残留引用，或 CMakeLists 没改干净
- `LV_I18N_COUNTER undeclared` —— 还有别处在用刚删掉的词条，`grep -rn LV_I18N_COUNTER components/` 找出来
- `lv_display_get_render_mode` 未声明 —— 确认 LVGL 是 9.5（阶段一已升级）

- [ ] **Step 9: 上板逐项目视检查**

```bash
cd c:/projects/Git_Projects/EEBadge/esp32 && cmd //c "$(cygpath -w /tmp/idfbuild.bat)" -p COM11 flash monitor
```

逐条确认（这是本任务真正的验收标准）：

1. 开机 startup 页淡入后进主页，显示第一张壁纸
2. 左划切到第二张、再左划第三张、再左划回第一张（1→2→3→1 循环）
3. 右划反向循环（1→3→2→1）
4. 从主页往下拖，面板跟着手指下来
5. 拖不到一半松手，面板弹回去；拖过一半松手，面板吸附展开
6. 面板停稳展开后，背后壁纸变成磨砂模糊
7. 拖动过程中背景**不**模糊（这是有意的，不是 bug）
8. 面板展开时往上拖能关闭
9. 面板展开时左右划**不**换壁纸
10. 亮度滑块实时跟手改变屏幕亮度
11. 音量滑块能推动（目前不会真的出声，svc 只记数值）
12. 重启后音量滑块停在上次的位置（NVS 持久化生效）
13. 蓝牙按钮点击有选中/未选中两种视觉状态
14. 电量数字每秒变化（20%..100% 来回走的假数据）
15. 关机按钮点下去屏幕灭、设备进深睡（需按复位键恢复）

第 15 项会让设备睡过去，放到最后测。

- [ ] **Step 10: 提交**

```bash
cd c:/projects/Git_Projects/EEBadge && git add -A esp32/components/ui esp32/components/ui/i18n/strings.csv && git commit -m "feat(ui): port home page with wallpaper carousel and drawer panel"
```

---

## 完成后的收尾

全部 8 个任务通过、上板验收无误后，更新两份文档（它们现在还在描述 demo 计数器页）：

- `esp32/components/ui/README.md` —— 目录结构一节加 `common/lv_lib_sheet.*`、`images/`、`fonts/ui_icons.h`；页面列表把 `ui_page_main` 换成 `ui_page_home` + `ui_page_home_panel`；`lv_lib_*` 前缀表加一行 sheet
- `esp32/README.md` —— 如果提到 `app_ui_msg_t.counter` 或 demo 计数器，改成电量；补一句 FULL 渲染模式和它的 22ms/帧代价

这一步单独提交：

```bash
cd c:/projects/Git_Projects/EEBadge && git add esp32/README.md esp32/components/ui/README.md && git commit -m "docs: update UI docs for home page, drawer and FULL render mode"
```


