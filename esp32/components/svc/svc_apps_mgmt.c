#include "svc_apps_state.h"
#include "bsp_app_storage.h"
#include "esp_timer.h"
#include "svc_apps_recovery.h"
#include "svc_apps_wire.h"
#include "svc_power.h"
#include "svc_device_info.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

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

tinyrt_status_t svc_apps_uninstall_owner(const tinyrt_package_id_t *id) {
    if (svc_apps_installing) return TINYRT_BUSY;
    tinyrt_app_info_t app;
    tinyrt_status_t check = tinyrt_manager_query(svc_apps_manager, id, &app);
    if (check != TINYRT_OK && check != TINYRT_VERIFY_FAILED) return check;
    svc_apps_invalidate_session();
    tinyrt_status_t result = svc_apps_stop_owner();
    if (result == TINYRT_OK) result = tinyrt_manager_uninstall(svc_apps_manager, id);
    if (result == TINYRT_OK) svc_apps_cover_cache_invalidate(id);
    if (result == TINYRT_OK) result = svc_apps_recovery_forget(id);
    tinyrt_status_t catalog = svc_apps_refresh();
    if (result == TINYRT_OK) result = catalog;
    svc_apps_state(result == TINYRT_OK ? SVC_APPS_READY : SVC_APPS_FAILED, result);
    return result;
}

tinyrt_status_t svc_apps_uninstall_request_owner(svc_apps_request_t *r) {
    tinyrt_status_t result = r->length == sizeof(tinyrt_package_id_t)
        ? svc_apps_uninstall_owner((const tinyrt_package_id_t *)r->data) : TINYRT_INVALID_ARGUMENT;
    xSemaphoreTake(svc_apps_lock, portMAX_DELAY);
    if (svc_apps_uninstall_status.request_id == r->session) {
        svc_apps_uninstall_status.pending = false;
        svc_apps_uninstall_status.result = result;
    }
    xSemaphoreGive(svc_apps_lock);
    svc_power_wake();
    return result;
}

tinyrt_status_t svc_apps_list_owner(svc_apps_request_t *r, bool paged, bool quarantined) {
    if (r->length != (paged ? 10u : 0u) || (paged && r->data[0] > 1))
        return TINYRT_INVALID_ARGUMENT;
    if (paged) quarantined = r->data[0] != 0;
    tinyrt_app_info_t apps[TINYRT_STORE_MAX_APPS];
    uint32_t count = 0;
    tinyrt_status_t result;
    if (quarantined) {
        result = tinyrt_manager_list_quarantined(svc_apps_manager, apps, &count);
    } else {
        /* Metadata is larger than the wire inventory; keep this temporary
         * catalog off the worker stack while the verifier is running. */
        tinyrt_package_metadata_t *metadata = calloc(TINYRT_STORE_MAX_APPS, sizeof(*metadata));
        if (!metadata) return TINYRT_NO_MEMORY;
        result = tinyrt_manager_list(svc_apps_manager, metadata, &count);
        if (result == TINYRT_OK && count <= TINYRT_STORE_MAX_APPS)
            for (uint32_t n = 0; n < count; ++n) apps[n] = metadata[n].app;
        free(metadata);
    }
    if (result != TINYRT_OK) return result;
    if (count > TINYRT_STORE_MAX_APPS) return TINYRT_CORRUPT;
    if (!paged) {
        /* Preserve the old response contract; never silently truncate. */
        if (count > 2) return TINYRT_NO_SPACE;
        r->reply[0] = (uint8_t)count;
        for (uint32_t n = 0; n < count; ++n) svc_apps_encode_info(r->reply + 1 + 72 * n, &apps[n]);
        r->reply_length = (uint16_t)(1 + 72 * count);
        return TINYRT_OK;
    }
    uint64_t generation;
    result = tinyrt_manager_generation(svc_apps_manager, &generation);
    if (result != TINYRT_OK) return result;
    uint32_t offset = r->data[1];
    uint64_t expected = svc_apps_get64(r->data + 2);
    if ((offset || expected) && expected != generation) return TINYRT_CONFLICT;
    if (offset > count) return TINYRT_INVALID_ARGUMENT;
    uint32_t n = count - offset;
    if (n > 3) n = 3;
    svc_apps_put64(r->reply, generation);
    r->reply[8] = (uint8_t)count;
    r->reply[9] = (uint8_t)offset;
    r->reply[10] = (uint8_t)n;
    for (uint32_t i = 0; i < n; ++i) svc_apps_encode_info(r->reply + 11 + 72 * i, &apps[offset + i]);
    r->reply_length = (uint16_t)(11 + 72 * n);
    return TINYRT_OK;
}

