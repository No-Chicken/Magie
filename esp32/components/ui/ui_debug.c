/*
 * EEDB 调试桥的 ui 侧（仅开发固件）：
 * - 虚拟 pointer indev：从 app_debug 队列取点，与物理触摸并列，宿主页面和子应用都能收到；
 *   物理触摸一按下就清空注入并抬起，手指永远优先。
 * - 截屏、控件树、页面名：投递给 LVGL 任务里的定时器执行，调用方等信号量。子应用运行时
 *   LVGL 任务几乎一直持锁，外部任务抢 bsp_display_lock() 会被饿死，所以不在调用方取锁。
 * - DEV 角标：系统层顶部一个小圆点，电脑在线时变绿。
 */
#include "sdkconfig.h"
#if CONFIG_MAGIE_EEDB
#include "ui_debug.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "app_debug.h"
#include "home/ui_page_home.h"
#include "common/lv_lib_pm.h"
#include "common/ui_transfer_layout.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "lvgl.h"

#define BADGE_IDLE   lv_color_hex(0xFF8A00)
#define BADGE_ONLINE lv_color_hex(0x2ECC71)
#define JOB_PERIOD_MS  20
#define JOB_TIMEOUT_MS 5000

static lv_indev_t *s_indev;
static app_debug_touch_t s_point;
static lv_obj_t *s_badge;

/* ---- 投递给 LVGL 任务执行的作业 ---- */
typedef enum { JOB_CAPTURE, JOB_TREE, JOB_PAGE } job_kind_t;
typedef struct {
    job_kind_t kind;
    uint16_t *pixels;
    int32_t w, h;
    char *out;
    size_t capacity, length;
    unsigned max_nodes;
    esp_err_t result;
} job_t;
static _Atomic(job_t *) s_pending;
static SemaphoreHandle_t s_done;

static bool physical_pressed(void)
{
    for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i))
        if (i != s_indev && lv_indev_get_type(i) == LV_INDEV_TYPE_POINTER &&
            lv_indev_get_state(i) == LV_INDEV_STATE_PRESSED)
            return true;
    return false;
}

static void read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    if (physical_pressed()) {
        app_debug_touch_clear();
        s_point.pressed = false;
    } else {
        (void)app_debug_touch_pop(&s_point);
    }
    data->point.x = s_point.x;
    data->point.y = s_point.y;
    data->state = s_point.pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static esp_err_t capture_now(uint16_t *pixels, int32_t w, int32_t h)
{
    lv_draw_buf_t buf;
    /* 写进调用方的 PSRAM 缓冲，不占 LVGL 堆；抓的是当前屏幕，不含顶层弹窗。 */
    if (lv_draw_buf_init(&buf, (uint32_t)w, (uint32_t)h, LV_COLOR_FORMAT_RGB565, (uint32_t)w * 2, pixels,
                         (uint32_t)(w * h * 2)) != LV_RESULT_OK)
        return ESP_FAIL;
    return lv_snapshot_take_to_draw_buf(lv_screen_active(), LV_COLOR_FORMAT_RGB565, &buf) == LV_RESULT_OK
        ? ESP_OK : ESP_FAIL;
}

static const char *type_name(const lv_obj_t *obj)
{
    if (lv_obj_check_type(obj, &lv_button_class)) return "button";
    if (lv_obj_check_type(obj, &lv_switch_class)) return "switch";
    if (lv_obj_check_type(obj, &lv_slider_class)) return "slider";
    if (lv_obj_check_type(obj, &lv_checkbox_class)) return "checkbox";
    if (lv_obj_check_type(obj, &lv_roller_class)) return "roller";
    if (lv_obj_check_type(obj, &lv_image_class)) return "image";
    if (lv_obj_check_type(obj, &lv_label_class)) return "label";
    return "obj";
}

/* 控件自身或前两层子对象里的第一个标签文字。 */
static const char *find_text(const lv_obj_t *obj, int depth)
{
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) return "";
    if (lv_obj_check_type(obj, &lv_label_class)) return lv_label_get_text(obj);
    if (!depth) return NULL;
    uint32_t count = lv_obj_get_child_count(obj);
    for (uint32_t i = 0; i < count; i++) {
        const char *text = find_text(lv_obj_get_child(obj, (int32_t)i), depth - 1);
        if (text && *text) return text;
    }
    return NULL;
}

typedef struct {
    char *out;
    size_t capacity, used;
    unsigned nodes, max_nodes;
    bool truncated, overflow;
} tree_t;

static void put(tree_t *t, const char *s, size_t n)
{
    if (t->overflow || t->used + n >= t->capacity) { t->overflow = true; return; }
    memcpy(t->out + t->used, s, n);
    t->used += n;
}

static void put_json_string(tree_t *t, const char *s)
{
    put(t, "\"", 1);
    for (; s && *s && t->used < t->capacity; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { char e[2] = {'\\', (char)c}; put(t, e, 2); }
        else if (c < 0x20) { char e[8]; int n = snprintf(e, sizeof(e), "\\u%04x", c); put(t, e, (size_t)n); }
        else put(t, (const char *)&c, 1);
    }
    put(t, "\"", 1);
}

