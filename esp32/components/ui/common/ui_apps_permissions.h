#pragma once
#include "ui_helpers.h"
#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>

/* The same list appears on the receive page and the remote consent dialog. */
static inline void ui_apps_permissions(lv_obj_t *label, bool known, uint32_t mask) {
    static const lv_i18n_key_t keys[] = {
        LV_I18N_APP_PERM_DRAW, LV_I18N_APP_PERM_INPUT, LV_I18N_APP_PERM_STORAGE,
        LV_I18N_APP_PERM_CLOCK, LV_I18N_APP_PERM_AUDIO, LV_I18N_APP_PERM_HAPTIC,
        LV_I18N_APP_PERM_MIC, LV_I18N_APP_PERM_SENSOR, LV_I18N_APP_PERM_SYSTEM, LV_I18N_APP_PERM_ACC,
    };
    if (!known) { lv_label_set_text(label, _(LV_I18N_APPS_PERMS_UNKNOWN)); return; }
    char buf[256];
    int used = snprintf(buf,sizeof(buf),"%s: ",_(LV_I18N_APPS_PERMS));
    bool first = true;
    for (unsigned bit = 0; bit < sizeof(keys)/sizeof(keys[0]); ++bit) {
        if (!(mask & (1u<<bit))) continue;
        used += snprintf(buf+used,sizeof(buf)-(size_t)used,"%s%s",first?"":", ",_(keys[bit]));
        if (used >= (int)sizeof(buf)) break;
        first = false;
    }
    if (used < (int)sizeof(buf)) {
        if (!mask) snprintf(buf+used,sizeof(buf)-(size_t)used,"%s",_(LV_I18N_APPS_PERMS_NONE));
        else if (mask & ~1023u) snprintf(buf+used,sizeof(buf)-(size_t)used,"%s0x%lx",first?"":", ",(unsigned long)(mask & ~1023u));
    }
    lv_label_set_text(label,buf);
}
