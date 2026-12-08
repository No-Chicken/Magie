/* Compile the production service with only platform/build metadata mocks. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "svc_device_info.h"
#include "tinyrt_package.h"
#include "esp_app_desc.h"
#include "pthread.h"
#define CHECK(x) do {checks++;if(!(x)){fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);exit(1);}} while(0)
static unsigned checks,descriptor_reads,idf_reads,once_initializations;
char test_tinyrt_version[256]="0.1.0";
char test_sdk_version[32]="0.0.1",test_lvgl_version[32]="9.5.0";
static char idf_version[32]="v6.1-descriptor";
static esp_app_desc_t descriptor={.version="7.8.9-running",.app_elf_sha256={0,0x11,0x22,0xab,0xcd,0xef,0x80,0x99,0xff}};
const esp_app_desc_t *esp_app_get_description(void) {descriptor_reads++;return &descriptor;}
const char *esp_get_idf_version(void) {idf_reads++;return idf_version;}
int pthread_once(pthread_once_t *once,void (*initialize)(void)) {
    if(!*once){*once=1;once_initializations++;initialize();}return 0;
}
int main(void) {
    const svc_device_info_t *info=svc_device_info_get();
    CHECK(!strcmp(info->firmware_version,"7.8.9-running"));
    CHECK(!strcmp(info->tinyrt_version,"0.1.0"));CHECK(!strcmp(info->sdk_version,"0.0.1"));
    CHECK(!strcmp(info->esp_idf_version,"v6.1-descriptor"));CHECK(!strcmp(info->lvgl_version,"9.5.0"));
    CHECK(!strcmp(info->firmware_build,"001122abcdef8099"));
    CHECK(svc_device_info_get()==info && descriptor_reads==1 && idf_reads==1 && once_initializations==1);
    char expected[256];snprintf(expected,sizeof(expected),"{\"schema\":1,\"abi\":1,\"api_level\":%u,\"firmware\":\"7.8.9-running\",\"tinyrt\":\"0.1.0\",\"sdk\":\"0.0.1\",\"esp_idf\":\"v6.1-descriptor\",\"lvgl\":\"9.5.0\",\"build\":\"001122abcdef8099\",\"transports\":[\"ble\",\"usb\"],\"perm\":1}",(unsigned)TINYRT_HOST_API_LEVEL);
    char output[512];memset(output,0x7f,sizeof(output));
    size_t n=svc_device_info_json(output,255);
    CHECK(n==strlen(expected) && !strcmp(output,expected));CHECK(n<=254);
    CHECK(svc_device_info_json(NULL,sizeof(output))==0);
    output[0]='X';CHECK(svc_device_info_json(output,0)==0 && output[0]=='X');
    output[0]='X';CHECK(svc_device_info_json(output,1)==0 && output[0]==0);
    CHECK(svc_device_info_json(output,n)==0 && output[0]==0);
    CHECK(svc_device_info_json(output,n+1)==n && !strcmp(output,expected));
    /* The BLE envelope leaves 254 bytes after the u16 management result. */
    size_t padding=254-n+strlen(test_tinyrt_version);
    memset(test_tinyrt_version,'v',padding);test_tinyrt_version[padding]=0;
    CHECK(svc_device_info_json(output,255)==254 && output[254]==0);
    CHECK(svc_device_info_json(output,254)==0 && output[0]==0);
    test_tinyrt_version[padding]='v';test_tinyrt_version[padding+1]=0;
    CHECK(svc_device_info_json(output,sizeof(output))==0 && output[0]==0);
    strcpy(test_tinyrt_version,"0.1.0");
    char *values[]={descriptor.version,test_tinyrt_version,test_sdk_version,idf_version,test_lvgl_version};
    unsigned char unsafe[]={ '"','\\',0x1f,0x7f,0x80 };
    for(unsigned i=0;i<sizeof(values)/sizeof(values[0]);i++) {
        char original=values[i][0];
        for(unsigned j=0;j<sizeof(unsafe);j++) {
            values[i][0]=(char)unsafe[j];output[0]='X';
            CHECK(svc_device_info_json(output,sizeof(output))==0 && output[0]==0);
        }
        values[i][0]=original;
    }
    CHECK(svc_device_info_json(output,sizeof(output))==n && !strcmp(output,expected));
    CHECK(descriptor_reads==1 && idf_reads==1 && once_initializations==1);
    printf("PASS device versions descriptor, JSON, BLE length and unsafe characters (%u checks)\n",checks);
    return 0;
}
