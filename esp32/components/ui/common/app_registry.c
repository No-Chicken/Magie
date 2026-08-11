#include "app_registry.h"

#include <string.h>

#define APP_REGISTRY_CAPACITY 8U

static const ui_app_descriptor_t *s_apps[APP_REGISTRY_CAPACITY];
static size_t s_app_count;

static const ui_app_descriptor_t *find_page(const char *page_name)
{
    if (page_name == NULL) {
        return NULL;
    }
    for (size_t index = 0U; index < s_app_count; ++index) {
        if (strcmp(s_apps[index]->page->name, page_name) == 0) {
            return s_apps[index];
        }
    }
    return NULL;
}

static void will_leave(const char *page_name, void *context)
{
    (void)context;
    const ui_app_descriptor_t *descriptor = find_page(page_name);
    if (descriptor != NULL && descriptor->deactivate != NULL) {
        descriptor->deactivate();
    }
}

static void did_enter(const char *page_name, void *context)
{
    (void)context;
    const ui_app_descriptor_t *descriptor = find_page(page_name);
    if (descriptor != NULL && descriptor->activate != NULL) {
        descriptor->activate();
    }
}

static const lv_lib_pm_observer_t s_page_observer = {
    .will_leave = will_leave,
    .did_enter = did_enter,
};

void app_registry_init(void)
{
    s_app_count = 0U;
    lv_lib_pm_set_observer(&s_page_observer, NULL);
}

const ui_app_descriptor_t *app_registry_find(app_id_t app_id)
{
    for (size_t index = 0U; index < s_app_count; ++index) {
        if (s_apps[index]->app_id == app_id) {
            return s_apps[index];
        }
    }
    return NULL;
}

esp_err_t app_registry_register(const ui_app_descriptor_t *descriptor)
{
    if (descriptor == NULL || descriptor->page == NULL ||
        descriptor->display_name == NULL ||
        descriptor->page->name == NULL || descriptor->page->build == NULL ||
        descriptor->render_launcher_icon == NULL ||
        descriptor->on_state == NULL ||
        descriptor->activate == NULL ||
        descriptor->deactivate == NULL ||
        descriptor->app_id <= APP_ID_SYSTEM ||
        descriptor->app_id >= APP_ID_COUNT) {
        return ESP_ERR_INVALID_ARG;
    }
    if (app_registry_find(descriptor->app_id) != NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    for (size_t index = 0U; index < s_app_count; ++index) {
        if (strcmp(s_apps[index]->page->name, descriptor->page->name) == 0) {
            return ESP_ERR_INVALID_STATE;
        }
    }
    if (s_app_count >= APP_REGISTRY_CAPACITY) {
        return ESP_ERR_NO_MEM;
    }
    s_apps[s_app_count++] = descriptor;
    return ESP_OK;
}

size_t app_registry_count(void)
{
    return s_app_count;
}

const ui_app_descriptor_t *app_registry_at(size_t index)
{
    return index < s_app_count ? s_apps[index] : NULL;
}

bool app_registry_route_state(const app_ui_msg_t *message)
{
    if (message == NULL) {
        return false;
    }
    const ui_app_descriptor_t *descriptor =
        app_registry_find(message->app_id);
    const char *current_page = lv_lib_pm_current();
    if (descriptor == NULL || current_page == NULL ||
        strcmp(current_page, descriptor->page->name) != 0) {
        return false;
    }
    descriptor->on_state(message);
    return true;
}
