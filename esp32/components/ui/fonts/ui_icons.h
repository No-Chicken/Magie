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