tinyrt_status_t svc_apps_storage_owner(svc_apps_request_t *r) {
    if (r->length) return TINYRT_INVALID_ARGUMENT;
    if (svc_apps_installing) return TINYRT_BUSY;
    tinyrt_store_stats_t s;
    tinyrt_status_t e = tinyrt_manager_stats(svc_apps_manager,&s);
    if (e != TINYRT_OK) return e;
    memset(r->reply,0,92);
    svc_apps_put16(r->reply,1);
    svc_apps_put64(r->reply+4,s.generation);
    svc_apps_put32(r->reply+12,s.total_bytes); svc_apps_put32(r->reply+16,s.data_bytes);
    svc_apps_put32(r->reply+20,s.package_bytes); svc_apps_put32(r->reply+24,s.allocated_bytes);
    svc_apps_put32(r->reply+28,s.free_bytes); svc_apps_put32(r->reply+32,s.largest_free_bytes);
    svc_apps_put32(r->reply+36,s.max_package_size);
    svc_apps_put16(r->reply+40,(uint16_t)s.max_apps); svc_apps_put16(r->reply+42,(uint16_t)s.installed_count);
    svc_apps_put16(r->reply+44,(uint16_t)s.quarantined_count);
    svc_apps_put32(r->reply+48,0x10000); /* Explicit app_data partition capacity, not free bytes. */
    bsp_app_memory_stats_t ram;
    if (bsp_app_memory_stats(&ram)==ESP_OK) {
        svc_apps_put16(r->reply+2,1);
        svc_apps_put32(r->reply+52,ram.internal_total); svc_apps_put32(r->reply+56,ram.internal_free); svc_apps_put32(r->reply+60,ram.internal_largest);
        svc_apps_put32(r->reply+64,ram.external_total); svc_apps_put32(r->reply+68,ram.external_free); svc_apps_put32(r->reply+72,ram.external_largest);
    }
    svc_apps_put32(r->reply+76,TINYRT_RUNTIME_HEAP_LIMIT);
    svc_apps_put32(r->reply+80,(uint32_t)tinyrt_manager_memory_used(svc_apps_manager));
    svc_apps_put32(r->reply+84,(uint32_t)tinyrt_manager_memory_peak(svc_apps_manager));
    svc_apps_put32(r->reply+88,0x4E0000); /* storage（素材）分区容量。 */
    r->reply_length=92;
    return TINYRT_OK;
}

tinyrt_status_t svc_apps_metadata_owner(svc_apps_request_t *r) {
    tinyrt_package_id_t id;
    if (r->length!=70 || (r->data[0]!=1 && r->data[0]!=2) || r->data[1] ||
        !svc_apps_decode_id(r->data+2,68,&id)) return TINYRT_INVALID_ARGUMENT;
    if (svc_apps_installing) return TINYRT_BUSY;
    tinyrt_app_info_t info;
    tinyrt_status_t e=tinyrt_manager_query(svc_apps_manager,&id,&info);
    if (e!=TINYRT_OK) return e;
    tinyrt_package_metadata_t *items=calloc(TINYRT_STORE_MAX_APPS,sizeof(*items));
    if (!items) return TINYRT_NO_MEMORY;
    uint32_t count=0;
    e=tinyrt_manager_list(svc_apps_manager,items,&count);
    if (e==TINYRT_OK) {
        e=TINYRT_NOT_FOUND;
        for (uint32_t i=0;i<count;i++) {
            const tinyrt_package_metadata_t *m=&items[i];
            if (memcmp(&m->app.id,&id,sizeof(id))) continue;
            e=svc_apps_wire_app_info(m,r->data[0],r->reply,sizeof(r->reply),&r->reply_length);break;
        }
    }
    free(items);return e;
}

tinyrt_status_t svc_apps_runtime_owner(svc_apps_request_t *r) {
    if (r->length) return TINYRT_INVALID_ARGUMENT;
    return svc_apps_wire_runtime_info(r->reply,sizeof(r->reply),&r->reply_length);
}

