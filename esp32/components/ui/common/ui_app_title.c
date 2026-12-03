#include "ui_app_title.h"
#include "apps/ui_app_font.h"
#include "svc_apps.h"
#include "ui_helpers.h"
#include "src/misc/lv_text_private.h"
#include <stdio.h>
#include <string.h>

typedef struct {
    lv_obj_t *label;
    lv_timer_t *timer;
    svc_apps_title_font_t *request;
    ui_app_fonts_t fonts;
    lv_font_t title_font;
    tinyrt_package_id_t id;
    ui_font_role_t role;
    char title[64], fallback[64];
    const char *suffix;
    unsigned retries;
} title_binding_t;

static bool covers_title(const lv_font_t *font, const char *text)
{
    uint32_t at = 0;
    while (text[at]) {
        uint32_t cp = lv_text_encoded_next(text, &at);
        lv_font_glyph_dsc_t glyph;
        if (!cp || !lv_font_get_glyph_dsc(font, &glyph, cp, 0) || glyph.is_placeholder) return false;
    }
    return true;
}

static void display(lv_obj_t *label, const lv_font_t *font, const char *title,
                    const char *fallback, const char *app_id, const char *suffix, bool font_pending)
{
    if (fallback && *fallback && !covers_title(font, title)) {
        /* 包字体仍在读取时，等目标语言的字形就绪再显示标题。 */
        if (font_pending) {
            lv_label_set_text(label, "");
            return;
        }
        title = !app_id || covers_title(font, fallback) ? fallback : app_id;
    }
    lv_obj_set_style_text_font(label, font, 0);
    if (suffix) lv_label_set_text_fmt(label, "%s · %s", title, suffix);
    else lv_label_set_text(label, title);
}

/* The package's 28 px title face is drawn as is. Only the line metrics come from
 * the role font (28 px menu item), so titles share the baseline of "Add app". */
static void display_binding(title_binding_t *binding)
{
    const lv_font_t *system = ui_font_get(binding->role)->font;
    const lv_font_t *packaged = ui_app_fonts_find(&binding->fonts, UI_APP_TITLE_FAMILY, UI_APP_TITLE_PX);
    const lv_font_t *font = system;
    if (packaged) {
        binding->title_font = *packaged;
        binding->title_font.line_height = system->line_height;
        binding->title_font.base_line = system->base_line;
        binding->title_font.fallback = system;
        font = &binding->title_font;
    }
    display(binding->label, font, binding->title, binding->fallback, binding->id.app_id,
            binding->suffix, binding->timer != NULL);
}

static void release_binding(title_binding_t *binding)
{
    if (binding->timer) lv_timer_delete(binding->timer);
    if (binding->request) svc_apps_title_font_release(binding->request);
    lv_free(binding);
}

static void label_deleted(lv_event_t *e)
{
    release_binding(lv_event_get_user_data(e));
}

static title_binding_t *binding_for(lv_obj_t *label)
{
    for (uint32_t i = 0; i < lv_obj_get_event_count(label); ++i) {
        lv_event_dsc_t *event = lv_obj_get_event_dsc(label, i);
        if (lv_event_dsc_get_cb(event) == label_deleted)
            return lv_event_dsc_get_user_data(event);
    }
    return NULL;
}

static void poll_font(title_binding_t *binding)
{
    if (!binding->request)
        binding->request = svc_apps_title_font_request(&binding->id);
    if (!binding->request && ++binding->retries < 4) return;
    if (binding->request) {
        const app_font_t *font = NULL;
        bool pending = false;
        if (svc_apps_title_font_status_get(binding->request, &pending, &font) == ESP_OK) {
            if (pending) return;
            if (font) ui_app_fonts_init(&binding->fonts, font);
        }
    }
    lv_timer_delete(binding->timer);
    binding->timer = NULL;
}

static void font_ready(lv_timer_t *timer)
{
    title_binding_t *binding = lv_timer_get_user_data(timer);
    poll_font(binding);
    if (!binding->timer) display_binding(binding);
}

void ui_app_title_set(lv_obj_t *label, const tinyrt_package_id_t *id,
                      const char *title, const char *fallback, const char *suffix,
                      ui_font_role_t role)
{
    title_binding_t *binding = binding_for(label);
    if (binding && (!id || memcmp(id, &binding->id, sizeof(*id)))) {
        ui_apply_font(label, role);
        lv_obj_remove_event_cb_with_user_data(label, label_deleted, binding);
        release_binding(binding);
        binding = NULL;
    }
    if (id && !binding) {
        binding = lv_malloc_zeroed(sizeof(*binding));
        if (binding && !lv_obj_add_event_cb(label, label_deleted, LV_EVENT_DELETE, binding)) {
            lv_free(binding);
            binding = NULL;
        }
        if (binding) {
            binding->label = label;
            binding->id = *id;
            binding->timer = lv_timer_create(font_ready, LV_DEF_REFR_PERIOD, binding);
            if (binding->timer) poll_font(binding);
        }
    }
    ui_apply_font(label, role);
    if (!binding) {
        display(label, ui_font_get(role)->font, title, fallback, id ? id->app_id : NULL, suffix, false);
        return;
    }
    snprintf(binding->title, sizeof(binding->title), "%s", title);
    snprintf(binding->fallback, sizeof(binding->fallback), "%s", fallback ? fallback : "");
    binding->suffix = suffix;
    binding->role = role;
    display_binding(binding);
}
