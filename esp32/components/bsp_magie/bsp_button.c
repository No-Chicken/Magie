/*
 * BSP 的用户键部分：SoC 能读到的所有按键。
 *
 * 所有键空闲时任务阻塞等 GPIO 有效电平；有按压、消抖或双击等待时，每 20 ms 采样。
 * 中断关闭本引脚 IRQ 后通知任务和电源管理，回调仍在任务里运行，允许阻塞和使用 I2C。
 * 一个任务采所有键，共用采样间隔和消抖窗口。
 *
 * 识别三种手势：短按、双击、长按，一次物理动作只出一个事件。长按和双击在键还按着的
 * 时候就发，因为到那时用户的意图已经确定了；只有短按不得不等，它要等过双击窗口 ——
 * 在那之前它都可能只是一次双击的前半段。
 *
 * 有哪些键、有效电平是高还是低、要不要开内部上拉，全部来自板型配置 —— 见 board.h，
 * 电源键那个反相的读法在那里讲清楚了。
 */
#include "sdkconfig.h"

#include <stdatomic.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_log.h"

#include "bsp_button.h"
#include "bsp_power.h"
#include "bsp_private.h"
#include "boards/board_select.h"

static const char *TAG = "bsp_button";

/* 两个键都没装的板型仍然能编过：下面那张表会是空的，每个入口函数都退化成空操作。 */
#if BOARD_HAS_BUTTON || BOARD_HAS_BUTTON_POWER

/* 活动期间每 20 ms 采一次，沿用手势状态机的时间基准。 */
#define BUTTON_POLL_MS          (20)
/* 一个电平必须稳这么久才算数。每个键上的 RC 滤波已经干掉了大部分抖动；这里兜住剩下的。 */
#define BUTTON_DEBOUNCE_MS      (40)
/* 调用方传 0 时用这个。它不是板子的属性 —— 按住多久才让人觉得「是故意的」是个 UX
   决策，所以调用方可以通过 bsp_button_init() 覆盖它。 */
#define BUTTON_LONG_PRESS_MS    (1000)

#define BUTTON_DEBOUNCE_TICKS   (BUTTON_DEBOUNCE_MS / BUTTON_POLL_MS)

/* 一个键的固定描述，直接来自板型配置。 */
typedef struct {
    bsp_button_id_t id;
    gpio_num_t      gpio;
    int             active_level;
    bool            internal_pull;
    /* 电源键为 false：长按意味着 PMIC 在硬件层面断电，所以固件还在跑的时候根本到不了
       那个门限。在它上面报长按等于说谎。 */
    bool            wants_long;
    /* 按键分别配置，因为开了它就要让这个键的短按付出整个双击窗口的延迟。在驱动 UI 的
       那个键上值得，在电源键上不值得 —— 那里一次轻按该立刻生效，而且 PMIC 反正也在盯
       着同一个触点。 */
    bool            wants_double;
    const char     *name;          /* 只用于开机日志 */
} button_desc_t;

