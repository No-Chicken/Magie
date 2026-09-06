#include "ui_subapps.h"

static void line(lv_layer_t *layer, const lv_area_t *a, lv_color_t color,
                 int x1, int y1, int x2, int y2, int width)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = color; d.width = width; d.round_start = d.round_end = true;
    d.p1.x = a->x1 + x1; d.p1.y = a->y1 + y1;
    d.p2.x = a->x1 + x2; d.p2.y = a->y1 + y2;
    lv_draw_line(layer, &d);
}

static void paint(lv_event_t *event)
{
    lv_obj_t *object = lv_event_get_target_obj(event);
    lv_layer_t *layer = lv_event_get_layer(event);
    lv_area_t a;
    lv_obj_get_coords(object, &a);
    lv_color_t color = lv_obj_get_style_text_color(object, 0);
    app_id_t id = (app_id_t)(uintptr_t)lv_event_get_user_data(event);
    lv_draw_arc_dsc_t arc;
    lv_draw_arc_dsc_init(&arc);
    arc.color = color; arc.width = 6; arc.rounded = true;
    arc.center = (lv_point_t){a.x1 + 48, a.y1 + 53};
    if (id == APP_ID_POMODORO) {
        arc.radius = 32; arc.start_angle = 0; arc.end_angle = 360;
        lv_draw_arc(layer, &arc);
        /* Tomato stalk and clock hands identify the timer without a preset. */
        line(layer,&a,color,48,22,43,10,5);
        line(layer,&a,color,48,22,60,14,5);
        line(layer,&a,color,48,22,35,19,5);
        line(layer,&a,color,48,53,48,35,5);
        line(layer,&a,color,48,53,61,60,5);
    } else {
        arc.radius = 36; arc.start_angle = 135; arc.end_angle = 405;
        lv_draw_arc(layer, &arc);
        line(layer,&a,color,48,53,66,34,6);
        line(layer,&a,color,31,77,31,70,5);
        line(layer,&a,color,48,77,48,65,5);
        line(layer,&a,color,65,77,65,61,5);
    }
}

lv_obj_t *ui_subapps_icon_create(app_id_t id, lv_obj_t *parent)
{
    if (id != APP_ID_POMODORO && id != APP_ID_CODEX_USAGE) return NULL;
    lv_obj_t *object = lv_obj_create(parent);
    lv_obj_remove_style_all(object);
    lv_obj_set_size(object,96,96);
    lv_obj_remove_flag(object,LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(object,paint,LV_EVENT_DRAW_MAIN,(void *)(uintptr_t)id);
    return object;
}
