#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <inttypes.h>
#include <stdbool.h>
#include <threads.h>
#include <stdatomic.h>
#include "svc_ota_transport.h"
#include "svc_ota_wire.h"
#define __attribute__(a)
#include "ble_ota.h"

#define CHECK(e) do { if (!(e)) {fprintf(stderr,"FAIL %d: %s\n",__LINE__,#e); exit(1);} } while (0)
#define ESP_ERR_INVALID_SIZE 0x104
#define ESP_ERR_INVALID_CRC 0x109
#define ESP_ERR_TIMEOUT 0x107
#define ESP_OTA_IMG_PENDING_VERIFY 1
#define OTA_WITH_SEQUENTIAL_WRITES ((size_t)-1)
#define portMAX_DELAY UINT32_MAX
#define pdMS_TO_TICKS(n) (n)
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
typedef unsigned esp_ota_handle_t;
typedef int esp_ota_img_states_t;
typedef struct {const char *label;uint32_t address,size;} esp_partition_t;
typedef mtx_t *SemaphoreHandle_t;
static _Thread_local unsigned snapshot_depth;
static SemaphoreHandle_t snapshot_lock;
static SemaphoreHandle_t xSemaphoreCreateMutex(void) {mtx_t *m=malloc(sizeof(*m)); CHECK(m && mtx_init(m,mtx_plain)==thrd_success);return m;}
static int xSemaphoreTake(SemaphoreHandle_t m,unsigned ticks) {(void)ticks; mtx_lock(m);if(m==snapshot_lock)snapshot_depth++;return 1;}
static void xSemaphoreGive(SemaphoreHandle_t m) {if(m==snapshot_lock)snapshot_depth--;mtx_unlock(m);}
static const esp_partition_t running={"ota_0",0x10000,0x380000}, target={"ota_1",0x390000,0x380000};
static int begin_count,write_count,end_count,boot_count,abort_count;
static esp_err_t begin_error,write_error,end_error,boot_error,stop_error;
static bool ble_enabled,ble_connected;
static svc_transfer_channel_t preference;
static uint8_t written[128];static unsigned written_length;
static atomic_bool hold_write,write_entered,release_write;
static const esp_partition_t *esp_ota_get_running_partition(void) {return &running;}
static const esp_partition_t *esp_ota_get_next_update_partition(const esp_partition_t *p) {(void)p;return &target;}
static esp_err_t esp_ota_get_state_partition(const esp_partition_t *p,esp_ota_img_states_t *s) {(void)p;*s=0;return ESP_OK;}
static esp_err_t esp_ota_mark_app_valid_cancel_rollback(void) {return ESP_OK;}
static esp_err_t esp_ota_begin(const esp_partition_t *p,size_t size,esp_ota_handle_t *h) {CHECK(!snapshot_depth && p==&target && (size<=target.size||size==OTA_WITH_SEQUENTIAL_WRITES));begin_count++;*h=begin_error?0:1;written_length=0;return begin_error;}
static esp_err_t esp_ota_write(esp_ota_handle_t h,const void *d,size_t n) {
 CHECK(!snapshot_depth && h==1);write_count++;
 if(atomic_load(&hold_write)){atomic_store(&write_entered,true);while(!atomic_load(&release_write))thrd_yield();}
 if(write_error)return write_error;CHECK(written_length+n<=sizeof(written));memcpy(written+written_length,d,n);written_length+=(unsigned)n;return ESP_OK;
}
static esp_err_t esp_ota_abort(esp_ota_handle_t h) {CHECK(!snapshot_depth && h==1);abort_count++;return ESP_OK;}
static esp_err_t esp_ota_end(esp_ota_handle_t h) {CHECK(!snapshot_depth && h==1);end_count++;return end_error;}
static esp_err_t esp_ota_set_boot_partition(const esp_partition_t *p) {CHECK(!snapshot_depth&&p==&target&&end_count>0&&!end_error);boot_count++;return boot_error;}
static atomic_llong test_clock=1000;
static int64_t esp_timer_get_time(void) {return atomic_fetch_add(&test_clock,1);}
static uint32_t esp_random(void) {static uint32_t n=100;return ++n;}
static uint32_t esp_crc32_le(uint32_t crc,const uint8_t *data,uint32_t len) {crc=~crc;while(len--){crc^=*data++;for(int k=0;k<8;k++)crc=(crc>>1)^((crc&1)?0xedb88320U:0);}return ~crc;}
static void vTaskDelay(unsigned ticks) {(void)ticks;}
static void esp_restart(void) {}
static void svc_apps_stop(unsigned timeout) {(void)timeout;}
static bool svc_apps_owns_ble(void) {return false;}
static esp_err_t svc_apps_management_close(void) {return ESP_OK;}
static svc_transfer_channel_t svc_settings_transfer_get(void) {return preference;}
static const ble_ota_sink_t dummy_sink={0};
static const ble_ota_sink_t *svc_assets_sink(void) {return &dummy_sink;}
esp_err_t ble_ota_start(const ble_ota_sink_t *const *sinks) {CHECK(sinks[0]);ble_enabled=true;return ESP_OK;}
esp_err_t ble_ota_stop(void) {if(!stop_error)ble_enabled=false;return stop_error;}
bool ble_ota_is_enabled(void) {return ble_enabled;}
bool ble_ota_is_connected(void) {return ble_connected;}
void ble_ota_security_status_get(ble_ota_security_status_t *out) {memset(out,0,sizeof(*out));out->bonded=true;}
esp_err_t ble_ota_pairing_open(uint32_t ms) {(void)ms;return ESP_OK;}
esp_err_t svc_ota_usb_start(void) {return ESP_OK;}
esp_err_t svc_ota_usb_stop(void) {return stop_error;}
#include "ota_under_test.h"
#define esp_rom_crc32_le esp_crc32_le
static bool info_overflow;
size_t svc_device_info_json(char *data,size_t capacity) {
    const char *json="{\"schema\":1,\"firmware\":\"0.1.0\"}";
    size_t size=strlen(json);
    if(info_overflow || capacity<=size) return 0;
    memcpy(data,json,size+1);return size;
}
#include "ota_wire_under_test.h"