/* 一个键的消抖和计时状态。 */
typedef struct {
    bool stable;        /* 消抖后的电平：true == 按下              */
    bool candidate;     /* 当前正在确认的电平                      */
    int  same_count;    /* 与它一致的连续采样数                    */
    int  held_ticks;    /* `stable` 已经为 true 多久               */
    /* 这次按压已经产出过它的事件（长按或双击），所以松手时必须保持安静。名字取自这条
       规则而不是某一个事件，因为「键还按着就发」的两种手势都需要它。 */
    bool reported;
    bool click_pending; /* 一次松手正在等双击窗口过去              */
    int  click_ticks;   /* 已经等了多久                            */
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
static _Atomic(TaskHandle_t) s_task;
static bool            s_irq_ready;
/* 一个原子快照同时记录初始化、空闲与未处理输入，防止 ISR 和任务互相覆盖空闲判定。 */
enum { BUTTON_INITIALIZED = 1U, BUTTON_IDLE = 2U, BUTTON_PENDING = 4U };
static atomic_uint     s_status;
static int             s_long_ticks   = 0;
/* 0 表示彻底关掉双击识别，这也正是让短按在松手瞬间就发、不加任何延迟的开关。 */
static int             s_click_ticks  = 0;
/* 按身份索引；其他任务读取事件所用的同一份消抖状态。 */
static atomic_bool s_pressed[BSP_BUTTON_COUNT];

static void IRAM_ATTR button_irq(void *arg)
{
    const gpio_num_t gpio = (gpio_num_t)(uintptr_t)arg;
    /* 电平 IRQ 只报一次，保持按住时交给任务轮询，防止重复进入 ISR。 */
    (void)gpio_intr_disable(gpio);
    atomic_fetch_or_explicit(&s_status, BUTTON_PENDING, memory_order_seq_cst);
    bsp_power_wake_from_isr();
    TaskHandle_t task = atomic_load_explicit(&s_task, memory_order_seq_cst);
    if (task) {
        BaseType_t woken = pdFALSE;
        vTaskNotifyGiveFromISR(task, &woken);
        if (woken) portYIELD_FROM_ISR();
    }
}

#if CONFIG_MAGIE_EEDB
/* 调试桥注入的按压叠加在物理电平上，走同一套去抖与手势判定。 */
static atomic_bool s_injected[BSP_BUTTON_COUNT];
void bsp_button_inject(bsp_button_id_t id, bool pressed)
{
    if ((unsigned)id >= BSP_BUTTON_COUNT) return;
    atomic_store_explicit(&s_injected[id], pressed, memory_order_seq_cst);
    atomic_fetch_or_explicit(&s_status, BUTTON_PENDING, memory_order_seq_cst);
    bsp_power_wake();
    TaskHandle_t task = atomic_load_explicit(&s_task, memory_order_seq_cst);
    if (task) xTaskNotifyGive(task);
}
#endif

static inline bool read_raw(const button_desc_t *d)
{
    bool pressed = gpio_get_level(d->gpio) == d->active_level;
#if CONFIG_MAGIE_EEDB
    pressed = pressed || atomic_load_explicit(&s_injected[d->id], memory_order_seq_cst);
#endif
    return pressed;
}

static void emit(bsp_button_id_t id, bsp_button_event_t event)
{
    if (s_cb) {
        s_cb(id, event, s_user_data);
    }
}

/* 把一个键推进一个采样。从循环里拆出来，好让每个键的状态机读起来和只有一个键时一样。 */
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

    /* 只有稳够了时间的电平才推动状态。 */
    if (st->same_count >= BUTTON_DEBOUNCE_TICKS && st->candidate != st->stable) {
        st->stable       = st->candidate;
        atomic_store_explicit(&s_pressed[d->id], st->stable, memory_order_seq_cst);
        if (st->stable) {
            st->held_ticks = 0;
            if (st->click_pending) {
                /* 窗口内的第二次按下：这个手势是双击，而它现在就发而不是等松手，理由
                   和长按一样 —— 用户的意图已经确定。接着 `reported` 会同时压掉这次
                   松手本该产生的短按、以及继续按住会产生的长按，于是一次物理动作永远
                   只产出一个事件。 */
                st->click_pending = false;
                st->reported      = true;
                emit(d->id, BSP_BUTTON_EVENT_DOUBLE_PRESS);
            } else {
                st->reported = false;
            }
        } else if (!st->reported) {
            if (doubles) {
                /* 现在还没法归类：第二次按下可能还在路上。先攥着，交给下面那个计时器
                   去判。 */
                st->click_pending = true;
                st->click_ticks   = 0;
            } else {
                /* 在长按门限之前就松了，而且没有什么要等的：那就是一次短按。 */
                emit(d->id, BSP_BUTTON_EVENT_SHORT_PRESS);
            }
        }
        return;
    }

    if (st->click_pending && !st->stable) {
        /* 窗口过完了也没有第二次按下，那它终究还是一次单击。这就是双击手势要付的延迟。 */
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

static bool button_states_idle(void)
{
    for (size_t i = 0; i < BUTTON_N; i++) {
        const button_state_t *st = &s_state[i];
        if (st->stable || st->candidate || st->same_count < BUTTON_DEBOUNCE_TICKS ||
            st->click_pending) return false;
    }
    return true;
}

static void button_irq_remove(size_t count);

static void button_irq_arm(void)
{
    for (size_t i = 0; i < BUTTON_N; i++) {
        esp_err_t err = gpio_intr_enable(s_desc[i].gpio);
        if (err != ESP_OK) {
            button_irq_remove(BUTTON_N);
            ESP_LOGW(TAG, "button IRQ rearm failed (%s), keeping 20 ms polling", esp_err_to_name(err));
            return;
        }
    }
}

static void button_task(void *arg)
{
    (void)arg;

    while (true) {
        unsigned status = atomic_load_explicit(&s_status, memory_order_seq_cst);
        if ((status & (BUTTON_IDLE | BUTTON_PENDING)) == BUTTON_IDLE) {
            /* 通知有记忆：判定空闲到真正阻塞之间到来的按压也不会丢失。 */
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        }
        vTaskDelay(pdMS_TO_TICKS(BUTTON_POLL_MS));
        /* 活动期间合并重复通知，仍按原采样间隔推进计时。 */
        ulTaskNotifyTake(pdTRUE, 0);
        atomic_fetch_and_explicit(&s_status, ~(unsigned)(BUTTON_IDLE | BUTTON_PENDING), memory_order_seq_cst);
        for (size_t i = 0; i < BUTTON_N; i++) {
            button_poll_one(&s_desc[i], &s_state[i]);
        }
        if (s_irq_ready && button_states_idle()) {
            status = atomic_load_explicit(&s_status, memory_order_seq_cst);
            /* 先发布空闲再重新布防，期间按下的有效电平会立即把 pending 置上。 */
            while (!(status & BUTTON_PENDING)) {
                if (atomic_compare_exchange_weak_explicit(&s_status, &status, status | BUTTON_IDLE,
                                                         memory_order_seq_cst, memory_order_seq_cst)) {
                    button_irq_arm();
                    break;
                }
            }
        }
    }
}

static void button_irq_remove(size_t count)
{
    for (size_t i = 0; i < count; i++) {
        (void)gpio_intr_disable(s_desc[i].gpio);
        (void)gpio_isr_handler_remove(s_desc[i].gpio);
        (void)gpio_wakeup_disable(s_desc[i].gpio);
    }
    s_irq_ready = false;
    atomic_fetch_and_explicit(&s_status, ~(unsigned)BUTTON_IDLE, memory_order_seq_cst);
}

static void button_irq_init(void)
{
    esp_err_t err = bsp_priv_gpio_isr_init();
    size_t installed = 0;
    for (size_t i = 0; err == ESP_OK && i < BUTTON_N; i++) {
        err = gpio_isr_handler_add(s_desc[i].gpio, button_irq, (void *)(uintptr_t)s_desc[i].gpio);
        if (err != ESP_OK) break;
        installed++;
        /* IDF 的睡眠唤醒与运行时 IRQ 共用电平类型，统一配置成按下的有效电平。 */
        err = gpio_wakeup_enable(s_desc[i].gpio, s_desc[i].active_level
                                  ? GPIO_INTR_HIGH_LEVEL : GPIO_INTR_LOW_LEVEL);
        if (err == ESP_OK) err = gpio_intr_enable(s_desc[i].gpio);
    }
    if (err != ESP_OK) {
        button_irq_remove(installed);
        ESP_LOGW(TAG, "button IRQ unavailable (%s), keeping 20 ms polling", esp_err_to_name(err));
        return;
    }
    s_irq_ready = true;
}

esp_err_t bsp_button_init(bsp_button_cb_t cb, uint32_t long_press_ms,
                          uint32_t double_click_ms, void *user_data)
{
    if (atomic_load_explicit(&s_task, memory_order_seq_cst)) {
        /* 换个 handler 重新挂上是合法的，重启任务不是，所以只换回调。门限保持不动 ——
           在按压中途改它会让当前这个手势变得模棱两可。 */
        s_cb        = cb;
        s_user_data = user_data;
        return ESP_OK;
    }

    if (long_press_ms == 0) {
        long_press_ms = BUTTON_LONG_PRESS_MS;
    }
    /* 向上取整，这样比一个轮询间隔还短的门限也仍然要等满一个采样，而不是在按下瞬间就发。 */
    s_long_ticks = (int)((long_press_ms + BUTTON_POLL_MS - 1) / BUTTON_POLL_MS);
    /* 0 就保持 0：那是文档里关掉这个手势的方式，绝不能向上取整成一个 tick 而开始推迟
       短按。

       这个窗口是量到第二次按下被 *消抖确认* 的时刻，不是量到触点闭合，所以实际可用的
       窗口比要求的数值短 BUTTON_DEBOUNCE_MS —— 这里给 300 ms，表现得像 ~260 ms。这是
       故意的：另一种做法是从一个可能只是抖动的裸边沿开始计时，而它要抢的那个短按，恰
       恰是最需要可靠的手势。 */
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
            /* 往空闲电平方向拉，也就是背离有效电平的方向。 */
            if (s_desc[i].active_level == 0) {
                pull_up_mask |= bit;
            } else {
                pull_down_mask |= bit;
            }
        }
    }

    /* 分三次 gpio_config() 而不是一次，因为 pull_up_en / pull_down_en 是作用于 mask
       里所有引脚的，而这些键对它们的要求并不一致。不需要内部上下拉的引脚先配。 */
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
    /* 首轮必须扫描，覆盖装好 IRQ 前发生的电平变化。 */
    atomic_store_explicit(&s_status, 0, memory_order_seq_cst);

    /* 每个键都用它当前的电平做初值，这样开机时就已经按着的键不会在第一个采样里被误认为
       是一次新按下。 */
    for (size_t i = 0; i < BUTTON_N; i++) {
        const bool now = read_raw(&s_desc[i]);
        s_state[i] = (button_state_t){
            .stable     = now,
            .candidate  = now,
            .same_count = BUTTON_DEBOUNCE_TICKS,
            .held_ticks = 0,
            /* 压掉「跨过 init 一直按着」的键的事件：我们不知道它已经按了多久，而且这次
               按住早于任何 handler 存在。 */
            .reported   = now,
        };
        atomic_store_explicit(&s_pressed[s_desc[i].id], now, memory_order_seq_cst);
    }

    button_irq_init();

    /* 回调可能会取 LVGL 互斥锁、可能会走 I2C，所以这里要给一份真正够用的栈，不能给
       最小值。 */
    TaskHandle_t task = NULL;
    BaseType_t ok = xTaskCreate(button_task, "bsp_button", 3072, NULL, 4, &task);
    if (ok != pdPASS) {
        button_irq_remove(s_irq_ready ? BUTTON_N : 0);
        s_cb = NULL;
        s_user_data = NULL;
        atomic_store_explicit(&s_status, 0, memory_order_seq_cst);
        for (size_t i = 0; i < BSP_BUTTON_COUNT; i++) {
            atomic_store_explicit(&s_pressed[i], false, memory_order_seq_cst);
        }
        ESP_RETURN_ON_FALSE(false, ESP_ERR_NO_MEM, TAG, "button task create failed");
    }

    atomic_store_explicit(&s_task, task, memory_order_seq_cst);
    /* 若任务先运行并阻塞，补上句柄发布前 ISR 无法投递的通知。 */
    xTaskNotifyGive(task);
    atomic_fetch_or_explicit(&s_status, BUTTON_INITIALIZED, memory_order_seq_cst);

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
    return atomic_load_explicit(&s_pressed[id], memory_order_seq_cst);
}

bool bsp_button_user_available(void)
{
    return BOARD_HAS_BUTTON && (atomic_load(&s_status) & BUTTON_INITIALIZED);
}

bool bsp_button_sleep_ready(void)
{
    return atomic_load_explicit(&s_status, memory_order_seq_cst) ==
           (BUTTON_INITIALIZED | BUTTON_IDLE);
}

#else /* 这块板子没装按键 */

esp_err_t bsp_button_init(bsp_button_cb_t cb, uint32_t long_press_ms,
                          uint32_t double_click_ms, void *user_data)
{
    (void)cb; (void)long_press_ms; (void)double_click_ms; (void)user_data;
    ESP_LOGD(TAG, "no keys on this board profile");
    return ESP_ERR_NOT_SUPPORTED;
}

bool bsp_button_is_pressed(bsp_button_id_t id) { (void)id; return false; }
bool bsp_button_user_available(void) { return false; }
bool bsp_button_sleep_ready(void) { return true; }
#if CONFIG_MAGIE_EEDB
void bsp_button_inject(bsp_button_id_t id, bool pressed) { (void)id; (void)pressed; }
#endif

#endif
