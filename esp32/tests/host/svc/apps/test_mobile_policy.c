#include <assert.h>
#include <stdint.h>
#include "svc_apps_mobile_policy.h"
int main(void) {
    svc_apps_mobile_policy_t p={0};tinyrt_package_id_t id={0};id.version=1;
    assert(svc_apps_mobile_begin(&p,SVC_APPS_MOBILE_INSTALL,&id,1024,"app",7,UINT32_MAX-100)==TINYRT_OK);
    uint32_t token=p.request.token;
    assert(svc_apps_mobile_begin(&p,SVC_APPS_MOBILE_DELETE,&id,0,"app",7,0)==TINYRT_BUSY);
    assert(svc_apps_mobile_decide(&p,token+1,true,7,1)==TINYRT_CONFLICT);
    assert(p.request.state==SVC_APPS_MOBILE_WAITING);
    svc_apps_mobile_expire(&p,7,14898);assert(p.request.state==SVC_APPS_MOBILE_WAITING);
    assert(svc_apps_mobile_decide(&p,token,true,7,14899)==TINYRT_CONFLICT);
    assert(p.request.state==SVC_APPS_MOBILE_TIMED_OUT);
    assert(svc_apps_mobile_begin(&p,SVC_APPS_MOBILE_DELETE,&id,0,"app",8,100)==TINYRT_OK);
    token=p.request.token;
    assert(svc_apps_mobile_decide(&p,token,true,9,101)==TINYRT_CONFLICT);
    assert(p.request.state==SVC_APPS_MOBILE_CANCELLED);
    assert(svc_apps_mobile_begin(&p,SVC_APPS_MOBILE_DELETE,&id,0,"app",9,200)==TINYRT_OK);
    token=p.request.token;
    assert(svc_apps_mobile_decide(&p,token,false,9,201)==TINYRT_OK);
    assert(svc_apps_mobile_decide(&p,token,true,9,202)==TINYRT_CONFLICT);
    assert(svc_apps_mobile_begin(&p,SVC_APPS_MOBILE_DELETE,&id,0,"app",9,300)==TINYRT_OK);
    token=p.request.token;
    assert(svc_apps_mobile_decide(&p,token,true,9,301)==TINYRT_OK);
    assert(svc_apps_mobile_decide(&p,token,true,9,302)==TINYRT_CONFLICT);
    assert(svc_apps_mobile_begin(&p,SVC_APPS_MOBILE_INSTALL,&id,1024,"other",9,302)==TINYRT_BUSY);
    return 0;
}
