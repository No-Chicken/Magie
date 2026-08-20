/*
 * User key block of the BSP: every button the SoC can read.
 *
 * Polled from one task rather than driven by GPIO interrupts. Three reasons: the
 * public callback is documented as being allowed to block and to use I2C, which
 * rules out running it from an ISR, so an interrupt would only ever notify this
 * same task; the keys already have RC filters on them, so there is no burst of
 * edges an interrupt would help absorb; and polling makes bsp_button_is_pressed()
 * answer from the same debounced state the events come from, instead of from a
 * racy raw read.
 *
 * One task samples all keys. They share a poll interval and a debounce window, so
 * per-key tasks would only multiply stacks and context switches for nothing.
 *
 * Recognizes three gestures: short press, double press, long press, exactly one
 * per physical gesture. Long and double fire while the key is still down, since
 * by then the user has committed; a short press is the only one that has to wait,
 * and it waits out the double-click window because until that expires it might
 * turn out to be the first half of a double.
 *
 * Which keys exist, their active level and whether they need an internal pull all
 * come from the board profile -- see board.h, where the power key's inverted
 * sense is worked through.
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

/* A board profile that fits neither key still compiles: the table below just
   comes out empty and every entry point turns into a no-op. */
#if BOARD_HAS_BUTTON || BOARD_HAS_BUTTON_POWER

/* 20 ms between samples: fast enough that no human press is missed, slow
   enough that the task is invisible in a CPU profile. */
#define BUTTON_POLL_MS          (20)
/* A level has to survive this long to count. The RC filter on each key already
   kills most of the bounce; this covers the rest. */
#define BUTTON_DEBOUNCE_MS      (40)
/* Used when the caller passes 0. Not a board property -- how long a hold has to
   last before it feels deliberate is a UX decision, so the caller may override
   it via bsp_button_init(). */
#define BUTTON_LONG_PRESS_MS    (1000)

#define BUTTON_DEBOUNCE_TICKS   (BUTTON_DEBOUNCE_MS / BUTTON_POLL_MS)

/* Fixed description of one key, straight from the board profile. */
typedef struct {
    bsp_button_id_t id;
    gpio_num_t      gpio;
    int             active_level;
    bool            internal_pull;
    /* False for the power key: a long hold is the PMIC cutting power in
       hardware, so the threshold would never be reached with the firmware still
       running. Reporting a long press there would be a lie. */
    bool            wants_long;
    /* Per-key, because enabling it costs this key's short press the whole
       double-click window in latency. Worth it on the key that drives the UI,
       not on the power key, where a tap should register the instant it happens
       and the PMIC is watching the same contact anyway. */
    bool            wants_double;
    const char     *name;          /* for the bring-up log only */
} button_desc_t;

/* Debounce and timing state for one key. */
typedef struct {
    bool stable;        /* debounced level: true == held down            */
    bool candidate;     /* level we are currently trying to confirm      */
    int  same_count;    /* consecutive samples agreeing with it          */
    int  held_ticks;    /* how long `stable` has been true               */
    /* This press has already produced its event (long or double), so its release
       must stay silent. Named for the rule rather than for one event, because
       both gestures that fire while the key is still down need it. */
    bool reported;
    bool click_pending; /* a release is waiting out the double-click window */
    int  click_ticks;   /* how long it has been waiting                  */
} button_state_t;

static const button_desc_t s_desc[] = {
#if BOARD_HAS_BUTTON
    {
        .id            = BSP_BUTTON_USER,
        .gpio          = BOARD_BUTTON_GPIO,
        .active_level  = BOARD_BUTTON_ACTIVE_LEVEL,
        .internal_pull = BOARD_BUTTON_INTERNAL_PULL,
        .wants_long    = true,
        .wants_double  = true,
        .name          = "user",
    },
#endif
#if BOARD_HAS_BUTTON_POWER
    {
        .id            = BSP_BUTTON_POWER,
        .gpio          = BOARD_BUTTON_POWER_GPIO,
        .active_level  = BOARD_BUTTON_POWER_ACTIVE_LEVEL,
        .internal_pull = BOARD_BUTTON_POWER_INTERNAL_PULL,
        .wants_long    = false,
        .wants_double  = false,
        .name          = "power",
    },
#endif
};

#define BUTTON_N  (sizeof(s_desc) / sizeof(s_desc[0]))

static button_state_t  s_state[BUTTON_N];
static bsp_button_cb_t s_cb           = NULL;
static void           *s_user_data    = NULL;
static TaskHandle_t    s_task         = NULL;
static int             s_long_ticks   = 0;
/* 0 means double-click detection is off entirely, which is also what keeps the
   short press firing on release with no added latency. */