tinyrt_status_t svc_apps_cover_owner(svc_apps_request_t *r) {
    tinyrt_package_id_t id;
    if(r->length!=74||!svc_apps_decode_id(r->data,68,&id))return TINYRT_INVALID_ARGUMENT;
    uint32_t offset=svc_apps_get32(r->data+68);uint16_t count=svc_apps_get16(r->data+72);
    if(!count||count>206)return TINYRT_INVALID_ARGUMENT;
    tinyrt_package_cover_t c;tinyrt_status_t e=tinyrt_manager_cover_query(svc_apps_manager,&id,&c);
    if(e!=TINYRT_OK)return e;
    if(offset>=c.size)return TINYRT_INVALID_ARGUMENT;
    if(count>c.size-offset)count=(uint16_t)(c.size-offset);
    e=tinyrt_manager_cover_read(svc_apps_manager,&id,offset,r->reply+48,count);
    if(e!=TINYRT_OK)return e;
    svc_apps_put16(r->reply,1);svc_apps_put16(r->reply+2,(uint16_t)c.codec);svc_apps_put32(r->reply+4,c.size);
    svc_apps_put32(r->reply+8,offset);svc_apps_put16(r->reply+12,count);svc_apps_put16(r->reply+14,0);
    memcpy(r->reply+16,c.sha256,32);r->reply_length=(uint16_t)(48+count);return TINYRT_OK;
}

tinyrt_status_t svc_apps_mobile_begin_owner(svc_apps_request_t *r,svc_apps_mobile_kind_t kind,
    const tinyrt_package_id_t *id,uint32_t bytes) {
    ble_ota_security_status_t sec;ble_ota_security_status_get(&sec);
    if(!sec.connected||!sec.authenticated||!sec.bonded||svc_apps_installing)return TINYRT_BUSY;
    if(kind==SVC_APPS_MOBILE_INSTALL&&!svc_apps_management_owns_ble()&&!svc_apps_receive_remote_only())return TINYRT_BUSY;
    if(kind==SVC_APPS_MOBILE_DELETE&&!svc_apps_management_owns_ble()&&!svc_apps_owns_ble())return TINYRT_BUSY;
    char title[64];snprintf(title,sizeof(title),"%s",id->app_id);
    char localized_titles[3][64] = {0};
    if(kind==SVC_APPS_MOBILE_DELETE) {
        tinyrt_app_info_t app;tinyrt_status_t e=tinyrt_manager_query(svc_apps_manager,id,&app);if(e!=TINYRT_OK)return e;
        tinyrt_package_metadata_t *items=calloc(TINYRT_STORE_MAX_APPS,sizeof(*items));if(!items)return TINYRT_NO_MEMORY;
        uint32_t count=0;e=tinyrt_manager_list(svc_apps_manager,items,&count);
        if(e==TINYRT_OK)for(uint32_t i=0;i<count;i++) {
            if(memcmp(&items[i].app.id,id,sizeof(*id))) continue;
            memcpy(title,items[i].title,sizeof(title));
            memcpy(localized_titles,items[i].localized_titles,sizeof(localized_titles));
            break;
        }
        free(items);if(e!=TINYRT_OK)return e;
    }
    xSemaphoreTake(svc_apps_lock,portMAX_DELAY);
    tinyrt_status_t e=r->epoch!=atomic_load(&svc_apps_disconnect_epoch)?TINYRT_BUSY:
        svc_apps_mobile_begin(&svc_apps_mobile_policy,kind,id,bytes,title,r->epoch,(uint32_t)(esp_timer_get_time()/1000));
    if (e == TINYRT_OK && kind == SVC_APPS_MOBILE_DELETE)
        memcpy(svc_apps_mobile_policy.request.localized_titles, localized_titles, sizeof(localized_titles));
    if (e == TINYRT_OK && kind == SVC_APPS_MOBILE_INSTALL && r->opcode == 0x20) {
        svc_apps_mobile_policy.request.permissions_known = true;
        svc_apps_mobile_policy.request.permissions = svc_apps_get32(r->data + 72);
    }
    if(e==TINYRT_OK){svc_apps_put16(r->reply,1);r->reply[2]=(uint8_t)kind;r->reply[3]=0;svc_apps_put32(r->reply+4,svc_apps_mobile_policy.request.token);r->reply_length=8;}
    xSemaphoreGive(svc_apps_lock);
    /* UI 轮询在锁屏暂停期间停止；发布请求后先恢复该轮询。 */
    if(e==TINYRT_OK) svc_power_wake();
    return e;
}

