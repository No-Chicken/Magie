/* 与被测代码同一翻译单元，仅在两个白盒会话测试中建立特定的并发起点。 */
#include "svc_apps_session.c"
#include "session_fixture.h"

static svc_apps_snapshot_t snapshot;

void session_fixture_boot(const tinyrt_package_id_t *first)
{
    svc_apps_live_snapshot = &snapshot;
    snapshot = (svc_apps_snapshot_t){.ready=true,.state=SVC_APPS_READY,.count=1};
    svc_apps_live_snapshot->apps[0].app.id = *first;
    svc_apps_session_counter = svc_apps_desired_session = 0;
    running = (svc_apps_worker_session_t){0};
    svc_apps_input_queue = (svc_apps_input_queue_t){0};
    svc_apps_pad_queue = (svc_apps_pad_queue_t){0};
    atomic_store(&svc_apps_key_owned_flag,false);
    atomic_store(&svc_apps_pad_subscribed_flag,false);
    atomic_store(&edge_owner_session,0);
    guest_exit_requested = false;
    exited_session = 0;
}

void session_fixture_catalog(uint32_t count, const char *second)
{
    svc_apps_live_snapshot->count = count;
    if (second) {
        svc_apps_live_snapshot->apps[1] = svc_apps_live_snapshot->apps[0];
        snprintf(svc_apps_live_snapshot->apps[1].app.id.app_id,32,"%s",second);
    }
}

void session_fixture_intent(uint32_t desired)
{
    svc_apps_live_snapshot = &snapshot;
    svc_apps_desired_session = svc_apps_live_snapshot->session = desired;
}

void session_fixture_permissions(uint32_t permissions)
{
    svc_apps_live_snapshot->apps[0].policy.permissions = permissions;
}

void session_fixture_running(uint32_t session, uint32_t permissions, tinyrt_package_fallback_t fallback)
{
    running = (svc_apps_worker_session_t){.session=session,.permissions=permissions,.fallback=fallback};
}

const svc_apps_snapshot_t *session_fixture_snapshot(void)
{
    static svc_apps_snapshot_t result;
    svc_apps_snapshot_get(&result);
    return &result;
}
