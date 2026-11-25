#include "tinyrt_port.h"
#include "bsp_app_storage.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "psa/crypto.h"
#include "esp_rom_crc.h"
#include <windows.h>
#include <bcrypt.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>

static unsigned checks, failures;
#define CHECK(x) do { checks++; if(!(x)) { failures++; printf("FAIL line %d: %s\n",__LINE__,#x); } } while(0)
static uint8_t media[65536];
static unsigned nvs_inits, writes, rw_opens, namespace_count, blob_sets, string_sets;
static int fail_read_at, fail_get, fail_set, fail_open, fail_erase, fail_commit;
static bool hash_collision, fail_stats;
static size_t available_entries;
typedef struct {char name[16];} space_t;
typedef struct {bool used; unsigned ns; char key[16]; uint8_t bytes[40+4*TINYRT_KV_KEYS_MAX+TINYRT_PORT_BLOB_MAX]; size_t size; bool string;} item_t;
static space_t spaces[254];
static item_t items[64];
static unsigned handle_ns;
static nvs_open_mode_t handle_mode;

static void reset(void) {
    memset(media,255,sizeof(media)); memset(spaces,0,sizeof(spaces)); memset(items,0,sizeof(items));
    nvs_inits=writes=rw_opens=namespace_count=blob_sets=string_sets=0;
    fail_read_at=-1; fail_get=fail_set=fail_open=fail_erase=fail_commit=0; hash_collision=false;
    fail_stats=false;available_entries=1000;
}
static void put32(uint8_t *p,uint32_t v) {for(unsigned i=0;i<4;i++) p[i]=(uint8_t)(v>>(i*8));}
static void known_page(unsigned page,uint32_t state) {
    uint8_t *p=media+page*4096;
    memset(p,255,4096);put32(p,state);put32(p+4,0);p[8]=0xfe;
    /* Independent fixture: Python zlib.crc32(header[4:28], 0xffffffff). */
    put32(p+28,0xb9ba2d84u);
}
static tinyrt_status_t init(void) {tinyrt_store_io_t io;return tinyrt_port_init(&io);}
esp_err_t bsp_app_storage_init(void) {return ESP_OK;}
const char *bsp_app_data_partition_label(void) {return "app_data";}
esp_err_t bsp_app_data_read(uint32_t offset,void *out,size_t n) {
    if(!out||!n||n>4096||offset>=sizeof(media)||n>sizeof(media)-offset) return ESP_ERR_INVALID_ARG;
    if(fail_read_at>=0&&offset<=(uint32_t)fail_read_at&&(uint32_t)fail_read_at-offset<n) return ESP_FAIL;
    memcpy(out,media+offset,n);return ESP_OK;
}
esp_err_t bsp_app_storage_read(uint32_t o,void *p,size_t n) {(void)o;memset(p,255,n);return ESP_OK;}
esp_err_t bsp_app_storage_program(uint32_t o,const void *p,size_t n) {(void)o;(void)p;(void)n;writes++;return ESP_OK;}
esp_err_t bsp_app_storage_erase(uint32_t o,size_t n) {(void)o;(void)n;writes++;return ESP_OK;}
void vTaskDelay(unsigned ticks) {(void)ticks;}
psa_status_t psa_crypto_init(void) {return PSA_SUCCESS;}
psa_status_t psa_hash_compute(int alg,const uint8_t *p,size_t n,uint8_t *out,size_t cap,size_t *size) {
    if(alg!=PSA_ALG_SHA_256||cap<32||n>UINT32_MAX) return -1;
    if(hash_collision) memset(out,0x42,32);
    else {
        BCRYPT_ALG_HANDLE h=NULL;
        if(BCryptOpenAlgorithmProvider(&h,BCRYPT_SHA256_ALGORITHM,NULL,0)<0) return -1;
        NTSTATUS status=BCryptHash(h,NULL,0,(PUCHAR)p,(ULONG)n,out,32);
        BCryptCloseAlgorithmProvider(h,0);
        if(status<0) return -1;
    }
    *size=32;return PSA_SUCCESS;
}
esp_err_t nvs_flash_init_partition(const char *label) {
    (void)label;nvs_inits++;
    /* Models IDF's write-capable initialization, including corrupt-page activation. */
    writes++;return ESP_OK;
}
esp_err_t nvs_open_from_partition(const char *label,const char *name,nvs_open_mode_t mode,nvs_handle_t *h) {
    (void)label;
    if(fail_open) return ESP_FAIL;
    unsigned i;for(i=0;i<namespace_count;i++) if(!strcmp(spaces[i].name,name)) break;
    if(mode==NVS_READWRITE) rw_opens++;
    if(i==namespace_count) {
        if(mode==NVS_READONLY) return ESP_ERR_NVS_NOT_FOUND;
        if(namespace_count>=254) return ESP_FAIL;
        snprintf(spaces[i].name,sizeof(spaces[i].name),"%s",name);namespace_count++;writes++;
    }
    handle_ns=i;handle_mode=mode;*h=1;return ESP_OK;
}
static item_t *find_item(const char *key) {
    for(unsigned i=0;i<64;i++) if(items[i].used&&items[i].ns==handle_ns&&!strcmp(items[i].key,key)) return &items[i];
    return NULL;
}
static esp_err_t get_item(const char *key,void *out,size_t *size,bool string) {
    if(fail_get) return ESP_FAIL;
    item_t *p=find_item(key);if(!p) return ESP_ERR_NVS_NOT_FOUND;
    if(p->string!=string) return ESP_ERR_NVS_TYPE_MISMATCH;
    if(*size<p->size) {*size=p->size;return ESP_ERR_NVS_INVALID_LENGTH;}
    memcpy(out,p->bytes,p->size);*size=p->size;return ESP_OK;
}
static esp_err_t set_item(const char *key,const void *out,size_t size,bool string) {
    if(fail_set) return ESP_FAIL;
    if(handle_mode!=NVS_READWRITE||size>sizeof(items[0].bytes)) return ESP_FAIL;
    item_t *p=find_item(key);
    if(!p) for(unsigned i=0;i<64;i++) if(!items[i].used) {p=&items[i];break;}
    if(!p) return ESP_FAIL;
    p->used=true;p->ns=handle_ns;p->size=size;p->string=string;
    snprintf(p->key,sizeof(p->key),"%s",key);memcpy(p->bytes,out,size);writes++;return ESP_OK;
}
esp_err_t nvs_get_str(nvs_handle_t h,const char *key,char *out,size_t *n) {(void)h;return get_item(key,out,n,true);}
esp_err_t nvs_get_blob(nvs_handle_t h,const char *key,void *out,size_t *n) {(void)h;return get_item(key,out,n,false);}
esp_err_t nvs_set_str(nvs_handle_t h,const char *key,const char *out) {(void)h;string_sets++;return set_item(key,out,strlen(out)+1,true);}
esp_err_t nvs_set_blob(nvs_handle_t h,const char *key,const void *out,size_t n) {(void)h;blob_sets++;return set_item(key,out,n,false);}
esp_err_t nvs_erase_all(nvs_handle_t h) {
    (void)h;if(fail_erase) return ESP_FAIL;
    for(unsigned i=0;i<64;i++) if(items[i].used&&items[i].ns==handle_ns) items[i].used=false;
    writes++;return ESP_OK;
}
esp_err_t nvs_erase_key(nvs_handle_t h,const char *key) {
    (void)h;if(fail_erase) return ESP_FAIL;
    item_t *p=find_item(key);if(!p) return ESP_ERR_NVS_NOT_FOUND;
    p->used=false;writes++;return ESP_OK;
}
esp_err_t nvs_get_stats(const char *label, nvs_stats_t *stats) {
    (void)label;stats->available_entries=available_entries;return fail_stats?ESP_FAIL:ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t h) {(void)h;return fail_commit?ESP_FAIL:ESP_OK;}
