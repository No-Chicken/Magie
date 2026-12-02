#pragma once

#include "tinyrt_package.h"
#include "ui_fonts.h"

/* title is the selected translation, fallback the package's default title.
 * suffix, when present, is a static system translation (e.g. update required). */
void ui_app_title_set(lv_obj_t *label, const tinyrt_package_id_t *id,
                      const char *title, const char *fallback, const char *suffix,
                      ui_font_role_t role);
