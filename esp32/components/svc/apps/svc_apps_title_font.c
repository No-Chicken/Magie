#include "svc_apps_state.h"
#include "app_font.h"
#include <stdlib.h>

struct svc_apps_title_font {
    atomic_uint refs;
    atomic_bool ready;
    tinyrt_package_id_t app;
    app_font_t *font;
};

svc_apps_title_font_t *svc_apps_title_font_request(const tinyrt_package_id_t *id)
{
    if (!id || !svc_apps_queue) return NULL;
    svc_apps_title_font_t *title = calloc(1, sizeof(*title));
    if (!title) return NULL;
    atomic_init(&title->refs, 2); /* One reference each for the UI and worker. */
    atomic_init(&title->ready, false);
    title->app = *id;
    svc_apps_request_t *command = svc_apps_request_new(CMD_TITLE_FONT_LOAD, NULL, 0, false);
    if (command) {
        command->title_font = title;
        if (xQueueSend(svc_apps_queue, &command, 0) == pdTRUE) return title;
        svc_apps_release(command);
    }
    free(title);
    return NULL;
}

void svc_apps_title_font_load_owner(svc_apps_title_font_t *title)
{
    /* A page may go away before this job is dequeued. */
    if (atomic_load(&title->refs) > 1) (void)svc_apps_font_read_owner(&title->app, &title->font);
    atomic_store_explicit(&title->ready, true, memory_order_release);
}

esp_err_t svc_apps_title_font_status_get(const svc_apps_title_font_t *title, bool *pending,
                                         const struct app_font **font)
{
    if (!title || !pending || !font) return ESP_ERR_INVALID_ARG;
    *pending = !atomic_load_explicit(&title->ready, memory_order_acquire);
    *font = *pending ? NULL : title->font;
    return ESP_OK;
}

void svc_apps_title_font_release(svc_apps_title_font_t *title)
{
    if (title && atomic_fetch_sub(&title->refs, 1) == 1) {
        app_font_release(title->font);
        free(title);
    }
}
