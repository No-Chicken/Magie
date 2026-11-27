#ifndef SVC_APPS_WIRE_H
#define SVC_APPS_WIRE_H
#include "svc_apps_runtime_profile.h"
#include <stddef.h>

/* 应用管理协议的多字节整数均为小端序。 */
uint16_t svc_apps_get16(const uint8_t *p);
uint32_t svc_apps_get32(const uint8_t *p);
uint64_t svc_apps_get64(const uint8_t *p);
void svc_apps_put16(uint8_t *p, uint16_t v);
void svc_apps_put32(uint8_t *p, uint32_t v);
void svc_apps_put64(uint8_t *p, uint64_t v);
bool svc_apps_decode_id(const uint8_t *p, uint32_t len, tinyrt_package_id_t *id);
void svc_apps_encode_info(uint8_t *p, const tinyrt_app_info_t *app);

/* Writes a payload excluding the management status u16. Output remains zero on
 * invalid input. Callers only pass metadata authenticated by manager_list. */
tinyrt_status_t svc_apps_wire_app_info(const tinyrt_package_metadata_t *,
                                     uint16_t schema,uint8_t *,size_t,uint16_t *);
tinyrt_status_t svc_apps_wire_runtime_info(uint8_t *,size_t,uint16_t *);
#endif
