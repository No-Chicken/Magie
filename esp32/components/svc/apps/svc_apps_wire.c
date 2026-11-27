#include "svc_apps_wire.h"
#include <string.h>

uint16_t svc_apps_get16(const uint8_t *p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }

uint32_t svc_apps_get32(const uint8_t *p) {
    return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

void svc_apps_put32(uint8_t *p, uint32_t v) {
    for (unsigned n = 0; n < 4; n++)
        p[n] = (uint8_t)(v >> (n * 8));
}

uint64_t svc_apps_get64(const uint8_t *p) {
    return svc_apps_get32(p) | ((uint64_t)svc_apps_get32(p + 4) << 32);
}

void svc_apps_put64(uint8_t *p, uint64_t v) {
    svc_apps_put32(p, (uint32_t)v);
    svc_apps_put32(p + 4, (uint32_t)(v >> 32));
}

void svc_apps_put16(uint8_t *p, uint16_t v) { p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); }

bool svc_apps_decode_id(const uint8_t *p, uint32_t len, tinyrt_package_id_t *id) {
    if (len < 68)
        return false;
    memcpy(id->app_id, p, 32);
    id->version = svc_apps_get32(p + 32);
    memcpy(id->sha256, p + 36, 32);
    bool ended = false;
    unsigned chars = 0;
    for (unsigned n = 0; n < 32; n++) {
        unsigned char c = id->app_id[n];
        if (!c) {
            ended = true;
            continue;
        }
        if (ended || !((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-'))
            return false;
        chars++;
    }
    return ended && chars && id->version;
}

void svc_apps_encode_info(uint8_t *p, const tinyrt_app_info_t *a) {
    memcpy(p, a->id.app_id, 32);
    svc_apps_put32(p + 32, a->id.version);
    memcpy(p + 36, a->id.sha256, 32);
    svc_apps_put32(p + 68, a->package_size);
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
    svc_apps_encode_info(out+prefix,&m->app);memcpy(out+prefix+72,m->title,64);
    svc_apps_put32(out+policy,m->signing_key_id);svc_apps_put32(out+policy+4,m->policy.abi_version);
    svc_apps_put32(out+policy+8,m->policy.permissions);svc_apps_put32(out+policy+12,m->policy.max_memory_pages);
    svc_apps_put32(out+policy+16,m->policy.instruction_budget);svc_apps_put32(out+policy+20,m->wasm_size);
    svc_apps_put32(out+policy+24,m->assets_size);
    {
        svc_apps_put16(out,schema);svc_apps_put16(out+2,(uint16_t)m->format_version);
        out[4]=(uint8_t)m->execution_kind;out[5]=(uint8_t)m->fallback_reason;
        svc_apps_put16(out+6,(uint16_t)((m->wasm_size?1:0)|(m->aot_size?2:0)|(m->assets_size?4:0)|(m->cover.size?8:0)|(m->font.size?16:0)|(localized?0x40:0)));
        svc_apps_put32(out+172,m->aot_size);
        if(m->aot_size){
            svc_apps_put32(out+176,m->aot.format_version);svc_apps_put32(out+180,m->aot.safety_flags);
            memcpy(out+184,m->aot.target_arch,16);memcpy(out+200,m->aot.target_cpu,16);memcpy(out+216,m->aot.compat_id,32);
        }
    }
    if(schema==2)svc_apps_put32(out+248,m->font.size);
    *length=(uint16_t)reply_bytes;return TINYRT_OK;
}
tinyrt_status_t svc_apps_wire_runtime_info(uint8_t*out,size_t capacity,uint16_t*length){
    if(length)*length=0;
    if(out)memset(out,0,capacity);
    if(!out||!length||capacity<136)return TINYRT_INVALID_ARGUMENT;
    const svc_apps_runtime_profile_t*p=svc_apps_runtime_profile_get();
    svc_apps_put16(out,1);svc_apps_put16(out+2,1);svc_apps_put32(out+4,1);
    if(p->package.enabled){
        svc_apps_put32(out+4,3u);svc_apps_put32(out+8,p->package.format_version);
        svc_apps_put32(out+12,p->runtime_abi_revision);memcpy(out+16,p->package.target_arch,16);memcpy(out+32,p->package.target_cpu,16);
        memcpy(out+48,p->package.compat_id,32);memcpy(out+80,p->options_sha256,32);memcpy(out+112,p->wamr_commit,20);
        svc_apps_put32(out+132,TINYRT_AOT_REQUIRED_FLAGS);
    }
    *length=136;return TINYRT_OK;
}
