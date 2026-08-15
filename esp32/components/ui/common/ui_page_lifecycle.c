#include "ui_page_lifecycle.h"

#include <stddef.h>
#include <string.h>

#include "app_registry.h"
#include "lv_lib_pm.h"

static ui_page_lifecycle_resident_t s_resident;
static ui_page_lifecycle_global_t s_global;

static const ui_app_descriptor_t *find_app_page(
    const char *page_name)
{
    if (page_name == NULL) {
        return NULL;
    }
    for (size_t index = 0U; index < app_registry_count(); ++index) {
        const ui_app_descriptor_t *descriptor =
            app_registry_at(index);
        if (descriptor != NULL && descriptor->page != NULL &&
            descriptor->page->name != NULL &&
            strcmp(descriptor->page->name, page_name) == 0) {
            return descriptor;
        }
    }
    return NULL;
}

static bool is_resident_page(const char *page_name)
{
    return page_name != NULL && s_resident.page_name != NULL &&
           strcmp(page_name, s_resident.page_name) == 0;
}

static void will_leave(const char *page_name, void *context)
{
    (void)context;
    if (s_global.will_leave != NULL) {
        s_global.will_leave(page_name, s_global.context);
    }
    if (is_resident_page(page_name) &&
        s_resident.will_leave != NULL) {
        s_resident.will_leave();
    }
    const ui_app_descriptor_t *descriptor =
        find_app_page(page_name);
    if (descriptor != NULL && descriptor->deactivate != NULL) {
        descriptor->deactivate();
    }
}

static void did_enter(const char *page_name, void *context)
{
    (void)context;
    const ui_app_descriptor_t *descriptor =
        find_app_page(page_name);
    if (descriptor != NULL && descriptor->activate != NULL) {
        descriptor->activate();
    }
    if (is_resident_page(page_name) &&
        s_resident.did_enter != NULL) {
        s_resident.did_enter();
    }
    if (s_global.did_enter != NULL) {
        s_global.did_enter(page_name, s_global.context);
    }
}

static const lv_lib_pm_observer_t s_observer = {
    .will_leave = will_leave,
    .did_enter = did_enter,
};

void ui_page_lifecycle_install(
    const ui_page_lifecycle_resident_t *resident)
{
    s_resident = resident != NULL
        ? *resident : (ui_page_lifecycle_resident_t){0};
    lv_lib_pm_set_observer(&s_observer, NULL);
}

void ui_page_lifecycle_install_global(
    const ui_page_lifecycle_global_t *global)
{
    s_global = global != NULL
        ? *global : (ui_page_lifecycle_global_t){0};
    lv_lib_pm_set_observer(&s_observer, NULL);
}
