#include "tinyrt_port.h"
#include "bsp_app_storage.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "psa/crypto.h"
#include "esp_rom_crc.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DATA_SIZE 0x10000u
#define PAGE_SIZE 4096u
#define KV_NAMESPACE "tinyrt_v1"
#define LARGE_NAMESPACE "tinyrt_large"
#define LEGACY_BLOB_MAX 2048u
#define KV_RECORD_SIZE 104u
#define KV_MAGIC 0x32564b54u /* TKV2: magic + app_id[32] + mask + values[16], LE. */
static const char *s_data_label;

static tinyrt_status_t result(esp_err_t e) {
    if (e == ESP_ERR_NVS_NOT_ENOUGH_SPACE) return TINYRT_NO_SPACE;
    return e==ESP_OK?TINYRT_OK:e==ESP_ERR_NO_MEM?TINYRT_NO_MEMORY:TINYRT_IO_ERROR;
}
static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
static void put32(uint8_t *p,uint32_t v) {
    for(unsigned i=0;i<4;i++) p[i]=(uint8_t)(v>>(8*i));
}
static bool all_ff(const uint8_t *p,size_t n) {
    for(size_t i=0;i<n;i++) if(p[i]!=0xff) return false;
    return true;
}
/* IDF 6.1 nvs_page.hpp / nvs_page.cpp:
 * state[0:4], sequence[4:8], version[8], reserved[9:28], CRC[28:32].
 * ROM CRC includes exactly bytes 4..27, with seed 0xffffffff.
 * Check EVERY page before entering NVS: NVS itself may erase an unknown page.
 * Partial headers and unsupported versions deliberately fail closed. Recovery
 * of recognized NVS entry data remains NVS's responsibility. */
static tinyrt_status_t check_data_media(void) {
    uint8_t block[512];
    for(uint32_t page=0;page<DATA_SIZE;page+=PAGE_SIZE) {
        esp_err_t e=bsp_app_data_read(page,block,sizeof(block));
        if(e!=ESP_OK) return result(e);
        uint32_t state=get32(block);
        if(state==0xffffffffu) {
            if(!all_ff(block,sizeof(block))) return TINYRT_CORRUPT;
            for(uint32_t off=sizeof(block);off<PAGE_SIZE;off+=sizeof(block)) {
                e=bsp_app_data_read(page+off,block,sizeof(block));
                if(e!=ESP_OK) return result(e);
                if(!all_ff(block,sizeof(block))) return TINYRT_CORRUPT;
            }
        } else {
            if((state!=0xfffffffeu&&state!=0xfffffffcu&&state!=0xfffffff8u)||
                block[8]!=0xfe||!all_ff(block+9,19)||
                get32(block+28)!=esp_rom_crc32_le(0xffffffffu,block+4,24))
                return TINYRT_CORRUPT;
        }
    }
    return TINYRT_OK;
}
static tinyrt_status_t read_io(void *ctx,uint32_t off,void *bytes,uint32_t size) {
    (void)ctx;esp_err_t e=bsp_app_storage_read(off,bytes,size);
    /* 整库恢复/验签有界地让出CPU，不能饿死另一任务。 */
    static unsigned reads;if((++reads&15u)==0) vTaskDelay(1);
    return result(e);
}
static tinyrt_status_t program_io(void *ctx,uint32_t off,const void *bytes,uint32_t size) {
    (void)ctx;const uint8_t *p=bytes;
    if(!p||!size||off>=TINYRT_STORE_SIZE||size>TINYRT_STORE_SIZE-off) return TINYRT_INVALID_ARGUMENT;
    for(uint32_t done=0;done<size;) {
        uint32_t n=size-done;if(n>4096) n=4096;
        esp_err_t e=bsp_app_storage_program(off+done,p+done,n);
        if(e!=ESP_OK) return result(e);
        done+=n;vTaskDelay(1);
    }
    return TINYRT_OK;
}
static tinyrt_status_t erase_io(void *ctx,uint32_t off,uint32_t size) {
    (void)ctx;esp_err_t e=bsp_app_storage_erase(off,size);vTaskDelay(1);return result(e);
}
static tinyrt_status_t sync_io(void *ctx) {(void)ctx;return TINYRT_OK;}
tinyrt_status_t tinyrt_port_init(tinyrt_store_io_t *io) {
    if(!io) return TINYRT_INVALID_ARGUMENT;
    s_data_label=NULL;memset(io,0,sizeof(*io));
    esp_err_t e=bsp_app_storage_init();if(e!=ESP_OK) return result(e);
    const char *label=bsp_app_data_partition_label();if(!label) return TINYRT_IO_ERROR;
    tinyrt_status_t r=check_data_media();if(r!=TINYRT_OK) return r;
    if(psa_crypto_init()!=PSA_SUCCESS) return TINYRT_IO_ERROR;
    e=nvs_flash_init_partition(label);if(e!=ESP_OK) return result(e);
    s_data_label=label;
    *io=(tinyrt_store_io_t){NULL,read_io,program_io,erase_io,sync_io};return TINYRT_OK;
}
static size_t id_length(const char *id) {
    if(!id) return 0;
    size_t len=0;while(len<32&&id[len]) len++;
    if(!len||len>=32) return 0;
    for(size_t i=0;i<len;i++)
        if(!((id[i]>='a'&&id[i]<='z')||(id[i]>='0'&&id[i]<='9')||
             id[i]=='.'||id[i]=='_'||id[i]=='-')) return 0;
    return len;
}
static tinyrt_status_t data_key(const char *id,char key[16]) {
    size_t len=id_length(id);
    if(!s_data_label||!len) return TINYRT_INVALID_ARGUMENT;
    uint8_t digest[32];size_t digest_size=0;
    if(psa_hash_compute(PSA_ALG_SHA_256,(const uint8_t*)id,len,digest,sizeof(digest),
        &digest_size)!=PSA_SUCCESS||digest_size!=32) return TINYRT_IO_ERROR;
    key[0]='a';
    for(unsigned i=0;i<7;i++) snprintf(key+1+2*i,3,"%02x",digest[i]);
    return TINYRT_OK;
}
/* Each save writes one record for both KV and blob. Larger saves migrate to
 * a separate namespace; firmware rollback can still read the last legacy snapshot. */