static int             s_click_ticks  = 0;
/* Indexed by bsp_button_id_t, not by table slot, so bsp_button_is_pressed() can
   answer for a key this board does not fit without a lookup that could fail.
   Written only by the button task, read by anyone: a bool write is atomic on
   this target, and a reader racing the task just gets the previous sample --
   which is what it would have got a few microseconds earlier anyway. */
static volatile bool   s_pressed[BSP_BUTTON_COUNT];

static inline bool read_raw(const button_desc_t *d)
{
    return gpio_get_level(d->gpio) == d->active_level;
}

static void emit(bsp_button_id_t id, bsp_button_event_t event)
{
    if (s_cb) {
        s_cb(id, event, s_user_data);
    }
}

/* Advance one key by one sample. Split out of the loop so the per-key state
   machine reads the same as it did when there was only one key. */
static void button_poll_one(const button_desc_t *d, button_state_t *st)
{
    const bool raw = read_raw(d);
    if (raw != st->candidate) {
        st->candidate  = raw;
        st->same_count = 1;
    } else if (st->same_count < BUTTON_DEBOUNCE_TICKS) {
        st->same_count++;
    }

    const bool doubles = d->wants_double && s_click_ticks > 0;

    /* Only a level that has held steady long enough moves the state. */
    if (st->same_count >= BUTTON_DEBOUNCE_TICKS && st->candidate != st->stable) {
        st->stable       = st->candidate;
        s_pressed[d->id] = st->stable;
        if (st->stable) {
            st->held_ticks = 0;
            if (st->click_pending) {
                /* Second press inside the window: the gesture is a double click,
                   and it fires now rather than on release for the same reason the
                   long press does -- the user has already committed. `reported`
                   then suppresses both the short press this release would
                   otherwise produce and any long press from holding it down, so
                   one physical gesture always yields exactly one event. */
                st->click_pending = false;
                st->reported      = true;
                emit(d->id, BSP_BUTTON_EVENT_DOUBLE_PRESS);
            } else {
                st->reported = false;
            }
        } else if (!st->reported) {
            if (doubles) {
                /* Cannot classify it yet: a second press may still be coming.
                   Hold it and let the timer below decide. */
                st->click_pending = true;
                st->click_ticks   = 0;
            } else {
                /* Released before the long threshold and nothing to wait for:
                   that was a short press. */
                emit(d->id, BSP_BUTTON_EVENT_SHORT_PRESS);
            }
        }
        return;
    }

    if (st->click_pending && !st->stable) {
        /* Window expired with no second press, so it was a single click after
           all. This is the latency the double-click gesture costs. */
        if (++st->click_ticks >= s_click_ticks) {
            st->click_pending = false;
            emit(d->id, BSP_BUTTON_EVENT_SHORT_PRESS);
        }
    }

    if (d->wants_long && st->stable && !st->reported) {
        if (++st->held_ticks >= s_long_ticks) {
            st->reported = true;
            emit(d->id, BSP_BUTTON_EVENT_LONG_PRESS);
        }
    }
}

static void button_task(void *arg)
{
    (void)arg;

    while (true) {
        vTaskDelay(pdMS_TO_TICKS(BUTTON_POLL_MS));
        for (size_t i = 0; i < BUTTON_N; i++) {
            button_poll_one(&s_desc[i], &s_state[i]);
        }
    }
}

