/* 运行真实按键任务，用可控 GPIO 边沿和通知驱动状态机。 */
#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bsp_button.h"
#include "bsp_private.h"
#include "boards/board_select.h"
#include "freertos/task.h"

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %d: %s\n", __LINE__, #c); exit(1); } } while (0)
enum { TASK_IDLE = 1, TASK_BUDGET };
static jmp_buf task_exit;
static void (*task_entry)(void *);
static unsigned ticks_left, clock_ms, gpio_reads, notifications, irq_wakes, task_wakes;
static unsigned service_failure, add_failure, task_failure, add_count;
static unsigned wakeup_failure, wakeup_count, arm_failure, arm_count;
static bool levels[64], irq_enabled[64], wakeup_enabled[64];
static int irq_type[64];
static bool edge_after_read, press_on_arm;
static int dispatched_pin = -1;
static void fire_level_irq(gpio_num_t pin);
static void (*irq_handlers[64])(void *);
static void *irq_args[64];
static unsigned event_count[BSP_BUTTON_COUNT][BSP_BUTTON_EVENT_POWER_UP + 1];
static unsigned last_event_ms;
static int task_token;

esp_err_t gpio_config(const gpio_config_t *cfg)
{
    CHECK(cfg->mode == GPIO_MODE_INPUT && cfg->intr_type == GPIO_INTR_DISABLE);
    return ESP_OK;
}
int gpio_get_level(gpio_num_t pin)
{
    gpio_reads++;
    bool value = levels[pin];
    if (edge_after_read && pin == BOARD_BUTTON_POWER_GPIO) {
        edge_after_read = false;
        levels[BOARD_BUTTON_GPIO] = BOARD_BUTTON_ACTIVE_LEVEL;
        CHECK(irq_enabled[BOARD_BUTTON_GPIO]);
        fire_level_irq(BOARD_BUTTON_GPIO);
    }
    return value;
}
static bool active_level(gpio_num_t pin)
{ return pin == BOARD_BUTTON_GPIO ? BOARD_BUTTON_ACTIVE_LEVEL : BOARD_BUTTON_POWER_ACTIVE_LEVEL; }
static void fire_level_irq(gpio_num_t pin)
{
    if (!irq_enabled[pin] || levels[pin] != active_level(pin)) return;
    CHECK(irq_handlers[pin]);
    dispatched_pin = pin;
    irq_handlers[pin](irq_args[pin]);
    CHECK(!irq_enabled[pin]);
    dispatched_pin = -1;
}
esp_err_t gpio_set_intr_type(gpio_num_t pin, int type)
{ (void)pin; (void)type; CHECK(false); return ESP_FAIL; }
esp_err_t gpio_wakeup_enable(gpio_num_t pin, int type)
{
    CHECK(type == (active_level(pin) ? GPIO_INTR_HIGH_LEVEL : GPIO_INTR_LOW_LEVEL));
    if (++wakeup_count == wakeup_failure) return ESP_FAIL;
    irq_type[pin] = type; wakeup_enabled[pin] = true; return ESP_OK;
}
esp_err_t gpio_wakeup_disable(gpio_num_t pin) { wakeup_enabled[pin] = false; return ESP_OK; }
esp_err_t gpio_intr_enable(gpio_num_t pin)
{
    if (++arm_count == arm_failure) return ESP_FAIL;
    CHECK(wakeup_enabled[pin]);
    CHECK(irq_type[pin] == (active_level(pin) ? GPIO_INTR_HIGH_LEVEL : GPIO_INTR_LOW_LEVEL));
    if (press_on_arm && pin == BOARD_BUTTON_GPIO) {
        press_on_arm = false; levels[pin] = active_level(pin);
    }
    irq_enabled[pin] = true; fire_level_irq(pin); return ESP_OK;
}
esp_err_t gpio_intr_disable(gpio_num_t pin) { irq_enabled[pin] = false; return ESP_OK; }
esp_err_t bsp_priv_gpio_isr_init(void) { return service_failure ? ESP_FAIL : ESP_OK; }
esp_err_t gpio_isr_handler_add(gpio_num_t pin, void (*fn)(void *), void *arg)
{
    if (++add_count == add_failure) return ESP_FAIL;
    CHECK(!irq_handlers[pin]); irq_handlers[pin] = fn; irq_args[pin] = arg; return ESP_OK;
}
esp_err_t gpio_isr_handler_remove(gpio_num_t pin) { irq_handlers[pin] = NULL; return ESP_OK; }
BaseType_t xTaskCreate(void (*fn)(void *), const char *name, unsigned stack, void *arg,
                       unsigned priority, void *out)
{
    (void)name; (void)stack; (void)arg; (void)priority;
    if (task_failure) return pdFALSE;
    task_entry = fn; *(TaskHandle_t *)out = &task_token; return pdPASS;
}
void vTaskDelay(unsigned ticks)
{
    CHECK(ticks == 20);
    if (!ticks_left) longjmp(task_exit, TASK_BUDGET);
    ticks_left--; clock_ms += ticks;
}
uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t wait)
{
    CHECK(clear == pdTRUE && (wait == portMAX_DELAY || wait == 0));
    if (!wait && !notifications) return 0;
    if (!notifications) longjmp(task_exit, TASK_IDLE);
    unsigned value = notifications; notifications = 0; return value;
}
BaseType_t xTaskNotifyGive(TaskHandle_t task) { CHECK(task == &task_token); notifications++; return pdPASS; }
void vTaskNotifyGiveFromISR(TaskHandle_t task, BaseType_t *woken)
{ CHECK(task == &task_token); notifications++; *woken = pdTRUE; }
void bsp_power_wake(void) { task_wakes++; }
void bsp_power_wake_from_isr(void)
{ CHECK(dispatched_pin >= 0 && !irq_enabled[dispatched_pin]); irq_wakes++; }
static void on_button(bsp_button_id_t id, bsp_button_event_t event, void *arg)
{ CHECK(arg == &task_token); event_count[id][event]++; last_event_ms = clock_ms; }
static int run_ticks(unsigned count)
{
    ticks_left = count;
    int reason = setjmp(task_exit);
    if (!reason) task_entry(NULL);
    return reason;
}
static void edge(gpio_num_t pin, bool high)
{
    CHECK(levels[pin] != high); levels[pin] = high;
    fire_level_irq(pin);
}
static void user_press(void) { edge(BOARD_BUTTON_GPIO, BOARD_BUTTON_ACTIVE_LEVEL); }
static void user_release(void) { edge(BOARD_BUTTON_GPIO, !BOARD_BUTTON_ACTIVE_LEVEL); }
static void expect_idle(void)
{
    CHECK(run_ticks(4) == TASK_IDLE && bsp_button_sleep_ready());
    unsigned reads = gpio_reads;
    CHECK(run_ticks(4) == TASK_IDLE && gpio_reads == reads);
}
int main(int argc, char **argv)
{
    CHECK(argc == 2);
    levels[BOARD_BUTTON_GPIO] = !BOARD_BUTTON_ACTIVE_LEVEL;
    levels[BOARD_BUTTON_POWER_GPIO] = !BOARD_BUTTON_POWER_ACTIVE_LEVEL;
    CHECK(!bsp_button_sleep_ready());
    CHECK(!bsp_button_is_pressed(BSP_BUTTON_USER));
    if (!strcmp(argv[1], "startup_held") || !strcmp(argv[1], "task_failure"))
        levels[BOARD_BUTTON_GPIO] = BOARD_BUTTON_ACTIVE_LEVEL;
    if (!strcmp(argv[1], "irq_service_failure")) service_failure = 1;
    if (!strcmp(argv[1], "irq_add_failure")) add_failure = 2;
    if (!strcmp(argv[1], "irq_wakeup_failure")) wakeup_failure = 2;
    if (!strcmp(argv[1], "irq_init_arm_failure")) arm_failure = 2;
    if (!strcmp(argv[1], "task_failure")) {
        task_failure = 1;
        CHECK(bsp_button_init(on_button, 0, 300, &task_token) == ESP_ERR_NO_MEM);
        CHECK(!bsp_button_sleep_ready() && !bsp_button_is_pressed(BSP_BUTTON_USER));
        CHECK(!irq_enabled[BOARD_BUTTON_GPIO] && !irq_enabled[BOARD_BUTTON_POWER_GPIO]);
        CHECK(!irq_handlers[BOARD_BUTTON_GPIO] && !irq_handlers[BOARD_BUTTON_POWER_GPIO]);
        task_failure = 0; add_count = 0;
        levels[BOARD_BUTTON_GPIO] = !BOARD_BUTTON_ACTIVE_LEVEL;
    }
    CHECK(bsp_button_init(on_button, 0, 300, &task_token) == ESP_OK);
    CHECK(!bsp_button_sleep_ready());
    if (service_failure || add_failure || wakeup_failure || arm_failure) {
        CHECK(!irq_enabled[BOARD_BUTTON_GPIO] && !irq_enabled[BOARD_BUTTON_POWER_GPIO]);
        CHECK(!irq_handlers[BOARD_BUTTON_GPIO] && !irq_handlers[BOARD_BUTTON_POWER_GPIO]);
        CHECK(!wakeup_enabled[BOARD_BUTTON_GPIO] && !wakeup_enabled[BOARD_BUTTON_POWER_GPIO]);
        CHECK(run_ticks(4) == TASK_BUDGET && !bsp_button_sleep_ready());
        user_press(); CHECK(run_ticks(52) == TASK_BUDGET);
        CHECK(bsp_button_is_pressed(BSP_BUTTON_USER));
        CHECK(event_count[0][BSP_BUTTON_EVENT_LONG_PRESS] == 1);
        user_release(); CHECK(run_ticks(20) == TASK_BUDGET);
        CHECK(!bsp_button_is_pressed(BSP_BUTTON_USER) && !bsp_button_sleep_ready());
        CHECK(event_count[0][BSP_BUTTON_EVENT_SHORT_PRESS] == 0 && irq_wakes == 0);
        puts("BSP_BUTTON_IDLE PASS IRQ failure preserves polling input and blocks sleep");
        return 0;
    }
    if (!strcmp(argv[1], "startup_held")) {
        CHECK(run_ticks(60) == TASK_BUDGET && bsp_button_is_pressed(BSP_BUTTON_USER));
        CHECK(event_count[0][BSP_BUTTON_EVENT_LONG_PRESS] == 0);
        user_release(); expect_idle();
        CHECK(event_count[0][BSP_BUTTON_EVENT_SHORT_PRESS] == 0);
    }
    expect_idle();
    CHECK(wakeup_enabled[BOARD_BUTTON_GPIO] && wakeup_enabled[BOARD_BUTTON_POWER_GPIO]);
    if (!strcmp(argv[1], "irq_arm_failure")) {
        arm_failure = arm_count + 1;
        user_press(); CHECK(run_ticks(52) == TASK_BUDGET);
        user_release(); CHECK(run_ticks(20) == TASK_BUDGET);
        CHECK(!bsp_button_sleep_ready() && !bsp_button_is_pressed(BSP_BUTTON_USER));
        CHECK(!irq_handlers[BOARD_BUTTON_GPIO] && !irq_handlers[BOARD_BUTTON_POWER_GPIO]);
        CHECK(!wakeup_enabled[BOARD_BUTTON_GPIO] && !wakeup_enabled[BOARD_BUTTON_POWER_GPIO]);
        user_press(); CHECK(run_ticks(52) == TASK_BUDGET);
        CHECK(event_count[0][BSP_BUTTON_EVENT_LONG_PRESS] == 2);
        puts("BSP_BUTTON_IDLE PASS rearm failure preserves polling input and blocks sleep");
        return 0;
    }
    user_press();
    CHECK(irq_wakes > 0 && !bsp_button_sleep_ready());
    CHECK(run_ticks(1) == TASK_BUDGET && !bsp_button_is_pressed(BSP_BUTTON_USER));
    CHECK(!bsp_button_sleep_ready());
    CHECK(run_ticks(1) == TASK_BUDGET && bsp_button_is_pressed(BSP_BUTTON_USER));
    user_release(); CHECK(run_ticks(2) == TASK_BUDGET);
    CHECK(event_count[0][BSP_BUTTON_EVENT_SHORT_PRESS] == 0 && !bsp_button_sleep_ready());
    unsigned released_ms = clock_ms;
    CHECK(run_ticks(14) == TASK_BUDGET);
    CHECK(event_count[0][BSP_BUTTON_EVENT_SHORT_PRESS] == 0);
    expect_idle(); CHECK(event_count[0][BSP_BUTTON_EVENT_SHORT_PRESS] == 1);
    CHECK(last_event_ms - released_ms == 300);

    user_press(); CHECK(run_ticks(2) == TASK_BUDGET);
    unsigned pressed_ms = clock_ms;
    unsigned held_irq_wakes = irq_wakes;
    CHECK(run_ticks(49) == TASK_BUDGET);
    CHECK(!irq_enabled[BOARD_BUTTON_GPIO] && irq_wakes == held_irq_wakes);
    CHECK(event_count[0][BSP_BUTTON_EVENT_LONG_PRESS] == 0);
    CHECK(run_ticks(1) == TASK_BUDGET);
    CHECK(event_count[0][BSP_BUTTON_EVENT_LONG_PRESS] == 1 && last_event_ms - pressed_ms == 1000);
    user_release(); expect_idle(); CHECK(event_count[0][BSP_BUTTON_EVENT_SHORT_PRESS] == 1);

    user_press(); CHECK(run_ticks(2) == TASK_BUDGET);
    user_release(); CHECK(run_ticks(2) == TASK_BUDGET);
    CHECK(run_ticks(5) == TASK_BUDGET);
    user_press(); CHECK(run_ticks(2) == TASK_BUDGET);
    CHECK(event_count[0][BSP_BUTTON_EVENT_DOUBLE_PRESS] == 1);
    CHECK(run_ticks(55) == TASK_BUDGET);
    CHECK(event_count[0][BSP_BUTTON_EVENT_LONG_PRESS] == 1);
    user_release(); expect_idle();
    CHECK(event_count[0][BSP_BUTTON_EVENT_SHORT_PRESS] == 1);

    edge(BOARD_BUTTON_POWER_GPIO, BOARD_BUTTON_POWER_ACTIVE_LEVEL);
    CHECK(run_ticks(2) == TASK_BUDGET);
    edge(BOARD_BUTTON_POWER_GPIO, !BOARD_BUTTON_POWER_ACTIVE_LEVEL);
    expect_idle();
    CHECK(event_count[1][BSP_BUTTON_EVENT_POWER_DOWN] == 1 && event_count[1][BSP_BUTTON_EVENT_POWER_UP] == 1);
    /* 最后一次裸读后到来的 GPIO 边沿必须阻止发布空闲。 */
    edge_after_read = true;
    edge(BOARD_BUTTON_POWER_GPIO, BOARD_BUTTON_POWER_ACTIVE_LEVEL);
    edge(BOARD_BUTTON_POWER_GPIO, !BOARD_BUTTON_POWER_ACTIVE_LEVEL);
    CHECK(run_ticks(1) == TASK_BUDGET && !bsp_button_sleep_ready());
    CHECK(run_ticks(2) == TASK_BUDGET && bsp_button_is_pressed(BSP_BUTTON_USER));
    CHECK(run_ticks(50) == TASK_BUDGET);
    user_release(); expect_idle();

    /* CAS 发布空闲后、重新启用 IRQ 前按下，也必须立即触发 pending。 */
    press_on_arm = true;
    edge(BOARD_BUTTON_POWER_GPIO, BOARD_BUTTON_POWER_ACTIVE_LEVEL);
    edge(BOARD_BUTTON_POWER_GPIO, !BOARD_BUTTON_POWER_ACTIVE_LEVEL);
    CHECK(run_ticks(1) == TASK_BUDGET && !bsp_button_sleep_ready());
    CHECK(!irq_enabled[BOARD_BUTTON_GPIO]);
    CHECK(run_ticks(2) == TASK_BUDGET && bsp_button_is_pressed(BSP_BUTTON_USER));
    CHECK(run_ticks(50) == TASK_BUDGET);
    user_release(); expect_idle();

#if CONFIG_MAGIE_EEDB
    unsigned wakes = task_wakes;
    bsp_button_inject(BSP_BUTTON_USER, true);
    CHECK(task_wakes == wakes + 1 && !bsp_button_sleep_ready());
    CHECK(run_ticks(2) == TASK_BUDGET && bsp_button_is_pressed(BSP_BUTTON_USER));
    CHECK(run_ticks(50) == TASK_BUDGET);
    bsp_button_inject(BSP_BUTTON_USER, false);
    CHECK(!bsp_button_sleep_ready()); expect_idle();
    CHECK(!bsp_button_is_pressed(BSP_BUTTON_USER));
#endif
    puts("BSP_BUTTON_IDLE PASS first press, 40ms debounce, 1000ms hold, 300ms click, double click, idle return");
    return 0;
}