#define BLOB_MAGIC 0x33564b54u
#define EXT_MAGIC 0x34564b54u /* TKV4: extended KV slots, then optional blob. */
#define EXT_RECORD_SIZE (40u + TINYRT_KV_KEYS_MAX * 4u)
#define RECORD_MAX (EXT_RECORD_SIZE + TINYRT_PORT_BLOB_MAX)
#define NVS_ENTRY_BYTES 32u
/* Count one chunk header per page, the blob index and a possible new
 * namespace. NVS may also skip a first-page tail shorter than 10%. */
#define NVS_BLOB_OVERHEAD_ENTRIES (DATA_SIZE / PAGE_SIZE + 2u + PAGE_SIZE / NVS_ENTRY_BYTES / 10u)
#define BASE_MASK (UINT32_MAX >> (32u - TINYRT_KV_KEYS_BASE))
#define EXT_MASK (UINT32_MAX >> (32u - TINYRT_KV_KEYS_MAX))
typedef struct {
    char key[16];
    uint8_t *bytes;
    size_t size, kv_size;
    bool found, large;
} app_record_t;

static tinyrt_status_t read_record_namespace(const char *id, app_record_t *r, bool large) {
    nvs_handle_t h;
    const char *space = large ? LARGE_NAMESPACE : KV_NAMESPACE;
    esp_err_t e = nvs_open_from_partition(s_data_label, space, NVS_READONLY, &h);
    if (e == ESP_ERR_NVS_NOT_FOUND) return TINYRT_OK;
    if (e != ESP_OK) return result(e);
    if (!r->bytes) r->bytes = malloc(RECORD_MAX);
    if (!r->bytes) {
        nvs_close(h);
        return TINYRT_NO_MEMORY;
    }
    r->size = RECORD_MAX;
    e = nvs_get_blob(h, r->key, r->bytes, &r->size);
    nvs_close(h);
    if (e == ESP_ERR_NVS_NOT_FOUND) return TINYRT_OK;
    if (e == ESP_ERR_NVS_INVALID_LENGTH || e == ESP_ERR_NVS_TYPE_MISMATCH)
        return TINYRT_CORRUPT;
    if (e != ESP_OK) return result(e);
    if (r->size < KV_RECORD_SIZE || r->size > RECORD_MAX) return TINYRT_CORRUPT;
    uint32_t magic = get32(r->bytes);
    r->kv_size = magic == EXT_MAGIC ? EXT_RECORD_SIZE : KV_RECORD_SIZE;
    uint32_t allowed = magic == EXT_MAGIC ? EXT_MASK : BASE_MASK;
    if ((magic != EXT_MAGIC && magic != (r->size == KV_RECORD_SIZE ? KV_MAGIC : BLOB_MAGIC)) ||
        r->size < r->kv_size || r->size - r->kv_size > (large ? TINYRT_PORT_BLOB_MAX : LEGACY_BLOB_MAX) ||
        (get32(r->bytes + 36) & ~allowed)) return TINYRT_CORRUPT;
    const char *stored_id = (const char *)r->bytes + 4;
    size_t len = id_length(stored_id);
    if (!len) return TINYRT_CORRUPT;
    for (size_t i = len; i < 32; ++i) if (stored_id[i]) return TINYRT_CORRUPT;
    if (strcmp(id, stored_id)) return TINYRT_CONFLICT;
    r->found = true;
    r->large = large;
    return TINYRT_OK;
}

