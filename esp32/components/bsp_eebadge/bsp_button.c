/*
 * User key block of the BSP: the single button the SoC can actually read.
 *
 * Polled from a dedicated task rather than driven by a GPIO interrupt. Two
 * reasons: the public callback is documented as being allowed to block and to
 * use I2C, which rules out running it from an ISR, so an interrupt would only
 * ever notify this same task; and the key already has an RC filter on it, so
 * there is no burst of edges an interrupt would help absorb. Polling also makes
 * bsp_button_is_pressed() answer from the same debounced state the events come
 * from, instead of from a racy raw read.
 *
 * The board's second button is wired to the PMIC's power-on pin and never
 * reaches the SoC, so it cannot appear here -- see board.h.
 */
#include "sdkconfig.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_log.h"

#include "bsp_eebadge.h"
#include "bsp_private.h"
#include "boards/board_select.h"

static const char *TAG = "bsp_button";

#if BOARD_HAS_BUTTON

/* 20 ms between samples: fast enough that no human press is missed, slow
   enough that the task is invisible in a CPU profile. */
#define BUTTON_POLL_MS         (20)
/* A level has to survive this long to count. The RC filter on the key already
   kills most of the bounce; this covers the rest. */
#define BUTTON_DEBOUNCE_MS     (40)
/* Held this long and it is a long press. Fires immediately at the threshold,
   while the key is still down -- see the header. */
#define BUTTON_LONG_PRESS_MS   (1000)

#define BUTTON_DEBOUNCE_TICKS  (BUTTON_DEBOUNCE_MS   / BUTTON_POLL_MS)
#define BUTTON_LONG_TICKS      (BUTTON_LONG_PRESS_MS / BUTTON_POLL_MS)

static bsp_button_cb_t s_cb        = NULL;
static void           *s_user_data = NULL;
static TaskHandle_t    s_task      = NULL;
/* Written only by the button task, read by anyone. A bool write is atomic on
   this target, and a reader racing the task just gets the previous sample --
   which is what it would have got a few microseconds earlier anyway. */
static volatile bool   s_pressed   = false;

static inline bool read_raw(void)
{
    return gpio_get_level(BOARD_BUTTON_GPIO) == BOARD_BUTTON_ACTIVE_LEVEL;
}

static void emit(bsp_button_event_t event)
{
    if (s_cb) {
        s_cb(event, s_user_data);
    }
}

static void button_task(void *arg)
{
    (void)arg;

    bool stable      = false;  /* debounced level: true == held down        */
    bool candidate   = false;  /* level we are currently trying to confirm  */
    int  same_count  = 0;      /* consecutive samples agreeing with it      */
    int  held_ticks  = 0;      /* how long `stable` has been true           */
    bool long_fired  = false;  /* long press already reported for this hold */

    while (true) {
        vTaskDelay(pdMS_TO_TICKS(BUTTON_POLL_MS));

        const bool raw = read_raw();
        if (raw != candidate) {
            candidate  = raw;
            same_count = 1;
        } else if (same_count < BUTTON_DEBOUNCE_TICKS) {
            same_count++;
        }

        /* Only a level that has held steady long enough moves the state. */
        if (same_count >= BUTTON_DEBOUNCE_TICKS && candidate != stable) {
            stable    = candidate;
            s_pressed = stable;
            if (stable) {
                held_ticks = 0;
                long_fired = false;
            } else if (!long_fired) {
                /* Released before the long threshold: that was a short press.
                   A hold that already fired long produces nothing here, so the
                   two events are mutually exclusive. */
                emit(BSP_BUTTON_EVENT_SHORT_PRESS);
            }
            continue;
        }

        if (stable && !long_fired) {
            if (++held_ticks >= BUTTON_LONG_TICKS) {
                long_fired = true;
                emit(BSP_BUTTON_EVENT_LONG_PRESS);
            }
        }
    }
}

esp_err_t bsp_button_init(bsp_button_cb_t cb, void *user_data)
{
    if (s_task) {
        /* Re-arming with a different handler is legitimate; restarting the task
           is not, so just swap the callback. */
        s_cb        = cb;
        s_user_data = user_data;
        return ESP_OK;
    }

    const gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << BOARD_BUTTON_GPIO,
        .mode         = GPIO_MODE_INPUT,
        /* The key has an external pull-up; the internal one is enabled anyway
           so a board without the resistor fitted still reads as "not pressed"
           rather than floating. */
        .pull_up_en   = BOARD_BUTTON_ACTIVE_LEVEL == 0 ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE,
        .pull_down_en = BOARD_BUTTON_ACTIVE_LEVEL == 0 ? GPIO_PULLDOWN_DISABLE : GPIO_PULLDOWN_ENABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&cfg), TAG, "button gpio config failed");

    s_cb        = cb;
    s_user_data = user_data;
    s_pressed   = read_raw();

    /* The callback may take the LVGL mutex and talk to I2C, so this needs a
       real stack, not a minimal one. */
    BaseType_t ok = xTaskCreate(button_task, "bsp_button", 3072, NULL, 4, &s_task);
    if (ok != pdPASS) {
        s_cb   = NULL;
        s_task = NULL;
        ESP_RETURN_ON_FALSE(false, ESP_ERR_NO_MEM, TAG, "button task create failed");
    }

    ESP_LOGI(TAG, "user key ready (long press at %d ms)", BUTTON_LONG_PRESS_MS);
    return ESP_OK;
}

bool bsp_button_is_pressed(void)
{
    return s_pressed;
}

#else /* !BOARD_HAS_BUTTON */

esp_err_t bsp_button_init(bsp_button_cb_t cb, void *user_data)
{
    (void)cb; (void)user_data;
    ESP_LOGD(TAG, "no user key on this board profile");
    return ESP_ERR_NOT_SUPPORTED;
}

bool bsp_button_is_pressed(void) { return false; }

#endif /* BOARD_HAS_BUTTON */
