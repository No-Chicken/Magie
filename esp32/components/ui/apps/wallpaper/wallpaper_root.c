#include "wallpaper_root.h"

#include "app_events.h"
#include "gesture_router.h"
#include "ui_metrics.h"
#include "wallpaper_runtime.h"
#include "wallpaper_surface.h"

static wallpaper_surface_t s_surface;
static gesture_router_t s_router;
static lv_point_t s_press_origin;
static bool s_surface_ready;
static bool s_attached;
static bool s_leaving;
static bool s_rebind_visible;
static bool s_settings_obscured;
static bool s_observing_runtime;
static bool s_preview_syncing;
typedef struct {
    uint32_t item_id;
    uint32_t request_sequence;
    uint32_t cache_generation;
    bool valid;
} wallpaper_root_failed_preview_t;

static wallpaper_root_failed_preview_t s_failed_preview;

static wallpaper_runtime_t *runtime(void)
{
    wallpaper_runtime_t *shared = wallpaper_runtime_shared();
    wallpaper_runtime_snapshot_t snapshot = {0};
    if (!wallpaper_runtime_snapshot(shared, &snapshot)) {
        (void)wallpaper_runtime_init(shared, NULL);
    }
    return shared;
}

static void request_catalog(void)
{
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_CATALOG_REQUEST);
    (void)app_ui_command_post(&command);
}

static void update_obscured(void)
{
    wallpaper_runtime_t *shared = runtime();
    bool obscured = true;
    if (shared->presentation == WALLPAPER_PRESENTATION_BROWSE) {
        obscured = s_leaving || s_rebind_visible ||
                   s_settings_obscured || !s_attached;
    } else if (shared->presentation ==
               WALLPAPER_PRESENTATION_MANAGEMENT) {
        obscured = s_rebind_visible || s_settings_obscured;
    }
    wallpaper_runtime_set_obscured(shared, obscured);
}

static const app_ui_wallpaper_item_t *selected_item(
    const wallpaper_runtime_snapshot_t *snapshot)
{
    if (snapshot == NULL || snapshot->selected_item_id == 0U) {
        return NULL;
    }
    const app_ui_wallpaper_slot_t *slots[] = {
        &snapshot->state.carousel.previous,
        &snapshot->state.carousel.current,
        &snapshot->state.carousel.next,
    };
    for (size_t index = 0U;
         index < sizeof(slots) / sizeof(slots[0]); ++index) {
        if (slots[index]->valid != 0U &&
            slots[index]->item.available != 0U &&
            slots[index]->item.item_id == snapshot->selected_item_id) {
            return &slots[index]->item;
        }
    }
    return NULL;
}

static bool selected_cache_ready(
    const wallpaper_runtime_snapshot_t *snapshot, uint32_t item_id)
{
    if (snapshot == NULL || item_id == 0U) {
        return false;
    }
    for (uint8_t index = 0U;
         index < WALLPAPER_RUNTIME_CACHE_SLOTS; ++index) {
        if (snapshot->cache[index].item_id == item_id &&
            snapshot->cache[index].state == WALLPAPER_CACHE_READY &&
            snapshot->cache[index].descriptor != NULL) {
            return true;
        }
    }
    return false;
}

static bool present_preview_frame(
    const lv_image_dsc_t *descriptor,
    uint8_t slot, uint32_t sequence, void *context)
{
    wallpaper_runtime_t *shared = runtime();
    return context == &s_surface && descriptor != NULL &&
           s_surface_ready && s_attached && !s_leaving &&
           !s_rebind_visible && !shared->obscured &&
           shared->presentation == WALLPAPER_PRESENTATION_BROWSE &&
           shared->surface == &s_surface &&
           wallpaper_surface_set_frame(
               &s_surface, descriptor, slot, sequence);
}

