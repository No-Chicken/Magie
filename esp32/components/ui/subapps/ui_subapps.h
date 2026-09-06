#pragma once

#include "eebadge/events/app_event_ids.h"
#include "eebadge/events/ui_state.h"
#include "pages/menu/ui_menu_host.h"

/* The subapps' only public entry point. MenuHost owns navigation and widgets.
 * Call on the LVGL task or with the display lock, as for MenuHost itself. */
const ui_menu_view_t *ui_subapps_entry(app_id_t app_id);
/* Lightweight Launcher icon: does not load App resources or start its task. */
lv_obj_t *ui_subapps_icon_create(app_id_t app_id, lv_obj_t *parent);

/* Dispatch a bounded, typed business snapshot to its subapp. Unmounted subapps
 * discard snapshots; entry requests fresh state from the existing app runtime. */
void ui_subapps_state(const app_ui_msg_t *message);