tinyrt_status_t svc_apps_mobile_status_owner(svc_apps_request_t *r) {
    if(r->length!=4||!svc_apps_get32(r->data))return TINYRT_INVALID_ARGUMENT;
    xSemaphoreTake(svc_apps_lock,portMAX_DELAY);
    svc_apps_mobile_expire(&svc_apps_mobile_policy,atomic_load(&svc_apps_disconnect_epoch),(uint32_t)(esp_timer_get_time()/1000));
    svc_apps_mobile_request_t m=svc_apps_mobile_policy.request;
    bool valid=m.token==svc_apps_get32(r->data)&&svc_apps_mobile_policy.epoch==atomic_load(&svc_apps_disconnect_epoch);
    xSemaphoreGive(svc_apps_lock);if(!valid)return TINYRT_NOT_FOUND;
    svc_apps_put16(r->reply,1);r->reply[2]=(uint8_t)m.kind;r->reply[3]=(uint8_t)m.state;
    svc_apps_put32(r->reply+4,m.token);svc_apps_put16(r->reply+8,(uint16_t)m.result);svc_apps_put16(r->reply+10,0);r->reply_length=12;return TINYRT_OK;
}

tinyrt_status_t svc_apps_mobile_respond_owner(svc_apps_request_t *r) {
    xSemaphoreTake(svc_apps_lock,portMAX_DELAY);
    tinyrt_status_t e=svc_apps_mobile_decide(&svc_apps_mobile_policy,r->session,r->x!=0,atomic_load(&svc_apps_disconnect_epoch),(uint32_t)(esp_timer_get_time()/1000));
    svc_apps_mobile_request_t m=svc_apps_mobile_policy.request;xSemaphoreGive(svc_apps_lock);
    if(e!=TINYRT_OK||!r->x){if(e==TINYRT_OK)svc_power_wake();return e;}
    if(m.kind==SVC_APPS_MOBILE_DELETE)e=svc_apps_uninstall_owner(&m.app);
    else if(svc_apps_receive_grant_remote()!=ESP_OK)e=TINYRT_BUSY;
    else {svc_apps_prepared_permissions_known=m.permissions_known;svc_apps_prepared_permissions=m.permissions;svc_apps_prepared.id=m.app;svc_apps_prepared.package_size=m.package_size;svc_apps_remote_prepared=svc_apps_prepared;svc_apps_remote_grant=true;svc_apps_remote_deadline=(uint32_t)(esp_timer_get_time()/1000)+15000u;svc_apps_have_prepared=true;e=TINYRT_OK;}
    xSemaphoreTake(svc_apps_lock,portMAX_DELAY);
    if(svc_apps_mobile_policy.request.token==m.token){svc_apps_mobile_policy.request.state=SVC_APPS_MOBILE_DONE;svc_apps_mobile_policy.request.result=e;}
    xSemaphoreGive(svc_apps_lock);
    svc_power_wake();
    return e;
}

