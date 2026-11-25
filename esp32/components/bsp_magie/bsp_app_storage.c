#include "bsp_app_storage.h"
#include "esp_flash.h"
#include "esp_partition.h"
#include "esp_heap_caps.h"
#include <stdbool.h>
#include <string.h>
#include "sdkconfig.h"

/* 只接受显式声明的完整布局；旧素材尾部不能隐式注册为应用区。 */
#define PACKAGE_BASE 0xC10000u
#define PACKAGE_SIZE 0x3E0000u
#define APP_SLOT_SIZE 0x380000u
#define APP_SLOT_1_BASE 0x390000u
#define ASSET_BASE 0x710000u
#define ASSET_SIZE 0x4E0000u
#define COREDUMP_BASE (ASSET_BASE+ASSET_SIZE)
#define COREDUMP_SIZE 0x20000u
#define DATA_BASE 0xFF0000u
#define DATA_SIZE 0x10000u
#define FLASH_SIZE 0x1000000u
#define SECTOR_SIZE 4096u
static const esp_partition_t *s_packages;
static const esp_partition_t *s_data;
static bool s_ready;
typedef struct {const char *label; uint8_t type,subtype; uint32_t address,size;} layout_t;
static const layout_t s_expected[] = {
    {"nvs",1,2,0x9000,0x4000}, {"otadata",1,0,0xD000,0x2000},
    {"phy_init",1,1,0xF000,0x1000}, {"ota_0",0,0x10,0x10000,APP_SLOT_SIZE},
    {"ota_1",0,0x11,APP_SLOT_1_BASE,APP_SLOT_SIZE}, {"storage",1,0x82,ASSET_BASE,ASSET_SIZE},
    {"app_packages",1,0x06,PACKAGE_BASE,PACKAGE_SIZE},
    {"app_data",1,2,DATA_BASE,DATA_SIZE},
    {"coredump",1,0x03,COREDUMP_BASE,COREDUMP_SIZE},
};
#define LAYOUT_COUNT (sizeof(s_expected)/sizeof(s_expected[0]))
static bool matches(const esp_partition_t *p,const layout_t *e) {
    return !strcmp(p->label,e->label) && p->type==e->type && p->subtype==e->subtype &&
        p->address==e->address && p->size==e->size && p->erase_size==SECTOR_SIZE &&
        p->flash_chip==esp_flash_default_chip && !p->encrypted && !p->readonly;
}
esp_err_t bsp_app_storage_init(void) {
    if(s_ready) return ESP_OK;
    uint32_t physical=0,usable=0;
    if(esp_flash_get_physical_size(NULL,&physical)!=ESP_OK || physical!=FLASH_SIZE ||
       esp_flash_get_size(NULL,&usable)!=ESP_OK || usable!=FLASH_SIZE) return ESP_ERR_NOT_SUPPORTED;
    bool seen[LAYOUT_COUNT]={false};
    esp_partition_iterator_t it=esp_partition_find(ESP_PARTITION_TYPE_ANY,ESP_PARTITION_SUBTYPE_ANY,NULL);
    while(it) {
        const esp_partition_t *p=esp_partition_get(it);int found=-1;
        for(unsigned i=0;i<LAYOUT_COUNT;i++) if(matches(p,&s_expected[i])&&!seen[i]) {found=(int)i;seen[i]=true;break;}
        if(found<0) {esp_partition_iterator_release(it);return ESP_ERR_INVALID_STATE;}
        it=esp_partition_next(it);
    }
    for(unsigned i=0;i<LAYOUT_COUNT;i++) if(!seen[i]) return ESP_ERR_INVALID_STATE;
    s_packages=esp_partition_find_first(ESP_PARTITION_TYPE_DATA,0x06,"app_packages");
    if(!s_packages||!matches(s_packages,&s_expected[6])) return ESP_ERR_INVALID_STATE;
    s_data=esp_partition_find_first(ESP_PARTITION_TYPE_DATA,0x02,"app_data");
    if(!s_data||!matches(s_data,&s_expected[7])) return ESP_ERR_INVALID_STATE;
    s_ready=true;return ESP_OK;
}
static bool range(uint32_t off,size_t n) {
    return s_ready && n && n<=SECTOR_SIZE && off<PACKAGE_SIZE && n<=PACKAGE_SIZE-off;
}
esp_err_t bsp_app_storage_read(uint32_t off,void *bytes,size_t n) {
    if(!bytes||!range(off,n)) return ESP_ERR_INVALID_ARG;
    return esp_partition_read(s_packages,off,bytes,n);
}
esp_err_t bsp_app_storage_program(uint32_t off,const void *bytes,size_t n) {
    if(!bytes||!range(off,n)) return ESP_ERR_INVALID_ARG;
    return esp_partition_write(s_packages,off,bytes,n);
}
esp_err_t bsp_app_storage_erase(uint32_t off,size_t n) {
    if(!range(off,n)||off%SECTOR_SIZE||n!=SECTOR_SIZE) return ESP_ERR_INVALID_ARG;
    return esp_partition_erase_range(s_packages,off,n);
}
const char *bsp_app_data_partition_label(void) {return s_ready?"app_data":NULL;}

esp_err_t bsp_app_data_read(uint32_t off,void *bytes,size_t n) {
    if(!s_ready||!bytes||!n||n>SECTOR_SIZE||off>=DATA_SIZE||n>DATA_SIZE-off)
        return ESP_ERR_INVALID_ARG;
    return esp_partition_read(s_data,off,bytes,n);
}

esp_err_t bsp_app_memory_stats(bsp_app_memory_stats_t *out) {
    if(!out) return ESP_ERR_INVALID_ARG;
    memset(out,0,sizeof(*out));
    uint32_t internal=MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT;
    uint32_t external=MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT;
    multi_heap_info_t info={0};
    out->internal_total=(uint32_t)heap_caps_get_total_size(internal);
    /* 同类内存的 free/largest 必须取自同一次统计，避免并发释放后大小倒挂。 */
    heap_caps_get_info(&info,internal);
    out->internal_free=(uint32_t)info.total_free_bytes;
    out->internal_largest=(uint32_t)info.largest_free_block;
    out->external_total=(uint32_t)heap_caps_get_total_size(external);
    heap_caps_get_info(&info,external);
    out->external_free=(uint32_t)info.total_free_bytes;
    out->external_largest=(uint32_t)info.largest_free_block;
    return ESP_OK;
}
