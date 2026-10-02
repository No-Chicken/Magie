#pragma once
#include "svc_apps.h"
#include <string.h>
/* Exact token + connection epoch are required; time comparisons wrap safely. */
typedef struct {svc_apps_mobile_request_t request;uint32_t epoch,next_token;} svc_apps_mobile_policy_t;
static inline void svc_apps_mobile_expire(svc_apps_mobile_policy_t *p,uint32_t epoch,uint32_t now) {
    if(p->request.state!=SVC_APPS_MOBILE_WAITING)return;
    if(p->epoch!=epoch){p->request.state=SVC_APPS_MOBILE_CANCELLED;p->request.result=TINYRT_BUSY;}
    else if((int32_t)(now-p->request.expires_at_ms)>=0){p->request.state=SVC_APPS_MOBILE_TIMED_OUT;p->request.result=TINYRT_BUSY;}
}
static inline tinyrt_status_t svc_apps_mobile_begin(svc_apps_mobile_policy_t *p,svc_apps_mobile_kind_t kind,
    const tinyrt_package_id_t *id,uint32_t bytes,const char *title,uint32_t epoch,uint32_t now) {
    svc_apps_mobile_expire(p,epoch,now);
    if(p->request.state==SVC_APPS_MOBILE_WAITING||p->request.state==SVC_APPS_MOBILE_PROCESSING)return TINYRT_BUSY;
    if((kind!=SVC_APPS_MOBILE_DELETE&&kind!=SVC_APPS_MOBILE_INSTALL)||!id)return TINYRT_INVALID_ARGUMENT;
    if(!++p->next_token)++p->next_token;
    memset(&p->request,0,sizeof(p->request));p->epoch=epoch;
    p->request.token=p->next_token;p->request.kind=kind;p->request.app=*id;
    p->request.package_size=bytes;p->request.expires_at_ms=now+15000u;
    p->request.state=SVC_APPS_MOBILE_WAITING;p->request.result=TINYRT_BUSY;
    if(title){size_t n=strlen(title);if(n>=sizeof(p->request.title))n=sizeof(p->request.title)-1;memcpy(p->request.title,title,n);}
    return TINYRT_OK;
}
static inline tinyrt_status_t svc_apps_mobile_decide(svc_apps_mobile_policy_t *p,uint32_t token,bool allow,
    uint32_t epoch,uint32_t now) {
    svc_apps_mobile_expire(p,epoch,now);
    if(!token||p->request.token!=token||p->request.state!=SVC_APPS_MOBILE_WAITING)return TINYRT_CONFLICT;
    p->request.state=allow?SVC_APPS_MOBILE_PROCESSING:SVC_APPS_MOBILE_CANCELLED;
    if(!allow)p->request.result=TINYRT_BUSY;
    return TINYRT_OK;
}
