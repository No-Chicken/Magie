/*
 * ui_icons —— 图标字体 + 码点名字。
 */
#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

LV_FONT_DECLARE(ui_font_iconfont48);
LV_FONT_DECLARE(ui_font_volume48);
LV_FONT_DECLARE(ui_font_iconfont60);
LV_FONT_DECLARE(ui_font_iconfont96);
LV_FONT_DECLARE(ui_font_iconfont32);
LV_FONT_DECLARE(ui_font_iconfont36);
LV_FONT_DECLARE(ui_font_settings28);
LV_FONT_DECLARE(ui_font_settings48);
LV_FONT_DECLARE(ui_font_settings60);
#define UI_ICON_INFO "\xEE\x98\x98"      /* U+E618 */
#define UI_ICON_LEFT "\xEE\x98\x99"      /* U+E619 */
#define UI_ICON_WARNING "\xEE\x98\x9A"   /* U+E61A */
#define UI_ICON_LANGUAGE "\xEE\x98\x9B"  /* U+E61B */
#define UI_ICON_RESTORE "\xEE\x98\x9C"   /* U+E61C */
#define UI_ICON_RIGHT "\xEE\x98\x9D"     /* U+E61D */
#define UI_ICON_CHANNEL "\xEE\x98\xA2" /* U+E622 */
#define UI_ICON_INTERACTION "\xEE\x98\xA1" /* U+E621 */
#define UI_ICON_LOCK "\xEE\x98\x96" /* U+E616 */
#define UI_ICON_UNLOCK "\xEE\x98\x97" /* U+E617 */
/* 只含 U+E605 闪电一个字形，专给充电页那个大图标用（4bpp，约 12 KB）。
   不靠 transform_scale 把 48 号面放大：非 256 的 scale 会让对象走
   LV_LAYER_TYPE_TRANSFORM（lv_obj_style.c:1089），每帧多一次离屏合成，
   而这一页还带呼吸动画。 */
LV_FONT_DECLARE(ui_font_iconfont128);

#define UI_ICON_USB         "\xEE\x98\xA5"  /* U+E625 USB */
#define UI_ICON_BLUETOOTH   "\xEE\x98\x83"  /* U+E603 蓝牙 bluetooth */
#define UI_ICON_BRIGHTNESS  "\xEE\x98\x84"  /* U+E604 亮度 bright */
#define UI_ICON_CHARGE      "\xEE\x98\x85"  /* U+E605 闪电 electric */
#define UI_ICON_POWER       "\xEE\x98\x86"  /* U+E606 关机 shutdown */
#define UI_ICON_VOLUME      "\xEE\x98\x87"  /* U+E607 音量 volume */
#define UI_ICON_VOLUME_LOW  "\xEE\x98\xA3"  /* U+E623 */
#define UI_ICON_VOLUME_MUTE "\xEE\x98\xA4"  /* U+E624 */
#define UI_ICON_BAT_MID     "\xEE\x98\x89"  /* U+E609 BatMid */
#define UI_ICON_BAT_LOW     "\xEE\x98\x8A"  /* U+E60A BatLow */
#define UI_ICON_BAT_FULL    "\xEE\x98\x8B"  /* U+E60B BatFull */
#define UI_ICON_BAT_HIGH    "\xEE\x98\x8C"  /* U+E60C BatHigh */
#define UI_ICON_WEATHER     "\xEE\x98\x8D"  /* U+E60D */
#define UI_ICON_UPGRADE     "\xEE\x98\x8E"  /* U+E60E */
#define UI_ICON_TRANSFER    "\xEE\x98\x8F"  /* U+E60F */
#define UI_ICON_APP_ADD "\xEE\x98\x9F" /* U+E61F, designer supplied */
#define UI_ICON_APP_INSTALL "\xEE\x98\x9E"  /* U+E61E */
#define UI_ICON_SEARCH      "\xEE\x98\x90"  /* U+E610 */
#define UI_ICON_SETTINGS    "\xEE\x98\x91"  /* U+E611 */
#define UI_ICON_FAILURE     "\xEE\x98\x92"  /* U+E612 */
#define UI_ICON_GAMES       "\xEE\x98\x93"  /* U+E613 */
#define UI_ICON_GALLERY     "\xEE\x98\x94"  /* U+E614 */
#define UI_ICON_SUCCESS     "\xEE\x98\x95"  /* U+E615 */

#ifdef __cplusplus
}
#endif
