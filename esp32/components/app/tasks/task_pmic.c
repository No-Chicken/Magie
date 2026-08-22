/*
 * PMIC task: reads the AXP2101 and configures it.
 *
 * Polled at a human rate. Battery charge does not change fast enough to justify
 * anything else, and the alternative -- the PMIC's own IRQ on GPIO45 -- is not
 * usable: the pinned XPowersLib reads the interrupt status registers in the
 * wrong byte order, which breaks every isXxxIrq(). See the comment at the top of
 * bsp_pmic.cpp.
 *
 * Two channels out:
 *  - app_snapshot_battery_publish() with the percentage, for the pull-down bar.
 *    A snapshot rather than the UI queue: only the newest reading means anything,
 *    and a consumer that fell behind should see "now", not a backlog.
 *  - APP_EVT_LOW_BATTERY once when the charge falls past the warning level, and
 *    APP_EVT_CHARGING_CHANGED when the charger is plugged or unplugged. Both are
 *    discrete state changes, which is why they are broadcasts and not queue
 *    fields -- the UI wants to react once, not to be told every 5 s.
 *
 * Nothing here touches LVGL, so no display lock is involved.
 */
#include "task_pmic.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "app_bridge.h"
#include "bsp_eebadge.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "task_pmic";

/*
 * Poll interval. 5 s: the percentage moves by less than 1% in that time on any
 * plausible load, and plugging a charger in shows up within one period, which is
 * fast enough for a status bar nobody is staring at.
 */
#define PMIC_POLL_MS            (5000)

/* ---------------------------------------------------------------------------
 * DIY configuration, applied once at start-up.
 *
 * These live here rather than in the BSP because every one of them is a product
 * decision -- which cell is fitted, how long a hold should feel like -- not a
 * property of the AXP2101. The BSP exposes the knob; this task decides the value.
 *
 * All of them persist in the PMIC's registers across a power-off (it stays alive
 * on VRTC) but reset when the battery is physically disconnected, which is why
 * they are re-applied on every boot instead of being set once by hand.
 * ------------------------------------------------------------------------- */

/*
 * Charge current limit, mA. Rounded DOWN to the chip's nearest step by the BSP.
 *
 * The charger is configured for switching (SW) mode, not linear, so the upper
 * steps are thermally usable -- a linear charger would dissipate
 * (Vbus - Vbat) x I inside the PMIC package and force a low setting regardless
 * of what the cell could take. That makes the cell, not the PMIC's heat, the
 * only thing limiting this number.
 *
 * 300 mA is deliberately conservative because the fitted cell's capacity is not
 * recorded anywhere in this repo. The rule of thumb is 0.5C -- so 300 mA suits a
 * 600 mAh or larger pack. Raise it once the cell is known: charging a small pouch
 * cell above its rated current is how they swell.
 */
#define PMIC_CHARGE_CURRENT_MA  (300)

/*
 * Power-key hold times.
 *
 * On this board the key is wired to the PMIC's PWRON and enforced entirely in
 * hardware, so these work even though firmware cannot read the key at all (the
 * GPIO3 sense path through Q1 sits at 0.98 V, under the MOSFET threshold -- see
 * board.h). A long press powers the badge on and off; these two values are what
 * "long" means.
 *
 * 512 ms to turn on: long enough that the badge does not wake in a bag, short
 * enough not to feel broken. 4 s to force off: still comfortably longer than any
 * deliberate on-press, so the two gestures cannot be confused, and short enough
 * that the badge feels responsive when it has to be killed by hand.
 *
 * Note what this threshold competes with: the firmware's own orderly shutdown
 * (svc_power_off) runs in software, so a hardware cut this short can win the race
 * if the user holds through a UI shutdown. That is the intended trade -- the
 * hardware cut is the escape hatch for a hung firmware, and 4 s makes it usable
 * without a stopwatch. Raise it to 6s/8s if the orderly path grows work that must
 * not be interrupted (flushing NVS, closing a file).
 */
#define PMIC_PRESS_ON           BSP_PMIC_PRESS_ON_512MS
#define PMIC_PRESS_OFF          BSP_PMIC_PRESS_OFF_4S

/*
 * Low-battery protection, in percent. Enforced by the PMIC in hardware, so it
 * still works if this firmware hangs -- which is the entire point, because
 * over-discharging a lithium cell is irreversible damage and a polling task is
 * not a safety mechanism.
 *
 * 15% warns while there is still time to react; 5% cuts power. Not 0%: the gauge
 * is an estimate, and the margin is what covers its error.
 */
#define PMIC_WARN_PERCENT       (15)
#define PMIC_SHUTDOWN_PERCENT   (5)

/*
 * Periodic full-status log. Left on at 30 s for now: the PMIC has never been
 * exercised on hardware, and this is what makes a USB plug/unplug test readable
 * on a serial monitor. Set to 0 once charging and the gauge are confirmed.
 */
#define PMIC_LOG_PERIOD_MS      (30000)

/* Apply the knobs above. Failures are warnings, not fatal: a badge that cannot
   set its charge current should still report its battery level. */
