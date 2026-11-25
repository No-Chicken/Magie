#include "svc_apps_wire.h"
#include <string.h>
static void write16(uint8_t*p,uint16_t n){p[0]=(uint8_t)n;p[1]=(uint8_t)(n>>8);}
static void write32(uint8_t*p,uint32_t n){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(n>>(8*i));}
static void info(uint8_t*p,const tinyrt_app_info_t*a){
    memcpy(p,a->id.app_id,32);write32(p+32,a->id.version);memcpy(p+36,a->id.sha256,32);write32(p+68,a->package_size);
}
tinyrt_status_t svc_apps_wire_app_info(const tinyrt_package_metadata_t*m,
                                     uint16_t schema,uint8_t*out,size_t capacity,uint16_t*length){
    if(length)*length=0;
    if(out)memset(out,0,capacity);
    size_t reply_bytes = schema == 2 ? 252u : 248u;
    if(!m||!out||!length||(schema!=1 && schema!=2)||capacity<reply_bytes||m->format_version!=1)
        return TINYRT_INVALID_ARGUMENT;
    bool localized=m->localized_titles[0][0] || m->localized_titles[1][0] || m->localized_titles[2][0];
    if(schema==1 && (m->font.size || localized)) return TINYRT_ERR_API_LEVEL;
    size_t prefix=8,policy=144;
    info(out+prefix,&m->app);memcpy(out+prefix+72,m->title,64);
    write32(out+policy,m->signing_key_id);write32(out+policy+4,m->policy.abi_version);
    write32(out+policy+8,m->policy.permissions);write32(out+policy+12,m->policy.max_memory_pages);
    write32(out+policy+16,m->policy.instruction_budget);write32(out+policy+20,m->wasm_size);
    write32(out+policy+24,m->assets_size);
    {
        write16(out,schema);write16(out+2,(uint16_t)m->format_version);
        out[4]=(uint8_t)m->execution_kind;out[5]=(uint8_t)m->fallback_reason;
        write16(out+6,(uint16_t)((m->wasm_size?1:0)|(m->aot_size?2:0)|(m->assets_size?4:0)|(m->cover.size?8:0)|(m->font.size?16:0)|(localized?0x40:0)));
        write32(out+172,m->aot_size);
        if(m->aot_size){
            write32(out+176,m->aot.format_version);write32(out+180,m->aot.safety_flags);
            memcpy(out+184,m->aot.target_arch,16);memcpy(out+200,m->aot.target_cpu,16);memcpy(out+216,m->aot.compat_id,32);
        }
    }
    if(schema==2)write32(out+248,m->font.size);
    *length=(uint16_t)reply_bytes;return TINYRT_OK;
}
tinyrt_status_t svc_apps_wire_runtime_info(uint8_t*out,size_t capacity,uint16_t*length){
    if(length)*length=0;
    if(out)memset(out,0,capacity);
    if(!out||!length||capacity<136)return TINYRT_INVALID_ARGUMENT;
    const svc_apps_runtime_profile_t*p=svc_apps_runtime_profile_get();
    write16(out,1);write16(out+2,1);write32(out+4,1);
    if(p->package.enabled){
        write32(out+4,3u);write32(out+8,p->package.format_version);
        write32(out+12,p->runtime_abi_revision);memcpy(out+16,p->package.target_arch,16);memcpy(out+32,p->package.target_cpu,16);
        memcpy(out+48,p->package.compat_id,32);memcpy(out+80,p->options_sha256,32);memcpy(out+112,p->wamr_commit,20);
        write32(out+132,TINYRT_AOT_REQUIRED_FLAGS);
    }
    *length=136;return TINYRT_OK;
}
