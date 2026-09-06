#include <stdio.h>
#include <stdlib.h>
#include "lvgl.h"
#include "home/ui_page_home.h"
#include "menu/ui_menu_host.h"
#include "menu/views/ui_menu_views.h"
#include "subapps/ui_subapps.h"
#include "lv_lib_sheet.h"
#include "ui_notify.h"
#include "app_bridge.h"

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); exit(1); \
} } while (0)

const app_ui_command_t *test_apps_last_command(void);
unsigned test_apps_command_count(void);

static lv_indev_t *pointer;
static lv_indev_data_t input;
static lv_obj_t *sheet;

static void tick(unsigned ms)
{
    for (unsigned i = 0; i < ms; i += 10) {
        lv_tick_inc(10);
        lv_timer_handler();
    }
}

static void read_pointer(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    *data = input;
}

static void touch(int x, int y, bool down)
{
    input.point = (lv_point_t){x, y};
    input.state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    lv_indev_read(pointer);
    tick(30);
}

static lv_obj_t *host(void)
{
    return lv_obj_get_child(lv_lib_sheet_get_bottom_content(sheet), 0);
}

static bool at_launcher(void)
{
    return ui_menu_host_active() && lv_obj_get_scroll_y(sheet) == 932 &&
           !lv_obj_has_flag(lv_obj_get_child(host(), 0), LV_OBJ_FLAG_HIDDEN);
}

static void drag(int x, int y, int dx, int dy)
{
    touch(x, y, true);
    for (int i = 1; i <= 8; ++i) touch(x + dx * i / 8, y + dy * i / 8, true);
    touch(x + dx, y + dy, false);
    tick(650);
}

static void open_app(app_id_t id)
{
    CHECK(at_launcher());
    CHECK(ui_menu_host_push(ui_subapps_entry(id)) == ESP_OK);
    tick(100);
    CHECK(lv_obj_has_flag(lv_obj_get_child(host(), 0), LV_OBJ_FLAG_HIDDEN));
    CHECK(!lv_obj_has_flag(lv_obj_get_child(host(), -1), LV_OBJ_FLAG_HIDDEN));
}

static lv_obj_t *find_roller(lv_obj_t *obj)
{
    if (lv_obj_check_type(obj, &lv_roller_class)) return obj;
    for (unsigned i = 0; i < lv_obj_get_child_count(obj); ++i) {
        lv_obj_t *found = find_roller(lv_obj_get_child(obj, i));
        if (found) return found;
    }
    return NULL;
}

static void open_editor(app_ui_msg_t *state)
{
    open_app(APP_ID_POMODORO);
    ui_subapps_state(state);
    touch(233, 205, true);
    touch(233, 205, false);
    ++state->sequence;
    ui_subapps_state(state);
    tick(100);
    CHECK(find_roller(host()));
}