tinyrt_status_t svc_apps_management_owner(svc_apps_request_t *r) {
    tinyrt_package_id_t id;
    tinyrt_app_info_t app;
    r->reply_length = 0;
    switch (r->opcode) {
    case 0x10: {
        if (r->length)
            return TINYRT_INVALID_ARGUMENT;
        r->reply[0] = 1;
        r->reply[1] = 0;
        svc_apps_put32(r->reply + 2, TINYRT_STORE_MAX_PACKAGE_SIZE);
        r->reply[6] = TINYRT_STORE_MAX_APPS;
        ble_ota_security_status_t sec;
        ble_ota_security_status_get(&sec);
        r->reply[7] = 3 | 8 | 16 | 32 | 64 | 128 | (sec.bonded ? 4 : 0);
        r->reply_length = 8;
        return TINYRT_OK;
    }
    case 0x11:
        return svc_apps_list_owner(r, false, false);
    case 0x12: {
        if (r->length != 68 || !svc_apps_decode_id(r->data, r->length, &id))
            return TINYRT_INVALID_ARGUMENT;
        tinyrt_status_t e = tinyrt_manager_query(svc_apps_manager, &id, &app);
        if (e == TINYRT_OK) {
            svc_apps_encode_info(r->reply, &app);
            r->reply_length = 72;
            svc_apps_receive_queried(&app.id);
        }
        return e;
    }
    case 0x13:
    case 0x20: {
        bool declared = r->opcode == 0x20;
        if (svc_apps_installing) return TINYRT_BUSY;
        tinyrt_app_info_t candidate={0};
        if (r->length != (declared ? 76u : 72u) || !svc_apps_decode_id(r->data, r->length, &candidate.id)) return TINYRT_INVALID_ARGUMENT;
        candidate.package_size=svc_apps_get32(r->data+68);
        if(candidate.package_size<256 || candidate.package_size>TINYRT_STORE_MAX_PACKAGE_SIZE) return TINYRT_INVALID_ARGUMENT;
        if(svc_apps_remote_grant) {
            if(memcmp(&candidate.id,&svc_apps_remote_prepared.id,sizeof(candidate.id)) || candidate.package_size!=svc_apps_remote_prepared.package_size)
                return TINYRT_CONFLICT;
            if (declared != svc_apps_prepared_permissions_known ||
                (declared && svc_apps_get32(r->data+72) != svc_apps_prepared_permissions)) return TINYRT_CONFLICT;
            svc_apps_prepared=svc_apps_remote_prepared;svc_apps_have_prepared=true;return TINYRT_OK;
        }
        if(!svc_apps_owns_ble()||svc_apps_receive_remote_only())return svc_apps_mobile_begin_owner(r,SVC_APPS_MOBILE_INSTALL,&candidate.id,candidate.package_size);
        svc_apps_prepared_permissions_known=declared;
        svc_apps_prepared_permissions=declared ? svc_apps_get32(r->data+72) : 0;
        svc_apps_prepared=candidate;svc_apps_have_prepared=true;return TINYRT_OK;
    }
    case 0x14: {
        if (r->length != 68 || !svc_apps_decode_id(r->data, r->length, &id))
            return TINYRT_INVALID_ARGUMENT;
        if(!svc_apps_owns_ble()||svc_apps_receive_remote_only())return svc_apps_mobile_begin_owner(r,SVC_APPS_MOBILE_DELETE,&id,0);
        return svc_apps_uninstall_owner(&id);
    }
    case 0x15:
        if (r->length != 68 || !svc_apps_decode_id(r->data, r->length, &id))
            return TINYRT_INVALID_ARGUMENT;
        if (svc_apps_installing)
            return TINYRT_BUSY;
        {
            tinyrt_status_t check = tinyrt_manager_query(svc_apps_manager, &id, &app);
            if (check != TINYRT_OK)
                return check;
        }
        return svc_apps_launch_current(&id, svc_apps_next_session());
    case 0x16: {
        if (r->length)
            return TINYRT_INVALID_ARGUMENT;
        svc_apps_invalidate_session();
        tinyrt_status_t e = svc_apps_stop_owner();
        svc_apps_state(e != TINYRT_OK ? SVC_APPS_FAILED : svc_apps_installing ? SVC_APPS_INSTALLING : SVC_APPS_READY, e);
        return e;
    }
    case 0x17:
        return svc_apps_list_owner(r, false, true);
    case 0x18:
        return svc_apps_list_owner(r, true, false);
    case 0x19:
        return svc_apps_storage_owner(r);
    case 0x1a:
        return svc_apps_metadata_owner(r);
    case 0x1b:
        return svc_apps_runtime_owner(r);
    case 0x1c:
        return svc_apps_cover_owner(r);
    case 0x1d:
        return svc_apps_mobile_status_owner(r);
    case 0x1f: {
        if (r->length) return TINYRT_INVALID_ARGUMENT;
        tinyrt_crash_t crash;
        tinyrt_status_t status = tinyrt_manager_last_crash(svc_apps_manager, &crash);
        if (status != TINYRT_OK) return status;
        size_t length = strlen(crash.reason);
        svc_apps_put16(r->reply, 1);
        r->reply[2] = (uint8_t)crash.phase;
        r->reply[3] = (uint8_t)length;
        svc_apps_put32(r->reply + 4, crash.function_index);
        svc_apps_put32(r->reply + 8, crash.pc);
        memcpy(r->reply + 12, crash.app.app_id, 32);
        svc_apps_put32(r->reply + 44, crash.app.version);
        memcpy(r->reply + 48, crash.app.sha256, 32);
        memcpy(r->reply + 80, crash.reason, length);
        r->reply_length = (uint16_t)(80 + length);
        return TINYRT_OK;
    }
    case 0x1e: {
        if (r->length) return TINYRT_INVALID_ARGUMENT;
        size_t length = svc_device_info_json((char *)r->reply, sizeof(r->reply));
        if (!length) return TINYRT_NO_MEMORY;
        r->reply_length = (uint16_t)length;
        return TINYRT_OK;
    }
    default:
        return TINYRT_INVALID_ARGUMENT;
    }
}

