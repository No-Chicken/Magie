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
#include <string.h>

#define DATA_SIZE 0x10000u
#define PAGE_SIZE 4096u
#define KV_NAMESPACE "tinyrt_v1"
#define KV_RECORD_SIZE 104u
#define KV_MAGIC 0x32564b54u /* TKV2: magic + app_id[32] + mask + values[16], LE. */
static const char *s_data_label;

static tinyrt_status_t result(esp_err_t e) {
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
/* The namespace is never created by reads or clears. Each app is ONE atomic
 * NVS blob; its full canonical identity protects the truncated key hash. */
static tinyrt_status_t read_record(const char *id,const char key[16],
                                  uint8_t record[KV_RECORD_SIZE],bool *found) {
    *found=false;nvs_handle_t h;
    esp_err_t e=nvs_open_from_partition(s_data_label,KV_NAMESPACE,NVS_READONLY,&h);
    if(e==ESP_ERR_NVS_NOT_FOUND) return TINYRT_OK;
    if(e!=ESP_OK) return result(e);
    size_t n=KV_RECORD_SIZE;e=nvs_get_blob(h,key,record,&n);nvs_close(h);
    if(e==ESP_ERR_NVS_NOT_FOUND) return TINYRT_OK;
    if(e==ESP_ERR_NVS_INVALID_LENGTH||e==ESP_ERR_NVS_TYPE_MISMATCH) return TINYRT_CORRUPT;
    if(e!=ESP_OK) return result(e);
    if(n!=KV_RECORD_SIZE||get32(record)!=KV_MAGIC||(get32(record+36)&0xffff0000u))
        return TINYRT_CORRUPT;
    size_t len=id_length((const char*)record+4);
    if(!len) return TINYRT_CORRUPT;
    for(size_t i=len;i<32;i++) if(record[4+i]) return TINYRT_CORRUPT;
    if(strcmp((const char*)record+4,id)) return TINYRT_CONFLICT;
    *found=true;return TINYRT_OK;
}
tinyrt_status_t tinyrt_port_kv_load(const char *id,uint32_t *mask,int32_t values[16]) {
    if(!mask||!values) return TINYRT_INVALID_ARGUMENT;
    *mask=0;memset(values,0,16*sizeof(*values));
    char key[16];tinyrt_status_t r=data_key(id,key);if(r!=TINYRT_OK) return r;
    uint8_t record[KV_RECORD_SIZE];bool found;
    r=read_record(id,key,record,&found);if(r!=TINYRT_OK||!found) return r;
    *mask=get32(record+36);
    for(unsigned i=0;i<16;i++) {
        uint32_t bits=get32(record+40+4*i);memcpy(&values[i],&bits,sizeof(bits));
    }
    return TINYRT_OK;
}
tinyrt_status_t tinyrt_port_kv_save(const char *id,uint32_t mask,const int32_t values[16]) {
    if(!values||(mask&0xffff0000u)) return TINYRT_INVALID_ARGUMENT;
    char key[16];tinyrt_status_t r=data_key(id,key);if(r!=TINYRT_OK) return r;
    uint8_t record[KV_RECORD_SIZE];bool found;
    r=read_record(id,key,record,&found);if(r!=TINYRT_OK) return r;
    memset(record,0,sizeof(record));put32(record,KV_MAGIC);
    memcpy(record+4,id,strlen(id));put32(record+36,mask);
    for(unsigned i=0;i<16;i++) put32(record+40+4*i,(uint32_t)values[i]);
    nvs_handle_t h;esp_err_t e=nvs_open_from_partition(s_data_label,KV_NAMESPACE,NVS_READWRITE,&h);
    if(e!=ESP_OK) return result(e);
    e=nvs_set_blob(h,key,record,sizeof(record));
    if(e==ESP_OK) e=nvs_commit(h);
    nvs_close(h);return result(e);
}
tinyrt_status_t tinyrt_port_kv_clear(const char *id) {
    char key[16];tinyrt_status_t r=data_key(id,key);if(r!=TINYRT_OK) return r;
    uint8_t record[KV_RECORD_SIZE];bool found;
    r=read_record(id,key,record,&found);if(r!=TINYRT_OK||!found) return r;
    nvs_handle_t h;esp_err_t e=nvs_open_from_partition(s_data_label,KV_NAMESPACE,NVS_READWRITE,&h);
    if(e!=ESP_OK) return result(e);
    e=nvs_erase_key(h,key);
    if(e==ESP_OK) e=nvs_commit(h);
    nvs_close(h);return result(e);
}