static void sync_preview(void *context)
{
    (void)context;
    wallpaper_runtime_t *shared = runtime();
    if (s_preview_syncing || !s_surface_ready || !s_attached ||
        s_leaving || s_rebind_visible || shared->obscured ||
        shared->presentation != WALLPAPER_PRESENTATION_BROWSE ||
        shared->surface != &s_surface) {
        return;
    }
    wallpaper_runtime_preview_snapshot_t preview = {0};
    wallpaper_runtime_snapshot_t snapshot = {0};
    if (!wallpaper_runtime_preview_snapshot(shared, &preview) ||
        !wallpaper_runtime_snapshot(shared, &snapshot)) {
        return;
    }
    if (preview.failure &&
        snapshot.state.playback_item_id != 0U &&
        snapshot.state.playback_item_id == snapshot.selected_item_id &&
        snapshot.state.playback_request_sequence != 0U) {
        s_failed_preview.item_id =
            snapshot.state.playback_item_id;
        s_failed_preview.request_sequence =
            snapshot.state.playback_request_sequence;
        s_failed_preview.cache_generation =
            snapshot.cache_generation;
        s_failed_preview.valid = true;
    }
    if (preview.active) {
        return;
    }
    const app_ui_wallpaper_item_t *item = selected_item(&snapshot);
    if (item == NULL ||
        item->media_kind != APP_UI_WALLPAPER_MEDIA_ANIMATION ||
        !selected_cache_ready(&snapshot, item->item_id)) {
        return;
    }
    if (s_failed_preview.valid &&
        s_failed_preview.item_id == item->item_id &&
        s_failed_preview.request_sequence ==
            snapshot.state.playback_request_sequence &&
        s_failed_preview.cache_generation ==
            snapshot.cache_generation) {
        return;
    }
    s_preview_syncing = true;
    (void)wallpaper_runtime_preview_request(
        shared, item->item_id, present_preview_frame, &s_surface);
    s_preview_syncing = false;
}

static void observe_runtime(void)
{
    if (!s_observing_runtime) {
        wallpaper_runtime_set_cache_observer(
            runtime(), sync_preview, NULL);
        s_observing_runtime = true;
    }
    sync_preview(NULL);
}

static void stop_observing_runtime(void)
{
    if (!s_observing_runtime) {
        return;
    }
    wallpaper_runtime_set_cache_observer(runtime(), NULL, NULL);
    s_observing_runtime = false;
}

static gesture_router_input_t gesture_input(lv_indev_t *indev)
{
    gesture_router_input_t input = {
        .origin = s_press_origin,
        .point = s_press_origin,
        .display_width = ui_metrics_width(),
        .display_height = ui_metrics_height(),
        .top_edge_px = ui_metrics_top_edge(),
        .bottom_edge_px = ui_metrics_bottom_edge(),
        .modal_capture = s_rebind_visible,
        .transition_active = lv_lib_pm_transition_active(),
    };
    if (indev != NULL) {
        lv_indev_get_point(indev, &input.point);
    }
    return input;
}

static void input_event_cb(lv_event_t *event)
{
    lv_indev_t *indev = lv_indev_active();
    if (indev == NULL) {
        return;
    }
    const lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED) {
        lv_indev_get_point(indev, &s_press_origin);
        gesture_router_input_t input = gesture_input(indev);
        input.origin = s_press_origin;
        (void)gesture_router_press(&s_router, &input);
        return;
    }
    if (code == LV_EVENT_PRESSING) {
        gesture_router_input_t input = gesture_input(indev);
        (void)gesture_router_update(&s_router, &input);
        return;
    }
    if (code == LV_EVENT_RELEASED) {
        const lv_point_t point = gesture_input(indev).point;
        const gesture_owner_t owner = gesture_router_release(&s_router);
        if (owner != GESTURE_OWNER_NONE) {
            lv_indev_wait_release(indev);
        }
        if (owner == GESTURE_OWNER_LAUNCHER) {
            (void)lv_lib_pm_push_ex(
                "launcher", LV_LIB_PM_TRANSITION_UP);
        } else if (owner == GESTURE_OWNER_WALLPAPER) {
            (void)wallpaper_runtime_move(
                runtime(), point.x < s_press_origin.x ? 1 : -1);
        }
        return;
    }
    if (code == LV_EVENT_PRESS_LOST) {
        gesture_router_press_lost(&s_router);
    } else if (code == LV_EVENT_INDEV_RESET) {
        gesture_router_indev_reset(&s_router);
    } else if (code == LV_EVENT_CANCEL) {
        gesture_router_cancel(&s_router);
    }
}

