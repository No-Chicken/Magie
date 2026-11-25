#ifndef SVC_APPS_WIRE_H
#define SVC_APPS_WIRE_H
#include "svc_apps_runtime_profile.h"
#include <stddef.h>
/* Writes a payload excluding the management status u16. Output remains zero on
 * invalid input. Callers only pass metadata authenticated by manager_list. */
tinyrt_status_t svc_apps_wire_app_info(const tinyrt_package_metadata_t *,
                                     uint16_t schema,uint8_t *,size_t,uint16_t *);
tinyrt_status_t svc_apps_wire_runtime_info(uint8_t *,size_t,uint16_t *);
#endif
