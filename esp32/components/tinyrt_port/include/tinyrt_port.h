#pragma once
#include "tinyrt_store.h"
/* 启动时串行调用；之后仅由应用worker持有。 */
tinyrt_status_t tinyrt_port_init(tinyrt_store_io_t *io);
tinyrt_status_t tinyrt_port_kv_load(const char *app_id, uint32_t *mask, int32_t values[16]);
tinyrt_status_t tinyrt_port_kv_save(const char *app_id, uint32_t mask, const int32_t values[16]);
tinyrt_status_t tinyrt_port_kv_load_extended(const char *id, uint32_t *mask, int32_t values[TINYRT_KV_KEYS_MAX]);
tinyrt_status_t tinyrt_port_kv_save_extended(const char *id, uint32_t mask, const int32_t values[TINYRT_KV_KEYS_MAX]);
/* 新安装（目录中不存在app_id）必须先clear成功，才可创建安装事务。
 * 更新保留存档；卸载后重装会重走clear，覆盖掉电导致的遗留值。 */
tinyrt_status_t tinyrt_port_kv_clear(const char *app_id);
#define TINYRT_PORT_BLOB_MAX 8192u
/* Missing/empty reads return 0; short buffers and lengths over 8192 return -2.
 * Other failures return -1. A short read leaves the destination untouched. */
int32_t tinyrt_port_blob_read(const char *app_id, void *dst, uint32_t length);
int32_t tinyrt_port_blob_write(const char *app_id, const void *src, uint32_t length);
/* Estimate a writable blob payload in bytes without writing. Return 0 if unavailable. */
uint32_t tinyrt_port_blob_available(void);

/* Commit the complete latest KV and blob snapshot in one NVS record. */
tinyrt_status_t tinyrt_port_save_state(const char *id, uint32_t mask, const int32_t *values,
                                       const void *blob, uint32_t length);
