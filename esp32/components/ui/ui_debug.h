#pragma once
#include "sdkconfig.h"
#if CONFIG_EEBADGE_EEDB
/* EEDB 调试桥的 ui 侧：虚拟触摸、截屏、控件树与 DEV 角标。在 ui_init() 里持显示锁调用。 */
void ui_debug_init(void);
#endif