void test_subapp_navigation(void)
{
    lv_obj_t *screen = lv_screen_active();
    pointer = lv_indev_create();
    lv_indev_set_type(pointer, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(pointer, read_pointer);
    lv_indev_set_mode(pointer, LV_INDEV_MODE_EVENT);
    /* Match ui_input.c: hardware does not supply LV_EVENT_GESTURE. */
    lv_indev_set_gesture_min_velocity(pointer, 255);
    ui_page_home.build(screen);
    sheet = lv_obj_get_child(screen, 0);
    lv_lib_sheet_set_position(sheet, LV_LIB_SHEET_POS_BOTTOM, false);
    tick(100);

    const app_id_t apps[] = {APP_ID_WEATHER, APP_ID_POMODORO, APP_ID_CODEX_USAGE};
    for (unsigned i = 0; i < sizeof(apps) / sizeof(apps[0]); ++i) {
        open_app(apps[i]);
        /* A stationary long touch must no longer exit an app. */
        touch(65, 180, true); tick(1800); touch(65, 180, false);
        CHECK(!at_launcher() && lv_obj_get_scroll_y(sheet) == 932);
        drag(65, 320, 0, -140);
        CHECK(at_launcher());
        /* Next independent gesture can close the Launcher normally. */
        drag(233, 25, 0, 320);
        CHECK(lv_lib_sheet_is_home(sheet));
        lv_lib_sheet_set_position(sheet, LV_LIB_SHEET_POS_BOTTOM, false);
        tick(100);

        open_app(apps[i]);
        touch(65, 320, true);
        touch(65, 250, true);
        CHECK(at_launcher());
        for (int y = 230; y >= 70; y -= 20) touch(65, y, true);
        tick(1200);
        CHECK(at_launcher());
        touch(65, 70, false); tick(400);
        CHECK(at_launcher());
    }

    open_app(APP_ID_CODEX_USAGE);
    drag(65, 220, 0, 80);
    CHECK(!at_launcher() && lv_obj_get_scroll_y(sheet) == 932);
    drag(65, 180, 0, -24);
    CHECK(!at_launcher() && lv_obj_get_scroll_y(sheet) == 932);
    unsigned before = test_apps_command_count();
    drag(330, 233, -190, 0);
    CHECK(test_apps_command_count() == before + 1);
    CHECK(test_apps_last_command()->type == APP_UI_CMD_CODEX_USAGE_NEXT_PAGE);
    CHECK(!at_launcher() && lv_obj_get_scroll_y(sheet) == 932);
    before = test_apps_command_count();
    drag(140, 233, 190, 0);
    CHECK(test_apps_command_count() == before + 1);
    CHECK(test_apps_last_command()->type == APP_UI_CMD_CODEX_USAGE_PREVIOUS_PAGE);
    drag(65, 320, 0, -140); CHECK(at_launcher());

    app_ui_msg_t state = APP_UI_MSG_INITIALIZER(APP_ID_POMODORO, APP_UI_STATE_POMODORO);
    state.sequence = 100;
    state.payload.pomodoro.duration_seconds = 1500;
    state.payload.pomodoro.remaining_seconds = 1500;
    open_editor(&state);
    lv_obj_t *roller = find_roller(host());
    CHECK(!lv_obj_has_state(roller, LV_STATE_DISABLED));
    lv_area_t area;
    lv_obj_get_coords(roller, &area);
    int x = (area.x1 + area.x2) / 2, y = (area.y1 + area.y2) / 2;
    unsigned selected = lv_roller_get_selected(roller);
    drag(x, y, 0, 50);
    CHECK(find_roller(host()) == roller && lv_roller_get_selected(roller) != selected);
    CHECK(lv_obj_get_scroll_y(sheet) == 932);
    selected = lv_roller_get_selected(roller);
    drag(x, y, 0, -50);
    CHECK(find_roller(host()) == roller && lv_roller_get_selected(roller) != selected);
    CHECK(lv_obj_get_scroll_y(sheet) == 932);
    ui_page_home.on_notify(UI_NOTIFY_KEY_SHORT, NULL); tick(100);
    CHECK(!find_roller(host()) && !at_launcher()); /* KEY keeps its local stack. */
    ui_page_home.on_notify(UI_NOTIFY_KEY_SHORT, NULL); tick(100);
    CHECK(at_launcher());

    open_editor(&state);
    drag(45, 320, 0, -180);
    CHECK(at_launcher() && !ui_menu_host_back()); /* Swipe clears the whole editor stack. */
    CHECK(ui_menu_host_push(&ui_menu_settings_view) == ESP_OK);
    tick(100);
    drag(45, 320, 0, -180); CHECK(at_launcher());
    CHECK(ui_menu_host_push(&ui_menu_games_view) == ESP_OK);
    tick(100);
    drag(45, 320, 0, -180); CHECK(at_launcher());

    ui_page_home.destroy();
    lv_obj_clean(screen);
    lv_indev_delete(pointer);
    pointer = NULL;
    tick(100);
    puts("PASS real pointer upward app return, downward rejection, release isolation, roller edits, Codex paging and KEY hierarchy");
}
