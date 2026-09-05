#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lvgl.h"
#include "lv_i18n.h"
#include "ui_helpers.h"
#include "ui_input.h"
#include "system/ui_page_shutdown.h"
#include "system/ui_page_charge.h"

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); \
    exit(1); \
} } while (0)

/* 主机不能断电，任何非拖动路径意外调用关机都必须让回归失败。 */
void svc_power_off(void) { CHECK(!"unexpected power off"); }

static void snapshot(lv_obj_t *screen, const char *path)
{
    lv_draw_buf_t *buf = lv_snapshot_take(screen, LV_COLOR_FORMAT_RGB888);
    CHECK(buf);
    uint32_t width = buf->header.w, height = buf->header.h;
    uint32_t stride = (width * 3 + 3) & ~3u;
    uint32_t size = 54 + height * stride;
    uint8_t header[54] = {'B', 'M'};
    memcpy(header + 2, &size, 4);
    header[10] = 54; header[14] = 40;
    memcpy(header + 18, &width, 4); memcpy(header + 22, &height, 4);
    header[26] = 1; header[28] = 24;
    FILE *file = fopen(path, "wb");
    CHECK(file);
    CHECK(fwrite(header, 1, 54, file) == 54);
    uint8_t padding[3] = {0};
    for (int y = (int)height - 1; y >= 0; y--) {
        CHECK(fwrite(buf->data + y * buf->header.stride, 1, width * 3, file) == width * 3);
        CHECK(fwrite(padding, 1, stride - width * 3, file) == stride - width * 3);
    }
    fclose(file);
    lv_draw_buf_destroy(buf);
}

static void check_shutdown_hint(lv_obj_t *screen)
{
    lv_obj_update_layout(screen);
    lv_obj_t *track = lv_obj_get_child(screen, 0);
    lv_obj_t *hint = lv_obj_get_child(track, 0);
    lv_obj_t *knob = lv_obj_get_child(track, 1);
    lv_area_t hint_area, knob_area, track_area;
    lv_obj_get_coords(hint, &hint_area);
    lv_obj_get_coords(knob, &knob_area);
    lv_obj_get_coords(track, &track_area);
    CHECK(lv_obj_get_style_text_align(hint, 0) == LV_TEXT_ALIGN_CENTER);
    CHECK(hint_area.x1 > knob_area.x2);
    CHECK(hint_area.x2 < track_area.x2);
    CHECK(abs((hint_area.y1 + hint_area.y2) -
              (track_area.y1 + track_area.y2)) <= 1);
    CHECK(lv_obj_get_height(hint) < lv_obj_get_height(track));
    if (lv_i18n_get_lang() == LV_I18N_LANG_EN) {
        const lv_font_t *font = lv_obj_get_style_text_font(hint, 0);
        CHECK(lv_obj_get_height(hint) == lv_font_get_line_height(font));
    }
}

void test_system_pages(void)
{
    lv_i18n_lang_t saved = lv_i18n_get_lang();
    lv_obj_t *screen = lv_obj_create(NULL);
    lv_i18n_set_lang(LV_I18N_LANG_EN);
    ui_page_shutdown.build(screen);
    check_shutdown_hint(screen);
    snapshot(screen, "build/ui_tests/shutdown_en.bmp");
    lv_i18n_set_lang(LV_I18N_LANG_ZH);
    ui_page_shutdown.on_notify(UI_NOTIFY_LANG_CHANGED, NULL);
    CHECK(strcmp(lv_label_get_text(lv_obj_get_child(lv_obj_get_child(screen, 0), 0)),
                 _(LV_I18N_SLIDE_TO_POWER_OFF)) == 0);
    check_shutdown_hint(screen);
    snapshot(screen, "build/ui_tests/shutdown_zh.bmp");
    lv_i18n_set_lang(LV_I18N_LANG_JA);
    ui_page_shutdown.on_notify(UI_NOTIFY_LANG_CHANGED, NULL);
    check_shutdown_hint(screen);
    ui_page_shutdown.destroy();
    ui_page_shutdown.on_notify(UI_NOTIFY_LANG_CHANGED, NULL); /* 销毁后安全空操作。 */
    lv_obj_delete(screen);
    lv_i18n_set_lang(saved);
    puts("PASS shutdown hint stays centered beside knob across EN/ZH/JA");
}

