#include "app_debug.h"
#include "common/ui_transfer_layout.h"
#include "freertos/semphr.h"
#include "ui_debug.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#expr);exit(1); } } while(0)

static bool ready;
static lv_obj_t *title, *code, *detail;
static bool reveal_on_wait;

SemaphoreHandle_t xSemaphoreCreateBinary(void) { return &ready; }
BaseType_t xSemaphoreGive(SemaphoreHandle_t sem)
{
    CHECK(sem == &ready);
    ready = true;
    return pdTRUE;
}

BaseType_t xSemaphoreTake(SemaphoreHandle_t sem, TickType_t ticks)
{
    CHECK(sem == &ready);
    if (ticks && !ready) {
        /* 请求已经排队，实际取图前 UI 才显示配对码。 */
        if (reveal_on_wait) {
            ui_transfer_pairing_layout(title, code, detail, true);
            lv_label_set_text(code,"876543");
            reveal_on_wait = false;
        }
        lv_tick_inc(25);
        lv_timer_handler();
    }
    if (!ready) return pdFALSE;
    ready = false;
    return pdTRUE;
}

void test_ui_debug_privacy(void)
{
    ui_debug_init();
    const app_debug_ui_t *ops = app_debug_ui_get();
    lv_obj_t *button = lv_button_create(lv_screen_active());
    lv_obj_set_size(button,180,80);
    lv_obj_center(button);
    code = lv_label_create(button);
    title = lv_label_create(button);
    detail = lv_label_create(button);
    lv_label_set_text(title,"Public");
    lv_label_set_text(detail,"");
    lv_obj_update_layout(button);
    static uint16_t pixels[466 * 466];
    char tree[4096] = "";
    size_t length = 0;
    reveal_on_wait = true;
    CHECK(ops->capture(pixels,466,466) == ESP_ERR_NOT_ALLOWED);
    CHECK(ops->ui_tree(tree,sizeof(tree),64,&length) == ESP_ERR_NOT_ALLOWED && !length && !tree[0]);
    lv_obj_add_flag(code,LV_OBJ_FLAG_HIDDEN);
    CHECK(ops->ui_tree(tree,sizeof(tree),64,&length) == ESP_OK && length);
    CHECK(strstr(tree,"Public") && !strstr(tree,"876543"));
    CHECK(ops->capture(pixels,466,466) == ESP_OK);
    puts("PASS queued debug capture and tree reject displayed pairing code, hidden text stays private");
}