esp_err_t bsp_button_init(bsp_button_cb_t cb, uint32_t long_press_ms,
                          uint32_t double_click_ms, void *user_data)
{
    if (s_task) {
        /* Re-arming with a different handler is legitimate; restarting the task
           is not, so just swap the callback. The thresholds are left alone --
           changing them mid-press would make the current gesture ambiguous. */
        s_cb        = cb;
        s_user_data = user_data;
        return ESP_OK;
    }

    if (long_press_ms == 0) {
        long_press_ms = BUTTON_LONG_PRESS_MS;
    }
    /* Round up, so a threshold shorter than one poll interval still needs a
       whole sample rather than firing on the press itself. */
    s_long_ticks = (int)((long_press_ms + BUTTON_POLL_MS - 1) / BUTTON_POLL_MS);
    /* 0 stays 0: that is the documented way to turn the gesture off, and it must
       not round up to one tick and start deferring short presses.

       The window is measured to the point where the second press is *debounced*,
       not to the contact closing, so the usable window is BUTTON_DEBOUNCE_MS
       shorter than the number asked for -- 300 ms here behaves like ~260 ms. That
       is deliberate: the alternative is timing from a raw edge that might be
       bounce, and the short press it would race is the one gesture that has to
       stay reliable. */
    s_click_ticks = double_click_ms
                        ? (int)((double_click_ms + BUTTON_POLL_MS - 1) / BUTTON_POLL_MS)
                        : 0;

    uint64_t pin_mask       = 0;
    uint64_t pull_up_mask   = 0;
    uint64_t pull_down_mask = 0;
    for (size_t i = 0; i < BUTTON_N; i++) {
        const uint64_t bit = 1ULL << s_desc[i].gpio;
        pin_mask |= bit;
        if (s_desc[i].internal_pull) {
            /* Pull towards the idle level, i.e. away from the active one. */
            if (s_desc[i].active_level == 0) {
                pull_up_mask |= bit;
            } else {
                pull_down_mask |= bit;
            }
        }
    }

    /* Three gpio_config() calls rather than one, because pull_up_en and
       pull_down_en apply to every pin in the mask and the keys disagree about
       them. Pins needing no internal pull are configured first. */
    const uint64_t no_pull_mask = pin_mask & ~(pull_up_mask | pull_down_mask);
    const struct {
        uint64_t          mask;
        gpio_pullup_t     up;
        gpio_pulldown_t   down;
    } groups[] = {
        { no_pull_mask,   GPIO_PULLUP_DISABLE, GPIO_PULLDOWN_DISABLE },
        { pull_up_mask,   GPIO_PULLUP_ENABLE,  GPIO_PULLDOWN_DISABLE },
        { pull_down_mask, GPIO_PULLUP_DISABLE, GPIO_PULLDOWN_ENABLE  },
    };
    for (size_t g = 0; g < sizeof(groups) / sizeof(groups[0]); g++) {
        if (groups[g].mask == 0) {
            continue;
        }
        const gpio_config_t cfg = {
            .pin_bit_mask = groups[g].mask,
            .mode         = GPIO_MODE_INPUT,
            .pull_up_en   = groups[g].up,
            .pull_down_en = groups[g].down,
            .intr_type    = GPIO_INTR_DISABLE,
        };
        ESP_RETURN_ON_ERROR(gpio_config(&cfg), TAG, "button gpio config failed");
    }

    s_cb        = cb;
    s_user_data = user_data;

    /* Seed each key from its current level, so a key already held at startup is
       not mistaken for a fresh press on the first sample. */
    for (size_t i = 0; i < BUTTON_N; i++) {
        const bool now = read_raw(&s_desc[i]);
        s_state[i] = (button_state_t){
            .stable     = now,
            .candidate  = now,
            .same_count = BUTTON_DEBOUNCE_TICKS,
            .held_ticks = 0,
            /* Suppress the event for a key held through init: we do not know how
               long it has been down, and the hold predates any handler. */
            .reported   = now,
        };
        s_pressed[s_desc[i].id] = now;
    }

    /* The callback may take the LVGL mutex and talk to I2C, so this needs a
       real stack, not a minimal one. */
    BaseType_t ok = xTaskCreate(button_task, "bsp_button", 3072, NULL, 4, &s_task);
    if (ok != pdPASS) {
        s_cb   = NULL;
        s_task = NULL;
        ESP_RETURN_ON_FALSE(false, ESP_ERR_NO_MEM, TAG, "button task create failed");
    }

    for (size_t i = 0; i < BUTTON_N; i++) {
        ESP_LOGI(TAG, "key '%s' on GPIO%d, active %s, long press %s, double click %s",
                 s_desc[i].name, (int)s_desc[i].gpio,
                 s_desc[i].active_level ? "high" : "low",
                 s_desc[i].wants_long ? "enabled" : "n/a (PMIC owns the hold)",
                 (s_desc[i].wants_double && s_click_ticks > 0) ? "enabled" : "off");
    }
    ESP_LOGI(TAG, "%d key(s) ready (long press at %u ms, double click window %u ms)",
             (int)BUTTON_N, (unsigned)long_press_ms, (unsigned)double_click_ms);
    return ESP_OK;
}

bool bsp_button_is_pressed(bsp_button_id_t id)
{
    if ((unsigned)id >= BSP_BUTTON_COUNT) {
        return false;
    }
    return s_pressed[id];
}

#else /* no keys fitted */

esp_err_t bsp_button_init(bsp_button_cb_t cb, uint32_t long_press_ms,
                          uint32_t double_click_ms, void *user_data)
{
    (void)cb; (void)long_press_ms; (void)double_click_ms; (void)user_data;
    ESP_LOGD(TAG, "no keys on this board profile");
    return ESP_ERR_NOT_SUPPORTED;
}

bool bsp_button_is_pressed(bsp_button_id_t id) { (void)id; return false; }

#endif
