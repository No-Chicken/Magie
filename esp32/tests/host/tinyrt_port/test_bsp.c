#include "bsp_app_storage.h"
#include "esp_partition.h"
#include "esp_heap_caps.h"
#include <stdio.h>
#include <string.h>
static unsigned checks,failures;
#define CHECK(x) do {checks++;if(!(x)) {failures++;printf("FAIL line %d: %s\n",__LINE__,#x);}}while(0)
static esp_flash_t chip;
esp_flash_t *esp_flash_default_chip=&chip;
static esp_partition_t parts[9]={
    {.label="nvs",.type=1,.subtype=2,.address=0x9000,.size=0x4000,.erase_size=4096,.flash_chip=&chip,.encrypted=false,.readonly=false},
    {.label="otadata",.type=1,.subtype=0,.address=0xd000,.size=0x2000,.erase_size=4096,.flash_chip=&chip,.encrypted=false,.readonly=false},
    {.label="phy_init",.type=1,.subtype=1,.address=0xf000,.size=0x1000,.erase_size=4096,.flash_chip=&chip,.encrypted=false,.readonly=false},
    {.label="ota_0",.type=0,.subtype=0x10,.address=0x10000,.size=0x380000,.erase_size=4096,.flash_chip=&chip,.encrypted=false,.readonly=false},
    {.label="ota_1",.type=0,.subtype=0x11,.address=0x390000,.size=0x380000,.erase_size=4096,.flash_chip=&chip,.encrypted=false,.readonly=false},
    {.label="storage",.type=1,.subtype=0x82,.address=0x710000,.size=0x4e0000,.erase_size=4096,.flash_chip=&chip,.encrypted=false,.readonly=false},
    {.label="app_packages",.type=1,.subtype=0x06,.address=0xc10000,.size=0x3e0000,.erase_size=4096,.flash_chip=&chip,.encrypted=false,.readonly=false},
    {.label="app_data",.type=1,.subtype=2,.address=0xff0000,.size=0x10000,.erase_size=4096,.flash_chip=&chip,.encrypted=false,.readonly=false},
    {.label="coredump",.type=1,.subtype=3,.address=0xbf0000,.size=0x20000,.erase_size=4096,.flash_chip=&chip,.encrypted=false,.readonly=false}
};
struct test_iterator {unsigned index;};
static struct test_iterator iterator;
static unsigned count=9,reads,writes,registrations;
static const esp_partition_t *last_partition;
static uint32_t physical=0x1000000,last_offset;
static size_t last_size;
static unsigned heap_queries,heap_info_calls[2],split_heap_queries;
static bool heap_release_after_read;
static uint32_t heap_values[2][3]={{320000,160000,80000},{8388608,7000000,5000000}};
static unsigned heap_index(uint32_t caps) {
    CHECK(caps==(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)||caps==(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    return (caps&MALLOC_CAP_SPIRAM)?1:0;
}
static size_t heap_query(uint32_t caps,unsigned field) {
    heap_queries++;return heap_values[heap_index(caps)][field];
}
static void release_between_heap_reads(unsigned index) {
    if(heap_release_after_read) {
        heap_values[index][1]=heap_values[index][0]-100;
        heap_values[index][2]=heap_values[index][1];
    }
}
size_t heap_caps_get_total_size(uint32_t caps) {return heap_query(caps,0);}
size_t heap_caps_get_free_size(uint32_t caps) {
    split_heap_queries++;size_t result=heap_query(caps,1);
    release_between_heap_reads(heap_index(caps));return result;
}
size_t heap_caps_get_largest_free_block(uint32_t caps) {split_heap_queries++;return heap_query(caps,2);}
void heap_caps_get_info(multi_heap_info_t *info,uint32_t caps) {
    heap_queries++;unsigned index=heap_index(caps);heap_info_calls[index]++;
    memset(info,0,sizeof(*info));
    info->total_free_bytes=heap_values[index][1];
    info->largest_free_block=heap_values[index][2];
    release_between_heap_reads(index);
}
static void memory_stats_test(void) {
    CHECK(bsp_app_memory_stats(NULL)==ESP_ERR_INVALID_ARG&&heap_queries==0);
    bsp_app_memory_stats_t stats;
    memset(&stats,0xa5,sizeof(stats));
    CHECK(bsp_app_memory_stats(&stats)==ESP_OK&&heap_queries==4);
    CHECK(heap_info_calls[0]==1&&heap_info_calls[1]==1&&split_heap_queries==0);
    CHECK(stats.internal_total==320000&&stats.internal_free==160000&&stats.internal_largest==80000);
    CHECK(stats.external_total==8388608&&stats.external_free==7000000&&stats.external_largest==5000000);
    /* Missing PSRAM must overwrite the prior nonzero result, not leak stale data. */
    memset(heap_values[1],0,sizeof(heap_values[1]));
    CHECK(bsp_app_memory_stats(&stats)==ESP_OK&&heap_queries==8);
    CHECK(stats.internal_total==320000&&stats.external_total==0&&stats.external_free==0&&stats.external_largest==0);
    memset(heap_values[0],0,sizeof(heap_values[0]));
    CHECK(bsp_app_memory_stats(&stats)==ESP_OK&&heap_queries==12);
    bsp_app_memory_stats_t empty={0};CHECK(!memcmp(&stats,&empty,sizeof(stats)));
    /* A canvas-sized release immediately after sampling must not combine
     * the old free size with the later, larger contiguous free block. */
    heap_values[0][0]=1000;heap_values[0][1]=10;heap_values[0][2]=5;
    heap_values[1][0]=8192;heap_values[1][1]=20;heap_values[1][2]=10;
    heap_release_after_read=true;
    CHECK(bsp_app_memory_stats(&stats)==ESP_OK&&heap_queries==16);
    CHECK(heap_values[0][1]==900&&heap_values[1][1]==8092);
    CHECK(stats.internal_free==10&&stats.internal_largest==5);
    CHECK(stats.external_free==20&&stats.external_largest==10);
    CHECK(stats.internal_largest<=stats.internal_free&&stats.external_largest<=stats.external_free);
    CHECK(heap_info_calls[0]==4&&heap_info_calls[1]==4&&split_heap_queries==0);
    CHECK(reads==0&&writes==0&&registrations==0);
}
esp_err_t esp_flash_get_physical_size(esp_flash_t *c,uint32_t *s) {(void)c;*s=physical;return ESP_OK;}
esp_err_t esp_flash_get_size(esp_flash_t *c,uint32_t *s) {(void)c;*s=0x1000000;return ESP_OK;}
esp_partition_iterator_t esp_partition_find(esp_partition_type_t a,esp_partition_subtype_t b,const char *l) {
    (void)a;(void)b;(void)l;iterator.index=0;return &iterator;
}
const esp_partition_t *esp_partition_get(esp_partition_iterator_t it) {return &parts[it->index];}
esp_partition_iterator_t esp_partition_next(esp_partition_iterator_t it) {return ++it->index<count?it:NULL;}
void esp_partition_iterator_release(esp_partition_iterator_t it) {(void)it;}
const esp_partition_t *esp_partition_find_first(esp_partition_type_t type,esp_partition_subtype_t subtype,const char *label) {
    for(unsigned i=0;i<count;i++) if(parts[i].type==type&&parts[i].subtype==subtype&&!strcmp(parts[i].label,label)) return &parts[i];
    return NULL;
}
esp_err_t esp_partition_register_external(esp_flash_t *c,uint32_t off,uint32_t size,const char *name,esp_partition_type_t type,esp_partition_subtype_t subtype,const esp_partition_t **out) {
    (void)c;registrations++;if(count>=9) return ESP_FAIL;
    static char registered_label[17];
    esp_partition_t *p=&parts[count++];snprintf(registered_label,sizeof(registered_label),"%s",name);p->label=registered_label;
    p->type=type;p->subtype=subtype;p->address=off;p->size=size;p->erase_size=4096;
    p->flash_chip=&chip;*out=p;return ESP_OK;
}
esp_err_t esp_partition_read(const esp_partition_t *p,size_t off,void *out,size_t n) {
    reads++;last_partition=p;last_offset=(uint32_t)off;last_size=n;memset(out,0xff,n);return ESP_OK;
}
esp_err_t esp_partition_write(const esp_partition_t *p,size_t off,const void *out,size_t n) {
    (void)p;(void)off;(void)out;(void)n;writes++;return ESP_OK;
}
esp_err_t esp_partition_erase_range(const esp_partition_t *p,size_t off,size_t n) {
    (void)p;(void)off;(void)n;writes++;return ESP_OK;
}
int main(int argc,char **argv) {
    uint8_t bytes[4096];
    memory_stats_test();
    if(argc>1) {
        if(!strcmp(argv[1],"old-layout")) {count=6;parts[5].size=0x900000;}
        else if(!strcmp(argv[1],"previous-ota-layout")) {
            parts[3].size=0x300000;parts[4].address=0x310000;parts[4].size=0x300000;
            parts[5].address=0x610000;parts[6].address=0xb10000;parts[6].size=0x4e0000;
        }
        else if(!strcmp(argv[1],"missing-data")) count=7;
        else if(!strcmp(argv[1],"missing-app-partitions")) count=6;
        else if(!strcmp(argv[1],"overlap")) parts[6].address=0xc0f000;
        else if(!strcmp(argv[1],"wrong-package-size")) parts[6].size=0x3df000;
        else if(!strcmp(argv[1],"duplicate")) parts[7]=parts[6];
        else if(!strcmp(argv[1],"encrypted")) parts[6].encrypted=true;
        else if(!strcmp(argv[1],"readonly")) parts[6].readonly=true;
        else if(!strcmp(argv[1],"wrong-chip")) parts[6].flash_chip=NULL;
        else if(!strcmp(argv[1],"wrong-sector")) parts[6].erase_size=8192;
        else return 2;
        CHECK(bsp_app_storage_init()==ESP_ERR_INVALID_STATE);
        CHECK(registrations==0&&reads==0&&writes==0);
        CHECK(bsp_app_storage_program(0,bytes,1)==ESP_ERR_INVALID_ARG);
        CHECK(bsp_app_storage_erase(0,4096)==ESP_ERR_INVALID_ARG);
        CHECK(bsp_app_data_partition_label()==NULL);
        return failures?1:0;
    }
    CHECK(bsp_app_data_read(0,bytes,1)==ESP_ERR_INVALID_ARG);
    physical=0x800000;CHECK(bsp_app_storage_init()==ESP_ERR_NOT_SUPPORTED);
    physical=0x1000000;parts[5].size--;CHECK(bsp_app_storage_init()==ESP_ERR_INVALID_STATE);
    parts[5].size++;CHECK(bsp_app_storage_init()==ESP_OK);
    if(failures) return 1;
    CHECK(count==9&&writes==0);
    CHECK(bsp_app_data_read(0,bytes,sizeof(bytes))==ESP_OK);
    CHECK(last_partition->address==0xff0000&&last_partition->size==0x10000);
    CHECK(last_offset==0&&last_size==4096);
    CHECK(bsp_app_data_read(65535,bytes,1)==ESP_OK&&last_offset==65535&&last_size==1);
    unsigned before=reads;
    CHECK(bsp_app_data_read(65535,bytes,2)==ESP_ERR_INVALID_ARG);
    CHECK(bsp_app_data_read(65536,bytes,1)==ESP_ERR_INVALID_ARG);
    CHECK(bsp_app_data_read(UINT32_MAX,bytes,1)==ESP_ERR_INVALID_ARG);
    CHECK(bsp_app_data_read(0,bytes,SIZE_MAX)==ESP_ERR_INVALID_ARG);
    CHECK(bsp_app_data_read(0,bytes,4097)==ESP_ERR_INVALID_ARG);
    CHECK(bsp_app_data_read(0,bytes,0)==ESP_ERR_INVALID_ARG);
    CHECK(bsp_app_data_read(0,NULL,1)==ESP_ERR_INVALID_ARG);
    CHECK(reads==before&&writes==0);
    CHECK(bsp_app_storage_read(0,bytes,1)==ESP_OK&&last_partition->address==0xc10000);
    CHECK(bsp_app_data_read(0,bytes,1)==ESP_OK&&last_partition->address==0xff0000&&writes==0);
    CHECK(bsp_app_storage_read(0x3dffff,bytes,1)==ESP_OK&&last_offset==0x3dffff);
    before=reads;
    CHECK(bsp_app_storage_read(0x3dffff,bytes,2)==ESP_ERR_INVALID_ARG);
    CHECK(bsp_app_storage_read(0x3e0000,bytes,1)==ESP_ERR_INVALID_ARG);
    CHECK(bsp_app_storage_read(UINT32_MAX,bytes,1)==ESP_ERR_INVALID_ARG);
    CHECK(bsp_app_storage_read(0,bytes,SIZE_MAX)==ESP_ERR_INVALID_ARG);
    CHECK(bsp_app_storage_read(0,bytes,4097)==ESP_ERR_INVALID_ARG);
    CHECK(bsp_app_storage_read(0,bytes,0)==ESP_ERR_INVALID_ARG);
    CHECK(bsp_app_storage_read(0,NULL,1)==ESP_ERR_INVALID_ARG);
    CHECK(reads==before&&writes==0);
    CHECK(bsp_app_storage_program(0x3df000,bytes,4096)==ESP_OK);
    CHECK(bsp_app_storage_erase(0x3df000,4096)==ESP_OK);
    CHECK(writes==2);
    CHECK(bsp_app_storage_program(0x3dffff,bytes,2)==ESP_ERR_INVALID_ARG);
    CHECK(bsp_app_storage_erase(0x3e0000,4096)==ESP_ERR_INVALID_ARG);
    CHECK(bsp_app_storage_erase(1,4096)==ESP_ERR_INVALID_ARG);
    CHECK(bsp_app_storage_erase(0,4095)==ESP_ERR_INVALID_ARG);
    CHECK(writes==2&&registrations==0);
    printf("bsp storage: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