static void walk(tree_t *t, lv_obj_t *obj)
{
    if (obj == s_badge || lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) return;
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_CLICKABLE) && lv_obj_is_visible(obj)) {
        if (t->nodes == t->max_nodes) { t->truncated = true; return; }
        lv_area_t a;
        lv_obj_get_coords(obj, &a);
        char head[160];
        int n = snprintf(head, sizeof(head), "%s{\"type\":\"%s\",\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d,"
                         "\"checked\":%d,\"disabled\":%d,\"text\":",
                         t->nodes ? "," : "", type_name(obj), (int)a.x1, (int)a.y1, (int)lv_area_get_width(&a),
                         (int)lv_area_get_height(&a), lv_obj_has_state(obj, LV_STATE_CHECKED),
                         lv_obj_has_state(obj, LV_STATE_DISABLED));
        put(t, head, (size_t)n);
        put_json_string(t, find_text(obj, 2));
        put(t, "}", 1);
        t->nodes++;
    }
    uint32_t count = lv_obj_get_child_count(obj);
    for (uint32_t i = 0; i < count && !t->truncated; i++) walk(t, lv_obj_get_child(obj, (int32_t)i));
}

static size_t tree_now(char *out, size_t capacity, unsigned max_nodes)
{
    tree_t t = {.out = out, .capacity = capacity, .max_nodes = max_nodes};
    const char *page = lv_lib_pm_current();
    put(&t, "{\"page\":", 8);
    put_json_string(&t, page ? page : "");
    put(&t, ",\"nodes\":[", 10);
    lv_obj_t *roots[] = {lv_screen_active(), lv_layer_top(), lv_layer_sys()};
    for (size_t i = 0; i < sizeof(roots) / sizeof(roots[0]) && !t.truncated; i++)
        if (roots[i]) walk(&t, roots[i]);
    char tail[32];
    int n = snprintf(tail, sizeof(tail), "],\"truncated\":%s}", t.truncated ? "true" : "false");
    put(&t, tail, (size_t)n);
    if (t.overflow) return 0;
    out[t.used] = 0;
    return t.used;
}

static void job_tick(lv_timer_t *timer)
{
    (void)timer;
    job_t *job = atomic_exchange(&s_pending, NULL);
    if (!job) return;
    if (job->kind != JOB_PAGE && (ui_transfer_private_visible(lv_screen_active()) ||
        ui_transfer_private_visible(lv_layer_top()) || ui_transfer_private_visible(lv_layer_sys()))) {
        job->result = ESP_ERR_NOT_ALLOWED;
        xSemaphoreGive(s_done);
        return;
    }
    switch (job->kind) {
    case JOB_CAPTURE: job->result = capture_now(job->pixels, job->w, job->h); break;
    case JOB_TREE:
        job->length = tree_now(job->out, job->capacity, job->max_nodes);
        job->result = job->length ? ESP_OK : ESP_FAIL;
        break;
    case JOB_PAGE: {
        const char *name = lv_lib_pm_current();
        snprintf(job->out, job->capacity, "%s", name ? name : "");
        job->result = ESP_OK;
        break;
    }
    }
    xSemaphoreGive(s_done);
}

/* 投递并等待；超时时若定时器还没取走就撤回，已在执行就等它做完，绝不留下悬空的缓冲指针。 */
static esp_err_t run_job(job_t *job)
{
    job_t *expected = NULL;
    (void)xSemaphoreTake(s_done, 0);
    if (!atomic_compare_exchange_strong(&s_pending, &expected, job)) return ESP_ERR_INVALID_STATE;
    if (xSemaphoreTake(s_done, pdMS_TO_TICKS(JOB_TIMEOUT_MS)) == pdTRUE) return job->result;
    expected = job;
    if (atomic_compare_exchange_strong(&s_pending, &expected, NULL)) return ESP_ERR_TIMEOUT;
    (void)xSemaphoreTake(s_done, portMAX_DELAY);
    return job->result;
}

static esp_err_t capture(uint16_t *pixels, int32_t w, int32_t h)
{
    job_t job = {.kind = JOB_CAPTURE, .pixels = pixels, .w = w, .h = h};
    return run_job(&job);
}

static esp_err_t ui_tree(char *out, size_t capacity, unsigned max_nodes, size_t *length)
{
    job_t job = {.kind = JOB_TREE, .out = out, .capacity = capacity, .max_nodes = max_nodes};
    esp_err_t err = run_job(&job);
    *length = err == ESP_OK ? job.length : 0;
    return err;
}

static esp_err_t page(char *out, size_t capacity)
{
    job_t job = {.kind = JOB_PAGE, .out = out, .capacity = capacity};
    return run_job(&job);
}

static void badge_tick(lv_timer_t *timer)
{
    (void)timer;
    lv_obj_set_flag(s_badge, LV_OBJ_FLAG_HIDDEN, ui_page_home_is_dark());
    lv_obj_set_style_bg_color(s_badge, app_debug_host_active() ? BADGE_ONLINE : BADGE_IDLE, 0);
}

static const app_debug_ui_t s_ops = {capture, ui_tree, page};

void ui_debug_init(void)
{
    s_done = xSemaphoreCreateBinary();
    if (!s_done) return;
    s_indev = lv_indev_create();
    lv_indev_set_type(s_indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(s_indev, read_cb);
    lv_timer_create(job_tick, JOB_PERIOD_MS, NULL);
    app_debug_ui_register(&s_ops);

    /* 圆屏顶部正中可见；不可点击，不挡触摸。 */
    s_badge = lv_obj_create(lv_layer_sys());
    lv_obj_remove_style_all(s_badge);
    lv_obj_set_size(s_badge, 12, 12);
    lv_obj_set_style_radius(s_badge, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(s_badge, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_badge, BADGE_IDLE, 0);
    lv_obj_remove_flag(s_badge, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(s_badge, LV_ALIGN_TOP_MID, 0, 6);
    lv_timer_create(badge_tick, 500, NULL);
}
#endif