static void apply_config(void)
{
    esp_err_t err = bsp_pmic_set_charge_current(PMIC_CHARGE_CURRENT_MA);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "charge current not set: %s", esp_err_to_name(err));
    }

    err = bsp_pmic_set_key_timing(PMIC_PRESS_ON, PMIC_PRESS_OFF);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "key timing not set: %s", esp_err_to_name(err));
    }

    err = bsp_pmic_set_battery_protection(PMIC_WARN_PERCENT, PMIC_SHUTDOWN_PERCENT);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "battery protection not armed: %s", esp_err_to_name(err));
    }

    /* Read back rather than trusting the writes: these registers survive a
       power-off, so a mismatch here is the difference between "we set it" and
       "it was already like that", and that is worth seeing during bring-up. */
    ESP_LOGI(TAG, "charge current limit reads back as %d mA",
             bsp_pmic_get_charge_current());
}

static void pmic_task(void *arg)
{
    (void)arg;

    if (bsp_pmic_init() != ESP_OK) {
        /* Either the board profile has no PMIC or the part did not answer.
           Neither fixes itself -- the chip is soldered down -- so there is no
           point retrying. bsp_pmic_init() already logged the specific reason. */
        ESP_LOGE(TAG, "PMIC unavailable, battery reporting disabled");
        vTaskDelete(NULL);
        return;
    }

    apply_config();

    /* Latched so the warning fires on the way down and not once per poll. Reset
       when the charge recovers past the threshold, so unplugging a charger later
       warns again. */
    bool warned = false;
    uint32_t since_log = PMIC_LOG_PERIOD_MS;   /* log the first sample */

    /* Previous charger state, for edge detection. Seeded from the first real
       reading rather than to a guess, so boot does not fabricate a transition --
       hence the separate "have we read once yet" flag instead of an initial
       value. */
    bool had_charge_state = false;
    app_charging_t last_charge = { 0 };

    while (true) {
        bsp_pmic_status_t st;
        esp_err_t err = bsp_pmic_get_status(&st);
        if (err != ESP_OK) {
            /* A failed read is a bus hiccup; the display's touch controller and
               four other parts share this bus. Skip the sample. */
            ESP_LOGW(TAG, "status read failed: %s", esp_err_to_name(err));
            vTaskDelay(pdMS_TO_TICKS(PMIC_POLL_MS));
            continue;
        }

        /* Channel 2: the charger came or went. Edge-triggered, so the UI is told
           once per plug event instead of once per poll. Both fields are compared
           because they answer different questions -- a full battery on USB is
           usb_present with charging false, and that is worth a different icon.

           Posting the address of a stack local is safe: esp_event_post copies
           data_size bytes into the loop's queue, so the handler reads the copy
           and never this frame. */
        const app_charging_t chg = {
            .usb_present = st.vbus_present,
            .charging    = st.charging,
        };
        if (!had_charge_state) {
            /* First reading: adopt it as the baseline and announce it, so a badge
               booted with the cable already in still shows the charging icon. */
            had_charge_state = true;
            last_charge      = chg;
            app_event_post(APP_EVT_CHARGING_CHANGED, &chg, sizeof(chg));
        } else if (chg.usb_present != last_charge.usb_present ||
                   chg.charging    != last_charge.charging) {
            last_charge = chg;
            ESP_LOGI(TAG, "charger %s, %s",
                     chg.usb_present ? "in" : "out",
                     chg.charging ? "charging" : "not charging");
            app_event_post(APP_EVT_CHARGING_CHANGED, &chg, sizeof(chg));
        }

        /* Channel 3: the number the status bar draws. A snapshot, not the queue --
           only the newest percentage means anything, and a UI that fell behind
           should show "now" rather than work through a backlog.

           Published even when it is -1 (no battery fitted, running on USB): that
           is a real state the UI needs to distinguish from "not read yet", and
           swallowing it here would leave a consumer waiting forever for a value
           that is never coming. */
        const app_battery_t batt = {
            .percent      = st.battery_percent,
            .timestamp_ms = (uint32_t)(esp_timer_get_time() / 1000),
        };
        app_snapshot_battery_publish(&batt);

        if (st.battery_percent >= 0) {
            /* Channel 2: the discrete warning. Not raised while charging -- the
               charge is on its way up, and a "battery low" toast with the cable
               plugged in is noise. */
            if (!st.charging && st.battery_percent <= PMIC_WARN_PERCENT) {
                if (!warned) {
                    warned = true;
                    ESP_LOGW(TAG, "battery low: %d%%", st.battery_percent);
                    app_event_post(APP_EVT_LOW_BATTERY, NULL, 0);
                }
            } else if (st.battery_percent > PMIC_WARN_PERCENT) {
                warned = false;
            }
        }

#if PMIC_LOG_PERIOD_MS
        since_log += PMIC_POLL_MS;
        if (since_log >= PMIC_LOG_PERIOD_MS) {
            since_log = 0;
            ESP_LOGI(TAG, "batt %d%% %dmV %s | vbus %s | %s",
                     st.battery_percent, st.battery_mv,
                     st.battery_connected ? "connected" : "absent",
                     st.vbus_present ? "in" : "out",
                     bsp_pmic_charge_state_str(st.charge_state));
        }
#else
        (void)since_log;
#endif

        vTaskDelay(pdMS_TO_TICKS(PMIC_POLL_MS));
    }
}

void task_pmic_start(void)
{
    /* Priority 4 matches the other business tasks: above idle, below the LVGL
       adapter. Mostly blocked on a 5 s delay, so the stack is only sized for the
       I2C path and the log line. */
    xTaskCreate(pmic_task, "pmic", 3072, NULL, 4, NULL);
}
