#ifndef SVC_APPS_RUNTIME_PROFILE_H
#define SVC_APPS_RUNTIME_PROFILE_H
#include "tinyrt_package.h"

typedef struct {
    tinyrt_package_aot_profile_t package;
    uint32_t runtime_abi_revision;
    uint8_t options_sha256[32], wamr_commit[20];
} svc_apps_runtime_profile_t;

/* Owner thread only, before manager_open. Copies host-owned immutable provenance.
 * NULL/disabled clears every profile byte. Failure also leaves AOT disabled.
 * Enable only after real platform capability and execution guard checks pass.
 * Do not reconfigure while a manager/verifier holds the returned pointer. */
tinyrt_status_t svc_apps_runtime_profile_configure(const svc_apps_runtime_profile_t *,
                                                 bool backend_ready, bool guard_ready);
const svc_apps_runtime_profile_t *svc_apps_runtime_profile_get(void);
#endif
