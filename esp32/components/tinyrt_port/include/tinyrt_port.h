#pragma once
#include "tinyrt_store.h"
/* 启动时串行调用；之后仅由应用worker持有。 */
tinyrt_status_t tinyrt_port_init(tinyrt_store_io_t *io);
tinyrt_status_t tinyrt_port_kv_load(const char *app_id, uint32_t *mask, int32_t values[16]);
tinyrt_status_t tinyrt_port_kv_save(const char *app_id, uint32_t mask, const int32_t values[16]);
/* 新安装（目录中不存在app_id）必须先clear成功，才可创建安装事务。
 * 更新保留存档；卸载后重装会重走clear，覆盖掉电导致的遗留值。 */
tinyrt_status_t tinyrt_port_kv_clear(const char *app_id);
