#pragma once
#include "ble_ota.h"
#include "tinyrt_runtime.h"
#include "svc_apps_receiver.h"
const ble_ota_sink_t *svc_apps_sink(void);
/* Called by the platform BLE owner before ble_ota_start(). */
esp_err_t svc_apps_management_configure(void);
/* Worker-owned install observations; independent of the transport protocol. */
void svc_apps_receive_begin(const tinyrt_package_id_t *, uint32_t total);
void svc_apps_receive_written(uint32_t size);
void svc_apps_receive_verifying(void);
void svc_apps_receive_result(tinyrt_status_t result);
void svc_apps_receive_queried(const tinyrt_package_id_t *);
void svc_apps_receive_interrupted(void);

/* Only for a confirmed paired-owner request in Hall read-only mode. */
bool svc_apps_management_owns_ble(void);
esp_err_t svc_apps_receive_grant_remote(void);

bool svc_apps_receive_remote_only(void);
/* Worker 只撤销等待中的远程授权；收回无线资源由独立任务完成。 */
void svc_apps_receive_reap_remote(bool revoke);