esp_err_t svc_apps_uninstall_status_get(svc_apps_uninstall_status_t *out) {
    if (!out) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));
    if (!svc_apps_lock) return ESP_OK;
    xSemaphoreTake(svc_apps_lock, portMAX_DELAY);
    *out = svc_apps_uninstall_status;
    xSemaphoreGive(svc_apps_lock);
    return ESP_OK;
}

esp_err_t svc_apps_uninstall(const tinyrt_package_id_t *id, uint32_t *request_id) {
    if (!id || !request_id || !svc_apps_lock || !svc_apps_queue) return ESP_ERR_INVALID_ARG;
    svc_apps_request_t *r = svc_apps_request_new(CMD_UNINSTALL, id, sizeof(*id), false);
    if (!r) return ESP_ERR_NO_MEM;
    xSemaphoreTake(svc_apps_lock, portMAX_DELAY);
    if (!svc_apps_snapshot.ready || svc_apps_snapshot.state == SVC_APPS_INSTALLING || svc_apps_uninstall_status.pending) {
        xSemaphoreGive(svc_apps_lock);
        svc_apps_release(r);
        return ESP_ERR_INVALID_STATE;
    }
    bool listed = false;
    for (uint32_t i = 0; i < svc_apps_snapshot.count; ++i)
        if (!memcmp(&svc_apps_snapshot.apps[i].app.id, id, sizeof(*id))) { listed = true; break; }
    if (!listed) {
        xSemaphoreGive(svc_apps_lock);
        svc_apps_release(r);
        return ESP_ERR_NOT_FOUND;
    }
    if (++svc_apps_uninstall_counter == 0) ++svc_apps_uninstall_counter;
    uint32_t token = svc_apps_uninstall_counter;
    r->session = token;
    svc_apps_uninstall_status = (svc_apps_uninstall_status_t){.request_id=token,.pending=true,.result=TINYRT_BUSY};
    xSemaphoreGive(svc_apps_lock);
    if (xQueueSend(svc_apps_queue, &r, 0) != pdTRUE) {
        xSemaphoreTake(svc_apps_lock, portMAX_DELAY);
        svc_apps_uninstall_status.pending = false;
        svc_apps_uninstall_status.result = TINYRT_BUSY;
        xSemaphoreGive(svc_apps_lock);
        svc_apps_release(r);
        return ESP_ERR_TIMEOUT;
    }
    *request_id = token;
    return ESP_OK;
}

esp_err_t svc_apps_mobile_request_get(svc_apps_mobile_request_t *out) {
    if(!out||!svc_apps_lock)return ESP_ERR_INVALID_ARG;
    xSemaphoreTake(svc_apps_lock,portMAX_DELAY);*out=svc_apps_mobile_policy.request;xSemaphoreGive(svc_apps_lock);return ESP_OK;
}

esp_err_t svc_apps_mobile_respond(uint32_t token,bool allow) {
    if(!token||!svc_apps_queue)return ESP_ERR_INVALID_ARG;
    svc_apps_request_t *r=svc_apps_request_new(CMD_MOBILE_RESPONSE,NULL,0,false);if(!r)return ESP_ERR_NO_MEM;
    r->session=token;r->x=allow?1:0;
    if(xQueueSend(svc_apps_queue,&r,0)!=pdTRUE){svc_apps_release(r);return ESP_ERR_INVALID_STATE;}return ESP_OK;
}