static tinyrt_status_t read_record(const char *id, app_record_t *r) {
    tinyrt_status_t status = data_key(id, r->key);
    if (status != TINYRT_OK) return status;
    status = read_record_namespace(id, r, true);
    if (status == TINYRT_OK && !r->found)
        status = read_record_namespace(id, r, false);
    return status;
}

static tinyrt_status_t prepare_record(const char *id, app_record_t *r) {
    tinyrt_status_t status = read_record(id, r);
    if (status != TINYRT_OK || r->found) return status;
    if (!r->bytes) r->bytes = malloc(RECORD_MAX);
    if (!r->bytes) return TINYRT_NO_MEMORY;
    r->kv_size = r->size = KV_RECORD_SIZE;
    memset(r->bytes, 0, KV_RECORD_SIZE);
    put32(r->bytes, KV_MAGIC);
    memcpy(r->bytes + 4, id, strlen(id));
    return TINYRT_OK;
}

static esp_err_t available_nvs_entries(size_t *entries) {
    if (!s_data_label) return ESP_ERR_INVALID_STATE;
    nvs_stats_t stats;
    esp_err_t e = nvs_get_stats(s_data_label, &stats);
    if (e == ESP_OK) *entries = stats.available_entries;
    return e;
}

uint32_t tinyrt_port_blob_available(void) {
    size_t entries;
    if (available_nvs_entries(&entries) != ESP_OK || entries <= NVS_BLOB_OVERHEAD_ENTRIES)
        return 0;

    entries -= NVS_BLOB_OVERHEAD_ENTRIES;
    if (entries >= (RECORD_MAX + NVS_ENTRY_BYTES - 1u) / NVS_ENTRY_BYTES)
        return TINYRT_PORT_BLOB_MAX;

    size_t bytes = entries * NVS_ENTRY_BYTES;
    return bytes > EXT_RECORD_SIZE ? (uint32_t)(bytes - EXT_RECORD_SIZE) : 0;
}

static tinyrt_status_t commit_record(const app_record_t *r, bool erase) {
    if (!erase && r->size - r->kv_size > LEGACY_BLOB_MAX) {
        size_t entries;
        esp_err_t e = available_nvs_entries(&entries);
        if (e != ESP_OK) return result(e);
        /* Minimum data, chunk-header, and index entries. NVS also checks actual page fit. */
        if (entries < (r->size + NVS_ENTRY_BYTES - 1u) / NVS_ENTRY_BYTES + 2u)
            return TINYRT_NO_SPACE;
    }
    nvs_handle_t h;
    const char *space = r->large ? LARGE_NAMESPACE : KV_NAMESPACE;
    esp_err_t e = nvs_open_from_partition(s_data_label, space, NVS_READWRITE, &h);
    if (e != ESP_OK) return result(e);
    e = erase ? nvs_erase_key(h, r->key) : nvs_set_blob(h, r->key, r->bytes, r->size);
    if (e == ESP_OK) e = nvs_commit(h);
    nvs_close(h);
    return result(e);
}

static tinyrt_status_t load_keys(const char *id, uint32_t *mask, int32_t *values, unsigned keys) {
    if (!mask || !values) return TINYRT_INVALID_ARGUMENT;
    *mask = 0;
    memset(values, 0, keys * sizeof(*values));
    app_record_t r = {0};
    tinyrt_status_t status = read_record(id, &r);
    if (status == TINYRT_OK && r.found) {
        *mask = get32(r.bytes + 36) & (keys == TINYRT_KV_KEYS_BASE ? BASE_MASK : EXT_MASK);
        if (r.kv_size == KV_RECORD_SIZE) keys = TINYRT_KV_KEYS_BASE;
        for (unsigned i = 0; i < keys; ++i) {
            uint32_t bits = get32(r.bytes + 40 + 4 * i);
            memcpy(&values[i], &bits, sizeof(bits));
        }
    }
    free(r.bytes);
    return status;
}

static void update_keys(app_record_t *r, uint32_t mask, const int32_t *values, unsigned keys) {
    uint32_t allowed = keys == TINYRT_KV_KEYS_BASE ? BASE_MASK : EXT_MASK;
    if ((mask & ~BASE_MASK) && r->kv_size == KV_RECORD_SIZE) {
        memmove(r->bytes + EXT_RECORD_SIZE, r->bytes + KV_RECORD_SIZE, r->size - KV_RECORD_SIZE);
        r->size += EXT_RECORD_SIZE - KV_RECORD_SIZE;
        r->kv_size = EXT_RECORD_SIZE;
        put32(r->bytes, EXT_MAGIC);
    }
    if (r->kv_size == KV_RECORD_SIZE) keys = TINYRT_KV_KEYS_BASE;
    put32(r->bytes + 36, mask | (get32(r->bytes + 36) & ~allowed));
    for (unsigned i = 0; i < keys; ++i) put32(r->bytes + 40 + 4 * i, (uint32_t)values[i]);
}

