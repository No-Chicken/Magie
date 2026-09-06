#include "ui_fonts.h"
#include "lv_i18n.h"

/*
 * CJK 子集字体，每个像素尺寸一份（lv_font_conv 的调用方式见根 README「字体子集与 Flash
 * 占用」）。命名只按「文字体系 + 尺寸」，不按角色：字体资源本身既不知道也不关心哪个角色在
 * 用它，那层映射完全放在下面的 s_fonts 里。每份都包含 ASCII，加上 strings.csv 实际用到的
 * 框架汉字/平假名/片假名字形；新增 App 文案按实际角色补齐，生成规则见 tools/fonts。
 */
#ifndef UI_NO_CJK_FONT
extern const lv_font_t font_cjk_36;
extern const lv_font_t font_cjk_24;
extern const lv_font_t font_cjk_18;
extern const lv_font_t font_cjk_48;
#define UI_CJK_FONT_48 (&font_cjk_48)
#define UI_CJK_FONT_36 (&font_cjk_36)
#define UI_CJK_FONT_24 (&font_cjk_24)
#define UI_CJK_FONT_18 (&font_cjk_18)
#else
#define UI_CJK_FONT_48 (&lv_font_montserrat_48)
#define UI_CJK_FONT_36 (&lv_font_montserrat_36)
#define UI_CJK_FONT_24 (&lv_font_montserrat_24)
#define UI_CJK_FONT_18 (&lv_font_montserrat_18)
#endif

/*
 * 字体资源是按「文字体系」（script）选的，不是按语言选的：几十种拉丁字母语言可以共用一份
 * 字体，中文和日文共用一份 CJK（汉字 + 假名）字体。如果直接用 lv_i18n_lang_t 作字体表的
 * 键，那么每加一门语言就要多一行，哪怕大多数语言要的是同一份资源；按 script 作键，
 * strings.csv 里不管加多少语言，这张表都还是这么小。
 *
 * 只有当某门语言真的需要一份现有 script 都覆盖不了的资源时，才在这里加一个 script（并且
 * 每个角色配一个 font_<script>_<size>.c，见根 README「字体子集与 Flash 占用」）。注意有些
 * script 不只是「换一套点阵字体」那么简单：阿拉伯文要 RTL，印地文/天城文要字形整形（见根
 * README）—— 这些不是在这里加一行就能解决的。
 */
typedef enum {
    UI_FONT_SCRIPT_DEFAULT = 0,  /*!< 拉丁字母语言，比如 en */
    UI_FONT_SCRIPT_CJK,          /*!< 中文 + 日文，共用一份汉字/假名字体 */
    UI_FONT_SCRIPT_COUNT,
} ui_font_script_t;

/* lv_i18n_lang_t（由 strings.csv 生成）里的每一门语言在这里都必须有一行 —— strings.csv
   加了语言列时记得补上。 */
static const ui_font_script_t s_lang_script[LV_I18N_LANG_COUNT] = {
    [LV_I18N_LANG_EN] = UI_FONT_SCRIPT_DEFAULT,
    [LV_I18N_LANG_ZH] = UI_FONT_SCRIPT_CJK,
    [LV_I18N_LANG_JA] = UI_FONT_SCRIPT_CJK,
};

/*
 * 字号（1.75 寸圆形 AMOLED 上的 466x466 像素，约 266 ppi，像表盘那样近距离佩戴观看）：
 * TITLE 36 / BODY 24 / CAPTION 18。字体「族」目前还是占位的 —— 默认/拉丁用 Montserrat
 * （LVGL 自带），CJK 用等线 —— 以后换掉任何一个都不必动这个文件之外的东西。每个角色的 CJK
 * line_space 相对拉丁的 0 都是负几个像素：CJK 字形是把整个 em 方框填满的，在同样的标称字号
 * 下看起来比拉丁字母更高，所以行距收紧一点，多行 CJK 文本才不会显得比同样的英文更松。
 *
 * 只有当某个页面真的需要一个新的视觉字号时，才在这里加一个角色并在下面补一行（别去发明还
 * 没人用的角色）；只有当某门语言需要现有 script 都覆盖不了的资源时，才加一列 script（见
 * 上面）。
 */
static const ui_font_variant_t s_fonts[UI_FONT_ROLE_COUNT][UI_FONT_SCRIPT_COUNT] = {
    [UI_FONT_ROLE_MENU_TITLE] = {
        [UI_FONT_SCRIPT_DEFAULT] = { .font = &lv_font_montserrat_48, .line_space = 0 },
        [UI_FONT_SCRIPT_CJK] = { .font = UI_CJK_FONT_48, .line_space = -5 },
    },
    [UI_FONT_ROLE_TITLE] = {
        [UI_FONT_SCRIPT_DEFAULT] = { .font = &lv_font_montserrat_36, .line_space = 0 },
        [UI_FONT_SCRIPT_CJK]     = { .font = UI_CJK_FONT_36,         .line_space = -4 },
    },
    [UI_FONT_ROLE_BODY] = {
        [UI_FONT_SCRIPT_DEFAULT] = { .font = &lv_font_montserrat_24, .line_space = 0 },
        [UI_FONT_SCRIPT_CJK]     = { .font = UI_CJK_FONT_24,         .line_space = -3 },
    },
    [UI_FONT_ROLE_CAPTION] = {
        [UI_FONT_SCRIPT_DEFAULT] = { .font = &lv_font_montserrat_18, .line_space = 0 },
        [UI_FONT_SCRIPT_CJK]     = { .font = UI_CJK_FONT_18,         .line_space = -2 },
    },
};

const ui_font_variant_t *ui_font_get(ui_font_role_t role)
{
    ui_font_script_t script = s_lang_script[lv_i18n_get_lang()];
    return &s_fonts[role][script];
}