static uint32_t open_session(svc_transfer_channel_t channel,unsigned total) {uint32_t id=0;preference=channel;CHECK(svc_ota_enable()==ESP_OK);CHECK(svc_ota_session_begin(channel,total,&id)==ESP_OK&&id);return id;}
static uint32_t thread_session;
static int writer(void *unused) {(void)unused;CHECK(svc_ota_session_write(SVC_TRANSFER_USB,thread_session,0,"abcd",4)==ESP_OK);return 0;}
static atomic_bool closer_started,closer_done;
static int closer(void *unused) {(void)unused;atomic_store(&closer_started,true);CHECK(svc_ota_disable()==ESP_OK);atomic_store(&closer_done,true);return 0;}
int main(void) {
 CHECK(svc_ota_mark_valid()==ESP_OK);snapshot_lock=s_lock;
 uint32_t id=open_session(SVC_TRANSFER_USB,8),other=0;
 svc_ota_status_t status;
 CHECK(svc_ota_session_fail(SVC_TRANSFER_BLE,id,ESP_ERR_TIMEOUT)==ESP_ERR_INVALID_STATE);
 CHECK(svc_ota_session_fail(SVC_TRANSFER_USB,id+1,ESP_ERR_TIMEOUT)==ESP_ERR_INVALID_STATE);
 CHECK(svc_ota_session_fail(SVC_TRANSFER_USB,id,ESP_OK)==ESP_ERR_INVALID_ARG);
 CHECK(svc_ota_status_get(&status)==ESP_OK&&status.state==SVC_OTA_STATE_RECEIVING&&status.err==ESP_OK&&s_handle);
 CHECK(svc_ota_session_begin(SVC_TRANSFER_BLE,8,&other)==ESP_ERR_INVALID_STATE);
 CHECK(!svc_transfer_channel_valid((svc_transfer_channel_t)1));
 preference=(svc_transfer_channel_t)1;CHECK(svc_ota_enable()==ESP_ERR_INVALID_ARG);preference=SVC_TRANSFER_USB;
 CHECK(svc_ota_session_begin(SVC_TRANSFER_USB,8,&other)==ESP_ERR_INVALID_STATE);
 CHECK(svc_ota_session_write(SVC_TRANSFER_USB,id+1,0,"abcd",4)==ESP_ERR_INVALID_STATE);
 CHECK(svc_ota_session_abort(SVC_TRANSFER_BLE,id)==ESP_ERR_INVALID_STATE);
 CHECK(svc_ota_session_write(SVC_TRANSFER_USB,id,4,"abcd",4)!=ESP_OK);
 CHECK(svc_ota_session_write(SVC_TRANSFER_USB,id,0,"abcd",4)==ESP_OK);
 int count=write_count;
 CHECK(svc_ota_session_write(SVC_TRANSFER_USB,id,0,"abcd",4)==ESP_OK&&write_count==count);
 CHECK(svc_ota_session_write(SVC_TRANSFER_USB,id,0,"abce",4)!=ESP_OK);
 CHECK(svc_ota_session_finish(SVC_TRANSFER_USB,id)!=ESP_OK&&boot_count==0&&end_count==0);
 CHECK(svc_ota_session_write(SVC_TRANSFER_USB,id,4,"efghi",5)!=ESP_OK);
 CHECK(svc_ota_session_write(SVC_TRANSFER_USB,id,4,"efgh",4)==ESP_OK);
 end_error=ESP_FAIL;
 CHECK(svc_ota_session_finish(SVC_TRANSFER_USB,id)==ESP_FAIL&&boot_count==0);
 CHECK(svc_ota_session_fail(SVC_TRANSFER_USB,id,ESP_ERR_TIMEOUT)==ESP_OK);
 CHECK(svc_ota_status_get(&status)==ESP_OK&&status.state==SVC_OTA_STATE_FAILED&&status.err==ESP_FAIL);
 CHECK(svc_ota_session_write(SVC_TRANSFER_USB,id,8,"a",1)!=ESP_OK);
 CHECK(svc_ota_disable()==ESP_OK);end_error=0;
 id=open_session(SVC_TRANSFER_BLE,4);
 CHECK(svc_ota_session_write(SVC_TRANSFER_BLE,id,0,"good",4)==ESP_OK);
 CHECK(svc_ota_session_finish(SVC_TRANSFER_BLE,id)==ESP_OK&&boot_count==1);
 CHECK(svc_ota_session_fail(SVC_TRANSFER_BLE,id,ESP_ERR_TIMEOUT)==ESP_ERR_INVALID_STATE);
 CHECK(svc_ota_session_finish(SVC_TRANSFER_BLE,id)==ESP_OK&&boot_count==1);
 CHECK(svc_ota_disable()==ESP_OK);
 CHECK(svc_ota_status_get(&status)==ESP_OK&&status.state==SVC_OTA_STATE_SUCCESS);
 preference=SVC_TRANSFER_USB;CHECK(svc_ota_enable()==ESP_OK);
 CHECK(svc_ota_session_begin(SVC_TRANSFER_USB,target.size+1,&other)!=ESP_OK);
 CHECK(svc_ota_session_begin(SVC_TRANSFER_USB,0,&other)!=ESP_OK);
 CHECK(svc_ota_session_begin(SVC_TRANSFER_USB,4,&other)==ESP_OK&&other!=id);
 CHECK(svc_ota_session_abort(SVC_TRANSFER_USB,id)==ESP_ERR_INVALID_STATE);
 CHECK(svc_ota_session_abort(SVC_TRANSFER_USB,other)==ESP_OK);
 CHECK(svc_ota_session_fail(SVC_TRANSFER_USB,other,ESP_ERR_TIMEOUT)==ESP_ERR_INVALID_STATE);
 CHECK(svc_ota_disable()==ESP_OK);
 thread_session=open_session(SVC_TRANSFER_USB,4);
 atomic_store(&hold_write,true);thrd_t wt,ct;CHECK(thrd_create(&wt,writer,NULL)==thrd_success);
 while(!atomic_load(&write_entered))thrd_yield();
 CHECK(svc_ota_status_get(&status)==ESP_OK&&status.state==SVC_OTA_STATE_RECEIVING);
 CHECK(thrd_create(&ct,closer,NULL)==thrd_success);
 while(!atomic_load(&closer_started))thrd_yield();
 CHECK(!atomic_load(&closer_done));atomic_store(&release_write,true);
 thrd_join(wt,NULL);thrd_join(ct,NULL);
 CHECK(svc_ota_session_finish(SVC_TRANSFER_USB,thread_session)==ESP_ERR_INVALID_STATE);
 CHECK(abort_count>=2);
 atomic_store(&hold_write,false);
 preference=SVC_TRANSFER_USB;CHECK(svc_ota_enable()==ESP_OK);
 svc_ota_wire_t wire={.channel=SVC_TRANSFER_USB};
 uint8_t start[9]={0},ack[16],block[16]={0},token[4];
 svc_ota_wire_put(start+1,8);svc_ota_wire_put(start+5,777);
 svc_ota_wire_request(&wire,OTA_START,start,sizeof(start),ack);
 CHECK(svc_ota_wire_u32(ack)==ESP_OK);
 svc_ota_wire_put(block,wire.session);memcpy(block+12,"half",4);
 svc_ota_wire_put(block+8,esp_crc32_le(0,block+12,4));
 svc_ota_wire_request(&wire,OTA_DATA,block,sizeof(block),ack);
 CHECK(svc_ota_wire_u32(ack)==ESP_OK);
 svc_ota_wire_put(token,wire.session);
 svc_ota_wire_request(&wire,OTA_FINISH,token,sizeof(token),ack);
 CHECK(svc_ota_wire_u32(ack)==ESP_ERR_INVALID_SIZE && !s_handle);
 CHECK(svc_ota_status_get(&status)==ESP_OK && status.state==SVC_OTA_STATE_FAILED &&
       status.err==ESP_ERR_INVALID_SIZE && status.received==4 && status.total==8);
 svc_ota_wire_request(&wire,OTA_CANCEL,token,sizeof(token),ack);
 svc_ota_wire_put(start+5,778);
 svc_ota_wire_request(&wire,OTA_START,start,sizeof(start),ack);
 CHECK(svc_ota_wire_u32(ack)==ESP_OK && s_handle);
 CHECK(svc_ota_status_get(&status)==ESP_OK && status.state==SVC_OTA_STATE_RECEIVING && status.err==ESP_OK);
 atomic_fetch_add(&test_clock,45000001);
 svc_ota_wire_expire(&wire);
 CHECK(!s_handle && svc_ota_status_get(&status)==ESP_OK &&
       status.state==SVC_OTA_STATE_FAILED && status.err==ESP_ERR_TIMEOUT && status.total==8);
 uint32_t expired_session=wire.session;
 svc_ota_wire_put(start+5,779);
 svc_ota_wire_request(&wire,OTA_START,start,sizeof(start),ack);
 CHECK(svc_ota_wire_u32(ack)==ESP_OK && s_handle);
 CHECK(svc_ota_session_fail(SVC_TRANSFER_USB,expired_session,ESP_ERR_TIMEOUT)==ESP_ERR_INVALID_STATE);
 svc_ota_wire_put(token,wire.session);
 svc_ota_wire_request(&wire,OTA_CANCEL,token,sizeof(token),ack);
 CHECK(svc_ota_status_get(&status)==ESP_OK && status.state==SVC_OTA_STATE_WAITING && status.err==ESP_OK);
 CHECK(svc_ota_disable()==ESP_OK);
 puts("PASS OTA session ownership, bounds, replay, signature ordering and write/cancel concurrency");return 0;
}