static tinyrt_status_t save_keys(const char *id, uint32_t mask, const int32_t *values, unsigned keys) {
    uint32_t allowed = keys == TINYRT_KV_KEYS_BASE ? BASE_MASK : EXT_MASK;
    if (!values || (mask & ~allowed)) return TINYRT_INVALID_ARGUMENT;
    app_record_t r = {0};
    tinyrt_status_t status = prepare_record(id, &r);
    if (status == TINYRT_OK) {
        update_keys(&r, mask, values, keys);
        status = commit_record(&r, false);
    }
    free(r.bytes);
    return status;
}

tinyrt_status_t tinyrt_port_kv_load(const char *id, uint32_t *mask, int32_t values[TINYRT_KV_KEYS_BASE]) {
    return load_keys(id, mask, values, TINYRT_KV_KEYS_BASE);
}

tinyrt_status_t tinyrt_port_kv_load_extended(const char *id, uint32_t *mask, int32_t values[TINYRT_KV_KEYS_MAX]) {
    return load_keys(id, mask, values, TINYRT_KV_KEYS_MAX);
}

tinyrt_status_t tinyrt_port_kv_save(const char *id, uint32_t mask, const int32_t values[TINYRT_KV_KEYS_BASE]) {
    return save_keys(id, mask, values, TINYRT_KV_KEYS_BASE);
}

tinyrt_status_t tinyrt_port_kv_save_extended(const char *id, uint32_t mask, const int32_t values[TINYRT_KV_KEYS_MAX]) {
    return save_keys(id, mask, values, TINYRT_KV_KEYS_MAX);
}

tinyrt_status_t tinyrt_port_kv_clear(const char *id) {
    app_record_t r = {0};
    tinyrt_status_t status = read_record(id, &r);
    if (status == TINYRT_OK && r.found) {
        status = commit_record(&r, true);
        if (status == TINYRT_OK && r.large) {
            r.found = false;
            status = read_record_namespace(id, &r, false);
            if (status == TINYRT_OK && r.found) status = commit_record(&r, true);
        }
    }
    free(r.bytes);
    return status;
}

int32_t tinyrt_port_blob_read(const char *id, void *dst, uint32_t length) {
    if (length > TINYRT_PORT_BLOB_MAX) return -2;
    if (!dst && length) return -1;
    app_record_t r = {0};
    tinyrt_status_t status = read_record(id, &r);
    int32_t count = 0;
    if (status != TINYRT_OK) count = -1;
    else if (r.found) {
        count = (int32_t)(r.size - r.kv_size);
        if ((uint32_t)count > length) count = -2;
        else if (count) memcpy(dst, r.bytes + r.kv_size, (size_t)count);
    }
    free(r.bytes);
    return count;
}

static void update_blob(app_record_t *r, const void *src, uint32_t length) {
    if (length) memcpy(r->bytes + r->kv_size, src, length);
    if (r->kv_size == KV_RECORD_SIZE) put32(r->bytes, length ? BLOB_MAGIC : KV_MAGIC);
    r->size = r->kv_size + length;
    if (length > LEGACY_BLOB_MAX) r->large = true;
}

int32_t tinyrt_port_blob_write(const char *id, const void *src, uint32_t length) {
    if (length > TINYRT_PORT_BLOB_MAX) return -2;
    if (!src && length) return -1;
    app_record_t r = {0};
    tinyrt_status_t status = prepare_record(id, &r);
    if (status == TINYRT_OK && (r.size != r.kv_size + length ||
        (length && memcmp(src, r.bytes + r.kv_size, length)))) {
        update_blob(&r, src, length);
        status = commit_record(&r, false);
    }
    free(r.bytes);
    return status == TINYRT_OK ? (int32_t)length : status == TINYRT_NO_SPACE ? -2 : -1;
}

tinyrt_status_t tinyrt_port_save_state(const char *id, uint32_t mask, const int32_t *values,
                                       const void *blob, uint32_t length) {
    if (!values || (mask & ~EXT_MASK) || length > TINYRT_PORT_BLOB_MAX || (!blob && length))
        return TINYRT_INVALID_ARGUMENT;
    app_record_t r = {0};
    tinyrt_status_t status = prepare_record(id, &r);
    if (status == TINYRT_OK) {
        update_keys(&r, mask, values, TINYRT_KV_KEYS_MAX);
        update_blob(&r, blob, length);
        status = commit_record(&r, false);
    }
    free(r.bytes);
    return status;
}
