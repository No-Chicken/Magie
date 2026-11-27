#pragma once
#include "svc_apps.h"

typedef enum {
    SVC_APPS_INSTALL_IDLE, SVC_APPS_INSTALL_PREPARED,
    SVC_APPS_INSTALL_GRANTED, SVC_APPS_INSTALL_RECEIVING
} svc_apps_install_phase_t;

/* 仅应用 worker 调用。远程授权绑定确切包身份、长度、权限声明和期限。 */
svc_apps_install_phase_t svc_apps_install_phase(void);
void svc_apps_install_grant(const svc_apps_mobile_request_t *request);
tinyrt_status_t svc_apps_install_prepare(const tinyrt_app_info_t *app, bool declared, uint32_t permissions);
struct request;
tinyrt_status_t svc_apps_install_command(const struct request *request);
