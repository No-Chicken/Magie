#include "subapps/ui_subapps.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "subapps/pomodoro/ui_menu_pomodoro.h"
#include "ui_helpers.h"
#include "ui_notify.h"

static lv_obj_t *pomo_label(lv_obj_t *p, const char *text)
{
    if (lv_obj_check_type(p, &lv_label_class) &&
        strcmp(lv_label_get_text(p), text) == 0) return p;
    for (uint32_t i = 0; i < lv_obj_get_child_count(p); ++i) {
        lv_obj_t *found = pomo_label(lv_obj_get_child(p, i), text);
        if (found) return found;
    }
    return NULL;
}

static lv_obj_t *pomo_ring(lv_obj_t *p)
{
    if (lv_obj_check_type(p, &lv_arc_class) && lv_obj_get_width(p) == 232)
        return p;
    for (uint32_t i = 0; i < lv_obj_get_child_count(p); ++i) {
        lv_obj_t *found = pomo_ring(lv_obj_get_child(p, i));
        if (found) return found;
    }
    return NULL;
}

/* Runs in the existing real LVGL harness, with its AppBridge command stub. */
static unsigned invalidations;
static void invalidated(lv_event_t *event)
{
    (void)event;
    ++invalidations;
}

void test_pomodoro_visual(void (*capture)(const char *))
{
    lv_i18n_init(LV_I18N_LANG_EN);
    lv_obj_t *p = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(p);
    lv_obj_set_size(p, 466, 466);
    assert(ui_menu_host_create(p, NULL) == ESP_OK);
    ui_menu_host_set_active(true);
    assert(ui_menu_host_push(&ui_menu_pomodoro_view) == ESP_OK);
    app_ui_msg_t state = APP_UI_MSG_INITIALIZER(APP_ID_POMODORO, APP_UI_STATE_POMODORO);
    state.payload.pomodoro.duration_seconds = 1500;
    state.payload.pomodoro.remaining_seconds = 1500;
    state.payload.pomodoro.focus_ordinal = 1;
    ui_subapps_state(&state);
    lv_obj_update_layout(p);
    lv_obj_t *ring = pomo_ring(p);
    assert(ring && lv_obj_get_height(ring) == 232);
    assert(lv_obj_get_style_arc_width(ring, LV_PART_INDICATOR) == 14);
    assert(lv_color_to_u32(lv_obj_get_style_arc_color(ring, LV_PART_INDICATOR)) ==
           lv_color_to_u32(lv_color_white()));
    lv_obj_t *timer = pomo_label(p, "25:00");
    assert(timer && lv_obj_get_style_text_font(timer, 0) ==
           ui_font_get(UI_FONT_ROLE_MENU_TITLE)->font);
    assert(lv_obj_get_style_text_line_space(timer, 0) ==
           ui_font_get(UI_FONT_ROLE_MENU_TITLE)->line_space);
    assert(!pomo_label(p, "Focus task"));
    assert(lv_color_to_u32(lv_obj_get_style_text_color(timer, 0)) ==
           lv_color_to_u32(lv_color_black()));
    assert(pomo_label(p, "Start"));
    capture("build/ui_tests/pomodoro_visual_focus.bmp");
    lv_display_t *display = lv_display_get_default();
    lv_display_add_event_cb(display, invalidated, LV_EVENT_INVALIDATE_AREA, NULL);
    invalidations = 0;
    for (unsigned tick = 0; tick < 50; ++tick) {
        ++state.sequence;
        ui_subapps_state(&state);
    }
    assert(invalidations == 0); /* Unchanged snapshots must not dirty the screen. */
    lv_display_remove_event_cb_with_user_data(display, invalidated, NULL);
    state.sequence++;
    state.payload.pomodoro.phase = 1;
    state.payload.pomodoro.running = 1;
    state.payload.pomodoro.remaining_seconds = 750;
    ui_subapps_state(&state);
    assert(pomo_label(p, "12:30") && pomo_label(p, "Pause"));
    assert(lv_color_to_u32(lv_obj_get_style_arc_color(ring, LV_PART_INDICATOR)) ==
           lv_color_to_u32(lv_color_white()));
    lv_tick_inc(200); lv_timer_handler();
    assert(lv_arc_get_value(ring) == 50);
    capture("build/ui_tests/pomodoro_visual_break.bmp");
    state.sequence++;
    state.payload.pomodoro.remaining_seconds = 600;
    ui_subapps_state(&state);
    assert(lv_anim_get(ring, NULL));
    state.sequence++;
    state.payload.pomodoro.running = 0;
    ui_subapps_state(&state); /* Pause while the same-target tween is running. */
    assert(!lv_anim_get(ring, NULL));
    assert(lv_arc_get_value(ring) == 40);
    state.sequence++;
    state.payload.pomodoro.running = 1;
    state.payload.pomodoro.remaining_seconds = 750;
    ui_subapps_state(&state);
    for (unsigned lang = 0; lang < LV_I18N_LANG_COUNT; ++lang) {
        lv_i18n_init((lv_i18n_lang_t)lang);
        ui_menu_host_notify(UI_NOTIFY_LANG_CHANGED, NULL);
        timer = pomo_label(p, "12:30");
        assert(timer && lv_obj_get_style_text_font(timer, 0) ==
               ui_font_get(UI_FONT_ROLE_MENU_TITLE)->font);
        assert(lv_obj_get_style_text_line_space(timer, 0) ==
               ui_font_get(UI_FONT_ROLE_MENU_TITLE)->line_space);
        lv_obj_t *pause = pomo_label(p, lv_i18n_get(LV_I18N_APPS_PAUSE));
        assert(pause && lv_obj_get_style_text_font(pause, 0) ==
               ui_font_get(UI_FONT_ROLE_BODY)->font);
        assert(lv_obj_get_style_text_line_space(pause, 0) ==
               ui_font_get(UI_FONT_ROLE_BODY)->line_space);
        char ordinal[64];
        snprintf(ordinal, sizeof(ordinal), lv_i18n_get(LV_I18N_APPS_POMODORO_SESSION), 1U);
        assert(pomo_label(p, ordinal));
    }
    state.sequence++;
    state.payload.pomodoro.remaining_seconds = 300;
    ui_subapps_state(&state); /* Leave while ring animation is active. */
    assert(ui_menu_host_back());
    ui_subapps_state(&state);
    lv_tick_inc(200); lv_timer_handler();
    assert(ui_menu_host_push(&ui_menu_pomodoro_view) == ESP_OK);
    ui_subapps_state(&state);
    assert(pomo_label(p, "05:00"));
    ui_menu_host_destroy(); /* View widgets retained by Host for screen animation. */
    ui_subapps_state(&state);
    lv_tick_inc(200); lv_timer_handler();
    ui_menu_host_destroy();
    lv_obj_delete(p);
    puts("PASS monochrome Pomodoro dial, main font, phases, KEY and animation teardown");
}
