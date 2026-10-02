#pragma once
/* 桌面专用 RGB565 示例封面；不读取包、不执行 Wasm、不使用真实 BLE。 */
#include "svc_apps.h"
#include <stdlib.h>
#include <string.h>
struct svc_apps_cover { uint16_t edge; uint8_t *pixels; };
static uint16_t sim_rgb565(uint32_t rgb) {return (uint16_t)(((rgb>>19)&31)<<11|((rgb>>10)&63)<<5|((rgb>>3)&31));}
svc_apps_cover_t *svc_apps_cover_request(const tinyrt_package_id_t *id,uint16_t edge)
{
    if(!id || (edge!=150 && edge!=210))return NULL;
    svc_apps_cover_t *cover=calloc(1,sizeof(*cover));if(!cover)return NULL;
    cover->edge=edge;cover->pixels=malloc((size_t)edge*edge*2);
    if(!cover->pixels){free(cover);return NULL;}
    bool clock=strstr(id->app_id,"pomodoro")!=NULL;
    bool count=strstr(id->app_id,"counter")!=NULL;
    for(unsigned y=0;y<edge;y++)for(unsigned x=0;x<edge;x++) {
        int px=(int)(x*210/edge),py=(int)(y*210/edge);
        uint32_t rgb=clock ? 0x253d43 : count ? 0x313454 : 0x68a8e8;
        if(clock) {
            int dx=px-105,dy=py-105,r2=dx*dx+dy*dy;
            if(r2<70*70)rgb=0xf1dfbb;
            if(r2<59*59)rgb=0x325a60;
            if((px>=102&&px<=108&&py>=59&&py<=109)||(py>=102&&py<=108&&px>=102&&px<=146))rgb=0xf1dfbb;
            if(py>=173&&py<181&&px>=69&&px<141)rgb=0xeda55e;
        } else if(count) {
            if(px>32&&px<178&&py>46&&py<164)rgb=0x202338;
            if(py>90&&py<119&&((px>57&&px<78)||(px>95&&px<116)||(px>133&&px<154)))rgb=0xf1c56d;
            if(py>174&&py<183&&px>81&&px<129)rgb=0x8396de;
        } else {
            /* NES 风格平台场景：天空、云、山丘、砖块与像素角色。 */
            if((py>=35&&py<53&&px>24&&px<92)||(py>=49&&py<62&&px>17&&px<102))rgb=0xfff4db;
            if(py>150)rgb=0x358956;
            if(py>172)rgb=(px%26<2||py%18<2)?0x754030:0xc37b48;
            if(py>=102&&py<126&&px>=127&&px<177)rgb=(px%25<2||py%24<2)?0x8a4729:0xe6a54c;
            if(px>=55&&px<77&&py>=136&&py<173)rgb=py<146?0xd64936:py<160?0xdda057:0x334d91;
        }
        uint16_t pixel=sim_rgb565(rgb);unsigned pos=(y*edge+x)*2;
        cover->pixels[pos]=(uint8_t)pixel;cover->pixels[pos+1]=(uint8_t)(pixel>>8);
    }
    return cover;
}
esp_err_t svc_apps_cover_status_get(const svc_apps_cover_t *cover,svc_apps_cover_status_t *out)
{
    if(!cover||!out)return ESP_ERR_INVALID_ARG;
    *out=(svc_apps_cover_status_t){.result=TINYRT_OK,.pixels=cover->pixels,.bytes=(uint32_t)cover->edge*cover->edge*2,.width=cover->edge,.height=cover->edge};return ESP_OK;
}
void svc_apps_cover_release(svc_apps_cover_t *cover){if(cover){free(cover->pixels);free(cover);}}
esp_err_t svc_apps_management_open(void){return ESP_OK;}
esp_err_t svc_apps_management_close(void){return ESP_OK;}
static svc_apps_mobile_request_t sim_mobile_request;
static unsigned sim_mobile_responses;
static uint32_t sim_mobile_responded_token;
static bool sim_mobile_responded_allow;
void simulator_apps_mobile_set(svc_apps_mobile_request_t value){sim_mobile_request=value;}
unsigned simulator_apps_mobile_responses(void){return sim_mobile_responses;}
uint32_t simulator_apps_mobile_responded_token(void){return sim_mobile_responded_token;}
bool simulator_apps_mobile_responded_allow(void){return sim_mobile_responded_allow;}
esp_err_t svc_apps_mobile_request_get(svc_apps_mobile_request_t *out){if(!out)return ESP_ERR_INVALID_ARG;*out=sim_mobile_request;return ESP_OK;}
esp_err_t svc_apps_mobile_respond(uint32_t token,bool allow)
{
    if(!token||sim_mobile_request.token!=token||sim_mobile_request.state!=SVC_APPS_MOBILE_WAITING)return ESP_ERR_INVALID_STATE;
    sim_mobile_responses++;sim_mobile_responded_token=token;sim_mobile_responded_allow=allow;
    sim_mobile_request.state=allow?SVC_APPS_MOBILE_PROCESSING:SVC_APPS_MOBILE_CANCELLED;
    return ESP_OK;
}