static void settle(void)
{
    for (int i = 0; i < 40; i++) {
        lv_tick_inc(10);
        lv_timer_handler();
    }
}

static void blank_build(lv_obj_t *screen) { ui_style_screen(screen); }
static const lv_lib_pm_page_t test_home = {.name="home", .build=blank_build};
static const lv_lib_pm_page_t test_settings = {.name="settings", .build=blank_build};
static const lv_lib_pm_page_t test_deep = {.name="deep", .build=blank_build};

/* 使用生产页面管理器和充电页，仅省去无关 Home / Settings 的内容。 */
void test_charge_navigation(void)
{
    lv_lib_pm_init();
    CHECK(lv_lib_pm_register(&test_home) == ESP_OK);
    CHECK(lv_lib_pm_register(&test_settings) == ESP_OK);
    CHECK(lv_lib_pm_register(&test_deep) == ESP_OK);
    CHECK(lv_lib_pm_register(&ui_page_charge) == ESP_OK);
    CHECK(lv_lib_pm_goto("home") == ESP_OK); settle();
    CHECK(lv_lib_pm_push("settings") == ESP_OK); settle();
    CHECK(lv_lib_pm_push("deep") == ESP_OK); settle();

    CHECK(ui_page_charge_enter(true) == ESP_OK);
    ui_input_key(UI_NOTIFY_KEY_SHORT); /* screen 加载中不能把按键交给新页。 */
    CHECK(strcmp(lv_lib_pm_current(), "charge") == 0);
    settle();
    CHECK(ui_page_charge_enter(false) == ESP_OK); /* 重复广播不覆盖 idle。 */
    ui_input_key(UI_NOTIFY_KEY_LONG);
    ui_input_key(UI_NOTIFY_KEY_DOUBLE);
    CHECK(strcmp(lv_lib_pm_current(), "charge") == 0);
    ui_input_key(UI_NOTIFY_KEY_SHORT); settle();
    CHECK(strcmp(lv_lib_pm_current(), "home") == 0);
    CHECK(!lv_lib_pm_can_pop());
    lv_lib_pm_pop();
    CHECK(strcmp(lv_lib_pm_current(), "home") == 0);

    CHECK(lv_lib_pm_push("settings") == ESP_OK); settle();
    CHECK(ui_page_charge_enter(false) == ESP_OK); settle();
    CHECK(ui_page_charge_enter(true) == ESP_OK); /* 重复广播不覆盖插线。 */
    ui_page_charge_back(LV_LIB_PM_DIR_RIGHT); settle();
    CHECK(strcmp(lv_lib_pm_current(), "settings") == 0);
    CHECK(lv_lib_pm_can_pop());
    ui_page_charge_back(LV_LIB_PM_DIR_AUTO);
    CHECK(strcmp(lv_lib_pm_current(), "settings") == 0);
    ui_input_key(UI_NOTIFY_KEY_SHORT); settle();
    CHECK(strcmp(lv_lib_pm_current(), "home") == 0);
    CHECK(!lv_lib_pm_can_pop());

    /* 无来源的充电页（恢复 / 调试入口）仍有 Home 兜底。 */
    CHECK(lv_lib_pm_goto("charge") == ESP_OK); settle();
    ui_page_charge_back(LV_LIB_PM_DIR_AUTO); settle();
    CHECK(strcmp(lv_lib_pm_current(), "home") == 0);
    CHECK(!lv_lib_pm_can_pop());
    puts("PASS idle charge clears deep history; insertion charge preserves return; duplicate entry is inert");
}
