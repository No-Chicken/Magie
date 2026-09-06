/* 番茄钟：单调时钟计时，配置与运行状态只保存在 RAM。 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SVC_POMODORO_FOCUS,
    SVC_POMODORO_BREAK,
    SVC_POMODORO_LONG_BREAK,
} svc_pomodoro_phase_t;

typedef struct {
    svc_pomodoro_phase_t phase;
    bool running;
    uint32_t remaining_seconds;
    uint32_t duration_seconds;
    uint8_t focus_ordinal; /* 当前专注轮次 1..4；休息阶段对应刚完成的轮次。 */
} svc_pomodoro_status_t;

/* 可从任务同步调用；只做 RAM 计算，无硬件访问。阶段结束后自动停止。 */
esp_err_t svc_pomodoro_status_get(svc_pomodoro_status_t *out);
esp_err_t svc_pomodoro_start(void);
esp_err_t svc_pomodoro_pause(void);
/* 停止并重置当前阶段剩余时间，保留阶段、轮次和各阶段设置。 */
esp_err_t svc_pomodoro_reset(void);
/* 可改 1..5999 秒；当前阶段须先暂停，修改后重置剩余时间，不切换阶段。 */
esp_err_t svc_pomodoro_duration_set(svc_pomodoro_phase_t phase, uint32_t seconds);

#ifdef __cplusplus
}
#endif
