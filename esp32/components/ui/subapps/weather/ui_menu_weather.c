#include "ui_menu_weather.h"
#include "app_bridge.h"
#include "ui_notify.h"
#include "ui_helpers.h"
#include <stdio.h>
#include <string.h>

#define ICON_SIZE 80
#define ICON_TRANSITION_MS 180

typedef struct {
    lv_obj_t *root, *scene, *icon, *outgoing;
    lv_obj_t *title, *name, *temperature, *description, *metric, *demo;
    app_ui_weather_state_t state;
    uint32_t sequence;
    uint8_t condition;
    bool has_state, icon_ready, opened;
} weather_view_t;

static weather_view_t *s_view;
static const lv_color_t icon_color = LV_COLOR_MAKE(0xff, 0xff, 0xff);

static lv_obj_t *shape(lv_obj_t *parent, int x, int y, int w, int h,
                       int radius, int border)
{
    lv_obj_t *object = lv_obj_create(parent);
    if (!object) return NULL;
    lv_obj_remove_style_all(object);
    lv_obj_set_pos(object, x, y);
    lv_obj_set_size(object, w, h);
    lv_obj_set_style_radius(object, radius, 0);
    lv_obj_set_style_bg_opa(object, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(object, border, 0);
    lv_obj_set_style_border_color(object, icon_color, 0);
    lv_obj_remove_flag(object, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return object;
}

static lv_obj_t *stroke(lv_obj_t *parent, const lv_point_precise_t *points,
                        uint32_t count, int width)
{
    lv_obj_t *line = lv_line_create(parent);
    if (!line) return NULL;
    lv_line_set_points(line, points, count);
    lv_obj_set_style_line_width(line, width, 0);
    lv_obj_set_style_line_color(line, icon_color, 0);
    lv_obj_set_style_line_rounded(line, true, 0);
    lv_obj_remove_flag(line, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return line;
}

static void add_sun(lv_obj_t *icon, int cx, int cy, bool rays)
{
    (void)shape(icon, cx - 14, cy - 14, 28, 28, LV_RADIUS_CIRCLE, 4);
    if (!rays) return;
    static const lv_point_precise_t lines[][2] = {
        {{40, 3}, {40, 13}}, {{40, 67}, {40, 77}},
        {{3, 40}, {13, 40}}, {{67, 40}, {77, 40}},
        {{14, 14}, {21, 21}}, {{59, 59}, {66, 66}},
        {{14, 66}, {21, 59}}, {{59, 21}, {66, 14}},
    };
    for (unsigned i = 0; i < 8; ++i) (void)stroke(icon, lines[i], 2, 4);
}

static void add_cloud(lv_obj_t *icon, int y)
{
    lv_obj_t *parts[] = {
        shape(icon, 10, y + 23, 60, 22, 11, 0),
        shape(icon, 22, y + 10, 30, 30, LV_RADIUS_CIRCLE, 0),
        shape(icon, 45, y + 18, 24, 24, LV_RADIUS_CIRCLE, 0),
    };
    for (unsigned i = 0; i < 3; ++i) {
        if (parts[i]) {
            lv_obj_set_style_bg_opa(parts[i], LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(parts[i], icon_color, 0);
        }
    }
}

static lv_obj_t *build_icon(lv_obj_t *scene, uint8_t condition)
{
    lv_obj_t *icon = lv_obj_create(scene);
    if (!icon) return NULL;
    lv_obj_remove_style_all(icon);
    lv_obj_set_size(icon, ICON_SIZE, ICON_SIZE);
    lv_obj_align(icon, LV_ALIGN_CENTER, 0, 0);
    lv_obj_remove_flag(icon, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    static const lv_point_precise_t rain[][2] = {
        {{24, 55}, {20, 70}}, {{40, 55}, {36, 70}}, {{56, 55}, {52, 70}},
    };
    static const lv_point_precise_t bolt[] = {{44, 48}, {34, 63}, {44, 63}, {35, 77}};
    static const lv_point_precise_t fog[][2] = {
        {{9, 25}, {63, 25}}, {{18, 40}, {72, 40}}, {{9, 55}, {63, 55}},
    };
    static const lv_point_precise_t snow[][2] = {
        {{24, 56}, {24, 72}}, {{16, 64}, {32, 64}},
        {{48, 56}, {48, 72}}, {{40, 64}, {56, 64}},
    };
    switch (condition) {
    case 0: add_sun(icon, 40, 40, true); break;
    case 1: add_sun(icon, 30, 28, false); add_cloud(icon, 18); break;
    case 2: add_cloud(icon, 10); break;
    case 3: add_cloud(icon, 0); for (unsigned i = 0; i < 3; ++i) (void)stroke(icon, rain[i], 2, 4); break;
    case 4: add_cloud(icon, -2); (void)stroke(icon, bolt, 4, 5); break;
    case 5: add_cloud(icon, -3); for (unsigned i = 0; i < 4; ++i) (void)stroke(icon, snow[i], 2, 3); break;
    case 6: for (unsigned i = 0; i < 3; ++i) (void)stroke(icon, fog[i], 2, 4); break;
    default: {
        (void)shape(icon, 11, 11, 58, 58, LV_RADIUS_CIRCLE, 4);
        lv_obj_t *mark = ui_label(icon, "?");
        if (mark) { ui_apply_font(mark, UI_FONT_ROLE_TITLE); lv_obj_center(mark); }
        break;
    }
    }
    return icon;
}

static void animate_y(void *object, int32_t value) { lv_obj_set_style_translate_y(object, value, 0); }
static void animate_opa(void *object, int32_t value) { lv_obj_set_style_opa(object, (lv_opa_t)value, 0); }

static void delete_finished(lv_anim_t *animation)
{
    lv_obj_t *object = animation->var;
    if (lv_obj_is_valid(object)) lv_obj_delete(object);
}

static void icon_deleted(lv_event_t *event)
{
    weather_view_t *view = lv_event_get_user_data(event);
    lv_obj_t *object = lv_event_get_target_obj(event);
    if (view->outgoing == object) view->outgoing = NULL;
    if (view->icon == object) view->icon = NULL;
}

static void start_transition(lv_obj_t *object, lv_anim_exec_xcb_t callback,
                             int32_t from, int32_t to, lv_anim_completed_cb_t completed)
{
    lv_anim_t animation;
    lv_anim_init(&animation);
    lv_anim_set_var(&animation, object);
    lv_anim_set_exec_cb(&animation, callback);
    lv_anim_set_values(&animation, from, to);
    lv_anim_set_duration(&animation, ICON_TRANSITION_MS);
    lv_anim_set_path_cb(&animation, lv_anim_path_ease_out);
    if (completed) lv_anim_set_completed_cb(&animation, completed);
    (void)lv_anim_start(&animation);
}

static void clear_icons(weather_view_t *view)
{
    for (uint32_t i = 0; i < lv_obj_get_child_count(view->scene); ++i)
        (void)lv_anim_delete(lv_obj_get_child(view->scene, i), NULL);
    lv_obj_clean(view->scene);
    view->icon = NULL;
    view->outgoing = NULL;
    view->icon_ready = false;
}

static void switch_icon(weather_view_t *view, uint8_t condition)
{
    if (view->outgoing && lv_obj_is_valid(view->outgoing)) clear_icons(view);
    else view->outgoing = NULL;
    lv_obj_t *next = build_icon(view->scene, condition);
    if (!next) return;
    lv_obj_add_event_cb(next, icon_deleted, LV_EVENT_DELETE, view);
    view->outgoing = view->icon;
    view->icon = next;
    view->condition = condition;
    view->icon_ready = true;
    start_transition(next, animate_y, 8, 0, NULL);
    start_transition(next, animate_opa, LV_OPA_TRANSP, LV_OPA_COVER, NULL);
    if (view->outgoing) start_transition(view->outgoing, animate_opa, LV_OPA_COVER,
                                         LV_OPA_TRANSP, delete_finished);
}

static void deleted(lv_event_t *event)
{
    weather_view_t *view = lv_event_get_user_data(event);
    clear_icons(view);
    if (s_view == view) s_view = NULL;
    lv_free(view);
}

static void fonts(weather_view_t *view)
{
    ui_apply_font(view->title, UI_FONT_ROLE_TITLE);
    ui_apply_font(view->name, UI_FONT_ROLE_CAPTION);
    ui_apply_font(view->temperature, UI_FONT_ROLE_MENU_TITLE);
    ui_apply_font(view->description, UI_FONT_ROLE_CAPTION);
    ui_apply_font(view->metric, UI_FONT_ROLE_CAPTION);
    ui_apply_font(view->demo, UI_FONT_ROLE_CAPTION);
}

static void set_text(lv_obj_t *label, const char *text)
{
    if (strcmp(lv_label_get_text(label), text) != 0) lv_label_set_text(label, text);
}

static void render(weather_view_t *view)
{
    const app_ui_weather_state_t *state = &view->state;
    bool ready = view->has_state && state->status == APP_UI_WEATHER_STATUS_READY;
    uint8_t condition = state->condition < 8U ? state->condition : 7U;
    if (ready && (!view->icon_ready || view->condition != condition)) switch_icon(view, condition);
    else if (!ready && view->icon_ready) clear_icons(view);

    const char *name = !view->has_state ? lv_i18n_get(LV_I18N_APPS_LOADING) :
                       !ready ? lv_i18n_get(LV_I18N_APPS_UNAVAILABLE) : state->name;
    set_text(view->name, name);
    lv_obj_align(view->name, ready ? LV_ALIGN_TOP_MID : LV_ALIGN_CENTER, 0, ready ? 113 : 0);
    char temperature[16];
    snprintf(temperature, sizeof(temperature), "%d°", (int)state->temperature_c);
    set_text(view->temperature, ready ? temperature : "");
    set_text(view->description, ready ? state->description : "");
    set_text(view->metric, ready ? state->metric : "");
}

void ui_menu_weather_state(const app_ui_msg_t *message)
{
    weather_view_t *view = s_view;
    if (!view || !ui_menu_host_active() || !message ||
        message->version != APP_UI_MSG_VERSION || message->size != sizeof(*message) ||
        message->app_id != APP_ID_WEATHER || message->type != APP_UI_STATE_WEATHER ||
        (view->has_state && (int32_t)(message->sequence - view->sequence) < 0)) return;
    view->state = message->payload.weather;
    view->state.name[sizeof(view->state.name) - 1] = '\0';
    view->state.description[sizeof(view->state.description) - 1] = '\0';
    view->state.metric[sizeof(view->state.metric) - 1] = '\0';
    view->sequence = message->sequence;
    view->has_state = true;
    render(view);
}

static esp_err_t send(app_ui_command_type_t type)
{
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(APP_ID_WEATHER, type);
    command.payload.open_app.app_id = APP_ID_WEATHER;
    return app_ui_command_post(&command);
}

static lv_obj_t *label(lv_obj_t *parent, int width, int y, uint32_t color)
{
    lv_obj_t *object = ui_label(parent, "");
    if (!object) return NULL;
    lv_obj_set_width(object, width);
    lv_label_set_long_mode(object, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(object, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(object, lv_color_hex(color), 0);
    lv_obj_align(object, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_remove_flag(object, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return object;
}

static esp_err_t build(lv_obj_t *parent)
{
    if (!parent || s_view) return ESP_ERR_INVALID_STATE;
    weather_view_t *view = lv_malloc(sizeof(*view));
    if (!view) return ESP_ERR_NO_MEM;
    memset(view, 0, sizeof(*view));
    view->root = parent;
    ui_style_screen(parent);
    lv_obj_set_style_bg_color(parent, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(parent, LV_OPA_COVER, 0);
    view->scene = lv_obj_create(parent);
    if (!view->scene) { lv_free(view); return ESP_ERR_NO_MEM; }
    lv_obj_remove_style_all(view->scene);
    lv_obj_set_size(view->scene, ICON_SIZE, ICON_SIZE);
    lv_obj_align(view->scene, LV_ALIGN_TOP_MID, 0, 167);
    lv_obj_remove_flag(view->scene, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(parent, deleted, LV_EVENT_DELETE, view);
    s_view = view;
    view->title = label(parent, 330, 60, 0xFFFFFF);
    view->name = label(parent, 330, 113, 0xA6A6A6);
    view->temperature = label(parent, 330, 272, 0xFFFFFF);
    view->metric = label(parent, 300, 341, 0xA6A6A6);
    view->description = label(parent, 330, 365, 0xA6A6A6);
    view->demo = label(parent, 240, 391, 0xA6A6A6);
    if (!view->title || !view->name || !view->temperature || !view->description || !view->metric || !view->demo) return ESP_ERR_NO_MEM;
    ui_i18n_tag(view->title, LV_I18N_MENU_WEATHER, UI_FONT_ROLE_TITLE);
    ui_i18n_tag(view->demo, LV_I18N_APPS_DEMO, UI_FONT_ROLE_CAPTION);
    ui_retranslate(view->root);
    fonts(view);
    render(view);
    esp_err_t result = send(APP_UI_CMD_OPEN_APP);
    if (result == ESP_OK) { view->opened = true; result = send(APP_UI_CMD_REQUEST_STATE); }
    if (result != ESP_OK) { view->has_state = true; view->state.status = APP_UI_WEATHER_STATUS_ERROR; render(view); }
    return ESP_OK;
}

static void destroy(void)
{
    weather_view_t *view = s_view;
    if (!view) return;
    for (uint32_t i = 0; i < lv_obj_get_child_count(view->scene); ++i)
        (void)lv_anim_delete(lv_obj_get_child(view->scene, i), NULL);
    if (view->opened) (void)send(APP_UI_CMD_CLOSE_APP);
    s_view = NULL;
}

static void notify(int id, const void *data)
{
    (void)data;
    if (s_view && id == UI_NOTIFY_LANG_CHANGED) { ui_retranslate(s_view->root); fonts(s_view); render(s_view); }
}

const ui_menu_view_t ui_menu_weather_view = { .build = build, .destroy = destroy, .notify = notify };
