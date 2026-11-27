#include "svc_apps_install.h"
#include "svc_apps_install_header.h"
#include "svc_apps_state.h"
#include "svc_apps_wire.h"
#include "esp_timer.h"
#include <string.h>

static tinyrt_app_info_t candidate;
/* ABORT 撤回已准备的包，但未消费的远程授权可在期限内用相同身份重新 PREPARE。 */
static enum { NO_PREPARE, LOCAL_PREPARED, REMOTE_PREPARED, REMOTE_RETRY } authorization;
static bool receiving;
static bool permissions_declared;
static uint32_t permissions, remote_deadline;
static svc_apps_install_header_t header;

static bool granted(void)
{
    return authorization == REMOTE_PREPARED || authorization == REMOTE_RETRY;
}

static void discard_prepare(void)
{
    authorization = granted() ? REMOTE_RETRY : NO_PREPARE;
}

svc_apps_install_phase_t svc_apps_install_phase(void)
{
    if (receiving) return SVC_APPS_INSTALL_RECEIVING;
    if (granted()) return SVC_APPS_INSTALL_GRANTED;
    return authorization == LOCAL_PREPARED ? SVC_APPS_INSTALL_PREPARED : SVC_APPS_INSTALL_IDLE;
}

void svc_apps_install_grant(const svc_apps_mobile_request_t *request)
{
    candidate.id = request->app;
    candidate.package_size = request->package_size;
    permissions_declared = request->permissions_known;
    permissions = request->permissions;
    remote_deadline = (uint32_t)(esp_timer_get_time()/1000) + 15000u;
    authorization = REMOTE_PREPARED;
}

tinyrt_status_t svc_apps_install_prepare(const tinyrt_app_info_t *app, bool declared, uint32_t mask)
{
    if (receiving) return TINYRT_BUSY;
    if (granted() && (memcmp(&candidate.id, &app->id, sizeof(app->id)) ||
        candidate.package_size != app->package_size || permissions_declared != declared ||
        (declared && permissions != mask))) return TINYRT_CONFLICT;
    candidate = *app;
    permissions_declared = declared;
    permissions = mask;
    authorization = granted() ? REMOTE_PREPARED : LOCAL_PREPARED;
    return TINYRT_OK;
}

static tinyrt_status_t begin(const svc_apps_request_t *r)
{
    if (receiving) return TINYRT_BUSY;
    if ((authorization != LOCAL_PREPARED && authorization != REMOTE_PREPARED) ||
        r->length != 4 || svc_apps_get32(r->data) != candidate.package_size)
        return TINYRT_INVALID_ARGUMENT;
    svc_apps_invalidate_session();
    tinyrt_status_t e = svc_apps_stop_owner();
    authorization = NO_PREPARE;
    header = (svc_apps_install_header_t){.expected=permissions,.declared=permissions_declared};
    svc_apps_receive_begin(&candidate.id, candidate.package_size);
    if (e == TINYRT_OK) e = tinyrt_manager_begin(svc_apps_manager, &candidate);
    receiving = e == TINYRT_OK;
    svc_apps_state(receiving ? SVC_APPS_INSTALLING : SVC_APPS_FAILED, e);
    if (!receiving) svc_apps_receive_result(e);
    return e;
}

static tinyrt_status_t write_chunk(const svc_apps_request_t *r)
{
    tinyrt_status_t e;
    if (!receiving) e = TINYRT_INVALID_ARGUMENT;
    else if (!svc_apps_install_header_feed(&header,r->data,r->length)) {
        tinyrt_manager_abort(svc_apps_manager);
        receiving = false;
        e = TINYRT_VERIFY_FAILED;
        svc_apps_state(SVC_APPS_FAILED,e);
    } else e = tinyrt_manager_write(svc_apps_manager,r->data,r->length);
    if (e == TINYRT_OK) svc_apps_receive_written(r->length);
    else svc_apps_receive_result(e);
    return e;
}

static tinyrt_status_t finish(void)
{
    svc_apps_receive_verifying();
    tinyrt_status_t e = receiving ? tinyrt_manager_finish(svc_apps_manager) : TINYRT_INVALID_ARGUMENT;
    receiving = false;
    discard_prepare();
    tinyrt_status_t catalog = svc_apps_refresh();
    if (e == TINYRT_OK) e = catalog;
    svc_apps_state(e == TINYRT_OK ? SVC_APPS_READY : SVC_APPS_FAILED, e);
    svc_apps_receive_result(e);
    return e;
}

static void abort_install(void)
{
    tinyrt_manager_abort(svc_apps_manager);
    svc_apps_receive_interrupted();
    receiving = false;
    discard_prepare();
}

tinyrt_status_t svc_apps_install_command(const svc_apps_request_t *r)
{
    switch (r->kind) {
    case CMD_BEGIN: return begin(r);
    case CMD_WRITE: return write_chunk(r);
    case CMD_FINISH: return finish();
    case CMD_ABORT:
        abort_install();
        svc_apps_state(SVC_APPS_READY,TINYRT_OK);
        return TINYRT_OK;
    default: return TINYRT_INVALID_ARGUMENT;
    }
}

void svc_apps_sync_epoch(uint32_t *epoch)
{
    uint32_t current = atomic_load(&svc_apps_disconnect_epoch);
    bool revoke = granted() && (current != *epoch || !svc_apps_receive_remote_only() ||
        (int32_t)((uint32_t)(esp_timer_get_time()/1000) - remote_deadline) >= 0);
    if (revoke) authorization = NO_PREPARE;
    svc_apps_receive_reap_remote(revoke);
    if (current == *epoch) return;
    abort_install();
    *epoch = current;
    if (!svc_apps_worker_session()->session) svc_apps_state(SVC_APPS_READY,TINYRT_OK);
}

bool svc_apps_request_current(const svc_apps_request_t *r, uint32_t *epoch)
{
    svc_apps_sync_epoch(epoch);
    return r->kind > CMD_ABORT || r->epoch == *epoch;
}