static void build(lv_obj_t *screen)
{
    if (screen == NULL) {
        return;
    }
    lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(screen, LV_OBJ_FLAG_CLICKABLE);
    gesture_router_init(&s_router);
    lv_obj_add_event_cb(screen, input_event_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(screen, input_event_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(screen, input_event_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(screen, input_event_cb, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_add_event_cb(screen, input_event_cb, LV_EVENT_INDEV_RESET, NULL);
    lv_obj_add_event_cb(screen, input_event_cb, LV_EVENT_CANCEL, NULL);

    s_surface_ready = wallpaper_surface_build(&s_surface, screen, NULL);
    if (s_surface_ready) {
        lv_obj_set_size(
            s_surface.root, ui_metrics_width(), ui_metrics_height());
        lv_obj_center(s_surface.root);
        lv_obj_remove_flag(
            s_surface.root, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_opa(s_surface.root, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(s_surface.root, 0, 0);
        lv_obj_set_style_pad_all(s_surface.root, 0, 0);
        lv_obj_center(s_surface.current_image);
        lv_obj_center(s_surface.incoming_image);
        lv_obj_center(s_surface.frame_image);
        s_attached = wallpaper_runtime_attach(
            runtime(), WALLPAPER_PRESENTATION_BROWSE, &s_surface);
        if (!s_attached) {
            wallpaper_surface_destroy(&s_surface);
            s_surface_ready = false;
        }
    }
    if (!s_surface_ready) {
        lv_obj_t *fallback = lv_label_create(screen);
        if (fallback != NULL) {
            lv_label_set_text(fallback, "Wallpaper unavailable");
            lv_obj_set_style_text_color(fallback, lv_color_white(), 0);
            lv_obj_center(fallback);
        }
    }
    s_leaving = false;
    update_obscured();
    if (s_attached) {
        observe_runtime();
    }
    request_catalog();
}

static void destroy(void)
{
    wallpaper_runtime_t *shared = runtime();
    stop_observing_runtime();
    wallpaper_runtime_set_obscured(shared, true);
    if (s_attached) {
        wallpaper_runtime_detach(
            shared, WALLPAPER_PRESENTATION_BROWSE);
    }
    s_attached = false;
    if (shared->frame_present_context == &s_surface) {
        wallpaper_runtime_preview_stop(shared);
    }
    if (s_surface_ready) {
        wallpaper_surface_destroy(&s_surface);
    }
    s_surface_ready = false;
    s_leaving = false;
    s_failed_preview = (wallpaper_root_failed_preview_t){0};
    gesture_router_cancel(&s_router);
}

void wallpaper_root_will_leave(void)
{
    s_leaving = true;
    gesture_router_cancel(&s_router);
    update_obscured();
}

void wallpaper_root_did_hide(void)
{
    s_leaving = true;
    stop_observing_runtime();
    update_obscured();
    if (s_attached) {
        wallpaper_runtime_detach(
            runtime(), WALLPAPER_PRESENTATION_BROWSE);
        s_attached = false;
    }
}

void wallpaper_root_did_enter(void)
{
    s_leaving = false;
    bool reattached = false;
    if (s_surface_ready && !s_attached) {
        s_attached = wallpaper_runtime_attach(
            runtime(), WALLPAPER_PRESENTATION_BROWSE, &s_surface);
        reattached = s_attached;
    }
    update_obscured();
    if (reattached) {
        request_catalog();
    }
    if (s_attached) {
        observe_runtime();
    }
}

void wallpaper_root_set_rebind_visible(bool visible)
{
    s_rebind_visible = visible;
    if (visible) {
        gesture_router_cancel(&s_router);
    }
    update_obscured();
    if (!visible) {
        sync_preview(NULL);
    }
}

void wallpaper_root_set_settings_obscured(bool obscured)
{
    s_settings_obscured = obscured;
    update_obscured();
    if (!obscured) {
        sync_preview(NULL);
    }
}

void wallpaper_root_state_applied(void)
{
    sync_preview(NULL);
}

const lv_lib_pm_page_t wallpaper_root_page = {
    .name = "wallpaper",
    .build = build,
    .destroy = destroy,
    .on_notify = NULL,
};
