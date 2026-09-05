#pragma once

#include <stdbool.h>
#include "asset_store.h"

/* 全部接口只在 LVGL 上下文中调用。回调在关闭浮层之后执行，可刷新所属页面。 */
typedef void (*ui_asset_picker_closed_cb_t)(uint16_t index, bool changed);
bool ui_asset_picker_active(void);
void ui_asset_picker_open(asset_kind_t kind, uint16_t initial,
                          ui_asset_picker_closed_cb_t on_close);
void ui_asset_picker_close(void);
void ui_asset_picker_assets_changed(void);
/* 全局页 destroy 专用：只清引用，不改旧 screen，不调用 on_close。 */
void ui_asset_picker_destroy(void);
