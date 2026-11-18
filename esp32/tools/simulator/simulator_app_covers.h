#pragma once
/* 展示应用的真实封面及通用测试封面；不执行 Wasm、不使用真实 BLE。 */
#include "svc_apps.h"
#include "simulator_fixtures.h"
/* 仿真器展示 Puff；主机测试沿用 Flappy 的应用标识。 */
#ifndef SIMULATOR_COVER_APP_ID
#define SIMULATOR_COVER_APP_ID "demo.sky-hop"
#endif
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
    if (!strcmp(id->app_id,SIMULATOR_COVER_APP_ID)) {
        const uint16_t *pixels=edge==210?simulator_app_cover_210:simulator_app_cover_150;
        memcpy(cover->pixels,pixels,(size_t)edge*edge*2);
    } else {
        /* 多应用回归的人工数据，不代表已安装或仍在开发的示例。 */
        uint32_t hash=2166136261u;
        for(const char *p=id->app_id;*p;p++)hash=(hash^(uint8_t)*p)*16777619u;
        for(unsigned y=0;y<edge;y++)for(unsigned x=0;x<edge;x++) {
            uint32_t rgb=(hash&0x7f7f7f)|0x202020;
            if(x>edge/4 && x<edge*3/4 && y>edge/4 && y<edge*3/4)rgb=0xd0d5dc;
            uint16_t pixel=sim_rgb565(rgb);unsigned pos=(y*edge+x)*2;
            cover->pixels[pos]=(uint8_t)pixel;cover->pixels[pos+1]=(uint8_t)(pixel>>8);
        }
    }
    return cover;
}
esp_err_t svc_apps_cover_status_get(const svc_apps_cover_t *cover,svc_apps_cover_status_t *out)
{
    if(!cover||!out)return ESP_ERR_INVALID_ARG;
    *out=(svc_apps_cover_status_t){.result=TINYRT_OK,.pixels=cover->pixels,.bytes=(uint32_t)cover->edge*cover->edge*2,.width=cover->edge,.height=cover->edge};return ESP_OK;
}
void svc_apps_cover_release(svc_apps_cover_t *cover){if(cover){free(cover->pixels);free(cover);}}
static lv_obj_t *sim_management_parent;
static unsigned sim_management_children,sim_management_opens,sim_management_closes;
static esp_err_t sim_management_result=ESP_OK;
static bool sim_management_owned;
void simulator_management_watch(lv_obj_t *parent,esp_err_t result){sim_management_parent=parent;sim_management_result=result;}
unsigned simulator_management_children(void){return sim_management_children;}
unsigned simulator_management_opens(void){return sim_management_opens;}
unsigned simulator_management_closes(void){return sim_management_closes;}
bool simulator_management_owned(void){return sim_management_owned;}
esp_err_t svc_apps_management_open(void){sim_management_opens++;sim_management_children=sim_management_parent?lv_obj_get_child_count(sim_management_parent):0;sim_management_owned=sim_management_result==ESP_OK;return sim_management_result;}
esp_err_t svc_apps_management_close(void){sim_management_closes++;sim_management_owned=false;return ESP_OK;}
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
