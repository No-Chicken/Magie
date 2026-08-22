#pragma once

/*
 * Start the PMIC monitor task.
 *
 * Also owns the AXP2101's one-time DIY configuration (charge current, power-key
 * hold times, low-battery protection). That lives here rather than in the BSP
 * because those are product decisions -- which cell is fitted, how long a hold
 * should feel like -- not properties of the chip. See the knobs at the top of
 * task_pmic.c.
 *
 * Feeds two channels: app_snapshot_battery_publish() with the percentage for the
 * pull-down bar, and two broadcasts -- APP_EVT_LOW_BATTERY when the charge drops
 * past the warning level, APP_EVT_CHARGING_CHANGED when the charger is plugged or
 * unplugged. Exits quietly if no PMIC responds.
 */
void task_pmic_start(void);
