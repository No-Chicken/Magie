#include "svc_apps_runtime_profile.h"
#include <string.h>

static svc_apps_runtime_profile_t active; /* Default is explicitly AOT-disabled. */
static bool nonzero(const uint8_t *p, size_t size) {
    for (size_t i=0;i<size;i++) if (p[i]) return true;
    return false;
}
static bool target(const char p[16]) {
    size_t n=0;
    for (;n<16&&p[n];n++)
        if (!((p[n]>='a'&&p[n]<='z')||(p[n]>='0'&&p[n]<='9')||p[n]=='_'||p[n]=='-')) return false;
    if (!n||n==16) return false;
    for (;n<16;n++) if (p[n]) return false;
    return true;
}
tinyrt_status_t svc_apps_runtime_profile_configure(const svc_apps_runtime_profile_t *value,
                                                 bool backend_ready, bool guard_ready) {
    svc_apps_runtime_profile_t next={0};
    if (value) next=*value;
    memset(&active,0,sizeof(active));
    if (!next.package.enabled) return TINYRT_OK;
    if (!backend_ready||!guard_ready||!next.package.format_version||!next.runtime_abi_revision||
        !target(next.package.target_arch)||!target(next.package.target_cpu)||
        !nonzero(next.package.compat_id,32)||!nonzero(next.options_sha256,32)||!nonzero(next.wamr_commit,20))
        return TINYRT_INVALID_ARGUMENT;
    active=next;
    return TINYRT_OK;
}
const svc_apps_runtime_profile_t *svc_apps_runtime_profile_get(void) { return &active; }