void nvs_close(nvs_handle_t h) {(void)h;}

static void test_media_guard(void) {
    reset();CHECK(init()==TINYRT_OK);CHECK(nvs_inits==1);
    /* A dirty byte anywhere on an otherwise blank page is unknown media. */
    for(unsigned page=0;page<16;page++) {
        reset();media[page*4096+4095]=0;
        CHECK(init()==TINYRT_CORRUPT);CHECK(nvs_inits==0&&writes==0);
    }
    reset();known_page(0,0xfffffffe);media[65535]=0;
    CHECK(init()==TINYRT_CORRUPT);CHECK(nvs_inits==0&&writes==0);
    const uint32_t accepted[]={0xfffffffe,0xfffffffc,0xfffffff8};
    for(unsigned i=0;i<3;i++) {
        reset();known_page(15,accepted[i]);
        CHECK(esp_rom_crc32_le(0xffffffff,media+15*4096+4,24)==0xb9ba2d84);
        CHECK(init()==TINYRT_OK);CHECK(nvs_inits==1);
    }
    /* Unknown state, corrupt header, old/new version, reserved-byte damage. */
    for(unsigned kind=0;kind<7;kind++) {
        reset();known_page(3,0xfffffffe);uint8_t *p=media+3*4096;
        if(kind==0) put32(p,0xfffffff0);
        if(kind==1) put32(p,0xffffffff);
        if(kind==2) p[28]^=1;
        if(kind==3) p[8]=0xff;
        if(kind==4) p[8]=0xfd;
        if(kind==5) p[9]=0;
        if(kind==6) p[4]^=1;
        if(kind==3||kind==4||kind==5) put32(p+28,esp_rom_crc32_le(0xffffffff,p+4,24));
        CHECK(init()==TINYRT_CORRUPT);CHECK(nvs_inits==0&&writes==0);
    }
    reset();fail_read_at=65535;CHECK(init()==TINYRT_IO_ERROR);CHECK(nvs_inits==0&&writes==0);
    reset();CHECK(init()==TINYRT_OK);media[65535]=0;unsigned old=writes;
    CHECK(init()==TINYRT_CORRUPT);
    int32_t v[16]={0};CHECK(tinyrt_port_kv_save("app",1,v)!=TINYRT_OK);CHECK(writes==old);
}
static void test_empty_no_writes(void) {
    reset();CHECK(init()==TINYRT_OK);unsigned before=writes;
    uint32_t mask=1;int32_t values[16];memset(values,1,sizeof(values));
    CHECK(tinyrt_port_kv_load("missing",&mask,values)==TINYRT_OK);
    CHECK(mask==0&&values[15]==0);
    bool all_ok=true;
    for(unsigned i=0;i<600;i++) {char id[32];snprintf(id,sizeof(id),"missing.%u",i);if(tinyrt_port_kv_clear(id)!=TINYRT_OK) all_ok=false;}
    CHECK(all_ok);CHECK(namespace_count==0);CHECK(rw_opens==0);CHECK(writes==before);
}
static void test_roundtrip_and_reclaim(void) {
    reset();CHECK(init()==TINYRT_OK);
    int32_t a[16]={-2147483647-1,2147483647,-42,99},b[16]={7},out[16];uint32_t mask;
    CHECK(tinyrt_port_kv_save("demo.counter",0x800f,a)==TINYRT_OK);
    CHECK(namespace_count==1&&!strcmp(spaces[0].name,"tinyrt_v1"));
    CHECK(blob_sets==1&&string_sets==0);
    item_t *record=NULL;for(unsigned i=0;i<64;i++) if(items[i].used&&!items[i].string) {record=&items[i];break;}
    CHECK(record&&record->size==104);
    if(record&&record->size==104) CHECK(!strcmp((char*)record->bytes+4,"demo.counter"));
    unsigned before=writes,opens=rw_opens;
    CHECK(tinyrt_port_kv_load("demo.counter",&mask,out)==TINYRT_OK);
    CHECK(mask==0x800f&&!memcmp(a,out,sizeof(a)));CHECK(writes==before&&rw_opens==opens);
    CHECK(tinyrt_port_kv_save("other",1,b)==TINYRT_OK);
    CHECK(tinyrt_port_kv_clear("demo.counter")==TINYRT_OK);
    CHECK(tinyrt_port_kv_load("other",&mask,out)==TINYRT_OK&&mask==1&&out[0]==7);
    CHECK(tinyrt_port_kv_load("demo.counter",&mask,out)==TINYRT_OK&&mask==0);
    bool all_ok=true;
    for(unsigned i=0;i<600;i++) {
        char id[32];snprintf(id,sizeof(id),"cycle.%u",i);
        if(tinyrt_port_kv_save(id,1,b)!=TINYRT_OK||tinyrt_port_kv_clear(id)!=TINYRT_OK) all_ok=false;
    }
    CHECK(all_ok);CHECK(namespace_count==1);
}
static void test_collisions(void) {
    reset();CHECK(init()==TINYRT_OK);hash_collision=true;
    int32_t v[16]={17},out[16];uint32_t mask;
    CHECK(tinyrt_port_kv_save("one",1,v)==TINYRT_OK);
    unsigned before=writes,opens=rw_opens;
    CHECK(tinyrt_port_kv_load("two",&mask,out)==TINYRT_CONFLICT&&mask==0);
    CHECK(tinyrt_port_kv_save("two",1,v)==TINYRT_CONFLICT);
    CHECK(tinyrt_port_kv_clear("two")==TINYRT_CONFLICT);
    CHECK(writes==before&&rw_opens==opens);
    CHECK(tinyrt_port_kv_load("one",&mask,out)==TINYRT_OK&&mask==1&&out[0]==17);
}
static void test_corruption_and_io(void) {
    reset();CHECK(init()==TINYRT_OK);
    int32_t v[16]={17},out[16];uint32_t mask;
    CHECK(tinyrt_port_kv_save("one",1,v)==TINYRT_OK);
    unsigned before=writes;fail_get=1;
    CHECK(tinyrt_port_kv_load("one",&mask,out)==TINYRT_IO_ERROR);
    CHECK(tinyrt_port_kv_save("one",1,v)==TINYRT_IO_ERROR);
    CHECK(tinyrt_port_kv_clear("one")==TINYRT_IO_ERROR);CHECK(writes==before);fail_get=0;
    fail_set=1;v[0]=99;CHECK(tinyrt_port_kv_save("one",1,v)==TINYRT_IO_ERROR);fail_set=0;
    CHECK(tinyrt_port_kv_load("one",&mask,out)==TINYRT_OK&&out[0]==17);
    fail_erase=1;CHECK(tinyrt_port_kv_clear("one")==TINYRT_IO_ERROR);fail_erase=0;
    CHECK(tinyrt_port_kv_load("one",&mask,out)==TINYRT_OK&&out[0]==17);
    fail_open=1;CHECK(tinyrt_port_kv_clear("one")==TINYRT_IO_ERROR);fail_open=0;
    fail_commit=1;CHECK(tinyrt_port_kv_save("one",1,v)==TINYRT_IO_ERROR);fail_commit=0;
    item_t *record=NULL;for(unsigned i=0;i<64;i++) if(items[i].used&&!items[i].string) {record=&items[i];break;}
    CHECK(record!=NULL);
    if(record) {
        uint8_t saved[160];memcpy(saved,record->bytes,record->size);size_t n=record->size;
        for(unsigned kind=0;kind<4;kind++) {
            memcpy(record->bytes,saved,n);record->size=n;
            if(kind==0) record->size=n-1;
            if(kind==1) record->bytes[0]^=1;
            if(kind==2&&n==104) record->bytes[39]=0x80;
            if(kind==3&&n==104) record->bytes[35]=1;
            if((kind==2||kind==3)&&n!=104) continue;
            before=writes;
            CHECK(tinyrt_port_kv_load("one",&mask,out)==TINYRT_CORRUPT&&mask==0);
            CHECK(tinyrt_port_kv_clear("one")==TINYRT_CORRUPT);
            CHECK(tinyrt_port_kv_save("one",1,v)==TINYRT_CORRUPT);CHECK(writes==before);
        }
    }
}
static void test_blob(void) {
    reset();CHECK(init()==TINYRT_OK);
    unsigned initial_writes=writes;
    CHECK(tinyrt_port_blob_available()==TINYRT_PORT_BLOB_MAX);
    available_entries=80;
    uint32_t capacity=tinyrt_port_blob_available();
    CHECK(capacity>0 && capacity<80u*32u && capacity<TINYRT_PORT_BLOB_MAX);
    available_entries=1;CHECK(tinyrt_port_blob_available()==0);
    fail_stats=true;available_entries=1000;CHECK(tinyrt_port_blob_available()==0);
    fail_stats=false;CHECK(writes==initial_writes);
    uint8_t data[2048],readback[2048];
    for(unsigned i=0;i<sizeof(data);i++) data[i]=(uint8_t)(i*17);
    int32_t values[16]={-999},out[16];uint32_t mask;
    CHECK(tinyrt_port_blob_read("blob",readback,sizeof(readback))==0);
    CHECK(tinyrt_port_kv_save("blob",1,values)==TINYRT_OK);
    CHECK(tinyrt_port_blob_write("blob",data,sizeof(data))==2048);
    CHECK(tinyrt_port_kv_load("blob",&mask,out)==TINYRT_OK && mask==1 && out[0]==-999);
    values[0]=101;
    CHECK(tinyrt_port_kv_save("blob",1,values)==TINYRT_OK);
    memset(readback,0x5a,sizeof(readback));
    CHECK(tinyrt_port_blob_read("blob",readback,2047)==-2 && readback[0]==0x5a);
    CHECK(tinyrt_port_blob_read("blob",readback,sizeof(readback))==2048);
    CHECK(!memcmp(data,readback,sizeof(data)));
    CHECK(tinyrt_port_blob_write("blob",data,TINYRT_PORT_BLOB_MAX+1u)==-2);
    unsigned before=writes;
    CHECK(tinyrt_port_blob_write("blob",data,2048)==2048 && writes==before);
    fail_set=1;CHECK(tinyrt_port_blob_write("blob",data,2)==-1);fail_set=0;
    CHECK(tinyrt_port_blob_read("blob",readback,2048)==2048);
    CHECK(tinyrt_port_blob_write("other",data,3)==3);
    CHECK(tinyrt_port_kv_clear("blob")==TINYRT_OK);
    CHECK(tinyrt_port_blob_read("blob",readback,2048)==0);
    CHECK(tinyrt_port_kv_load("blob",&mask,out)==TINYRT_OK && mask==0);
    CHECK(tinyrt_port_blob_read("other",readback,2048)==3 && !memcmp(data,readback,3));
    CHECK(tinyrt_port_blob_write("other",NULL,0)==0);
    CHECK(tinyrt_port_blob_read("other",NULL,0)==0);
    for (unsigned i=0; i<16; ++i) {
        char id[16]; snprintf(id,sizeof(id),"slot.%u",i);
        data[0]=(uint8_t)i;
        CHECK(tinyrt_port_blob_write(id,data,sizeof(data))==2048);
    }
    for (unsigned i=0; i<16; ++i) {
        char id[16]; snprintf(id,sizeof(id),"slot.%u",i);
        CHECK(tinyrt_port_blob_read(id,readback,sizeof(readback))==2048 && readback[0]==i);
    }
    hash_collision=true;
    CHECK(tinyrt_port_blob_write("one",data,1)==1);
    CHECK(tinyrt_port_blob_read("two",readback,1)==-1);
    CHECK(tinyrt_port_blob_write("two",data,2)==-1);
}
static void test_extended_keys(void) {
    reset();CHECK(init()==TINYRT_OK);
    const char *id="upgrade";
    const uint32_t high=1u<<(TINYRT_KV_KEYS_MAX-1);
    uint32_t mask=0;
    int32_t values[TINYRT_KV_KEYS_MAX]={11},base[16]={0};
    uint8_t payload[2048],out[2048];
    memset(payload,0x7d,sizeof(payload));
    CHECK(tinyrt_port_kv_save(id,1,values)==TINYRT_OK);
    CHECK(tinyrt_port_kv_load_extended(id,&mask,values)==TINYRT_OK && mask==1 && values[0]==11);
    CHECK(tinyrt_port_blob_write(id,payload,sizeof(payload))==2048);
    CHECK(tinyrt_port_kv_load_extended(id,&mask,values)==TINYRT_OK && values[16]==0);
    values[TINYRT_KV_KEYS_MAX-1]=-98;
    CHECK(tinyrt_port_kv_save_extended(id,1|high,values)==TINYRT_OK);
    CHECK(tinyrt_port_blob_read(id,out,sizeof(out))==2048 && !memcmp(payload,out,sizeof(out)));
    CHECK(tinyrt_port_kv_load(id,&mask,base)==TINYRT_OK && mask==1 && base[0]==11);
    base[0]=44;
    CHECK(tinyrt_port_kv_save(id,1,base)==TINYRT_OK);
    CHECK(tinyrt_port_kv_load_extended(id,&mask,values)==TINYRT_OK && mask==(1|high));
    CHECK(values[0]==44 && values[TINYRT_KV_KEYS_MAX-1]==-98);
    CHECK(tinyrt_port_blob_write(id,NULL,0)==0);
    CHECK(tinyrt_port_kv_load_extended(id,&mask,values)==TINYRT_OK && values[TINYRT_KV_KEYS_MAX-1]==-98);
    unsigned sets_before=blob_sets;
    values[0]=101;
    CHECK(tinyrt_port_save_state(id,1|high,values,payload,sizeof(payload))==TINYRT_OK);
    CHECK(blob_sets==sets_before+1);
    payload[0]=0xff;
    values[0]=777;
    fail_set=1;
    CHECK(tinyrt_port_save_state(id,1,values,payload,1)==TINYRT_IO_ERROR);
    fail_set=0;
    CHECK(tinyrt_port_blob_read(id,out,sizeof(out))==2048 && out[0]==0x7d);
    CHECK(tinyrt_port_kv_load_extended(id,&mask,values)==TINYRT_OK && mask==(1|high) && values[0]==101);
    CHECK(tinyrt_port_kv_clear(id)==TINYRT_OK);
    CHECK(tinyrt_port_kv_load_extended(id,&mask,values)==TINYRT_OK && !mask);
}
static void test_invalid(void) {
    reset();CHECK(init()==TINYRT_OK);int32_t v[16]={0};uint32_t mask;unsigned before=writes;
    CHECK(tinyrt_port_kv_load(NULL,&mask,v)==TINYRT_INVALID_ARGUMENT);
    CHECK(tinyrt_port_kv_save("",1,v)==TINYRT_INVALID_ARGUMENT);
    CHECK(tinyrt_port_kv_clear("UPPER")==TINYRT_INVALID_ARGUMENT);
    CHECK(tinyrt_port_kv_clear("abcdefghijklmnopqrstuvwxyz123456")==TINYRT_INVALID_ARGUMENT);
    CHECK(tinyrt_port_kv_save("valid",0x10000,v)==TINYRT_INVALID_ARGUMENT);
    CHECK(tinyrt_port_kv_load("valid",NULL,v)==TINYRT_INVALID_ARGUMENT);
    CHECK(writes==before&&namespace_count==0);
}
int main(void) {
    test_media_guard();test_empty_no_writes();test_roundtrip_and_reclaim();
    test_blob();test_extended_keys();test_collisions();test_corruption_and_io();test_invalid();
    printf("port: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
