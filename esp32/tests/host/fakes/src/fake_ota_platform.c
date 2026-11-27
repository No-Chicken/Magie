#include "fake_ota.h"
#include "esp_ota_ops.h"
#include "svc_apps.h"
#include "svc_apps_receiver.h"
#include "svc_transfer_internal.h"
#include "svc_assets_internal.h"
#include "esp_system.h"
#include "esp_crc.h"
#include "esp_random.h"
#include "freertos/task.h"
const esp_partition_t running={.label="ota_0",.address=0x10000,.size=0x380000}, target={.label="ota_1",.address=0x390000,.size=0x380000};
unsigned fake_ota_handle;
int begin_count,write_count,end_count,boot_count,abort_count;
esp_err_t begin_error,write_error,end_error,boot_error,stop_error;
bool ble_enabled,ble_connected;
uint8_t written[128];unsigned written_length;
atomic_bool hold_write,write_entered,release_write;
const esp_partition_t *esp_ota_get_running_partition(void) {return &running;}
const esp_partition_t *esp_ota_get_next_update_partition(const esp_partition_t *p) {(void)p;return &target;}
esp_err_t esp_ota_get_state_partition(const esp_partition_t *p,esp_ota_img_states_t *s) {(void)p;*s=0;return ESP_OK;}
esp_err_t esp_ota_mark_app_valid_cancel_rollback(void) {return ESP_OK;}
esp_err_t esp_ota_begin(const esp_partition_t *p,size_t size,esp_ota_handle_t *h) {CHECK(!snapshot_depth && p==&target && (size<=target.size||size==OTA_WITH_SEQUENTIAL_WRITES));begin_count++;*h=begin_error?0:1;fake_ota_handle=*h;written_length=0;return begin_error;}
esp_err_t esp_ota_write(esp_ota_handle_t h,const void *d,size_t n) {
 CHECK(!snapshot_depth && h==1);write_count++;
 if(atomic_load(&hold_write)){atomic_store(&write_entered,true);while(!atomic_load(&release_write))thrd_yield();}
 if(write_error)return write_error;CHECK(written_length+n<=sizeof(written));memcpy(written+written_length,d,n);written_length+=(unsigned)n;return ESP_OK;
}
esp_err_t esp_ota_abort(esp_ota_handle_t h) {CHECK(!snapshot_depth && h==1);abort_count++;fake_ota_handle=0;return ESP_OK;}
esp_err_t esp_ota_end(esp_ota_handle_t h) {CHECK(!snapshot_depth && h==1);end_count++;fake_ota_handle=0;return end_error;}
esp_err_t esp_ota_set_boot_partition(const esp_partition_t *p) {CHECK(!snapshot_depth&&p==&target&&end_count>0&&!end_error);boot_count++;return boot_error;}
atomic_llong test_clock=1000;

#ifndef FAKE_OTA_EXTERNAL_RANDOM
uint32_t esp_random(void) {static uint32_t n=100;return ++n;}
#endif
uint32_t esp_crc32_le(uint32_t crc,const uint8_t *data,uint32_t len) {crc=~crc;while(len--){crc^=*data++;for(int k=0;k<8;k++)crc=(crc>>1)^((crc&1)?0xedb88320U:0);}return ~crc;}
#ifndef FAKE_OTA_EXTERNAL_TASK
void vTaskDelay(unsigned ticks) {(void)ticks;}
#endif
void esp_restart(void) {}
void svc_apps_stop(unsigned timeout) {(void)timeout;}
#ifndef FAKE_OTA_EXTERNAL_OWNERSHIP
bool test_apps_owned;
bool svc_apps_owns_ble(void) {return test_apps_owned;}
#endif
esp_err_t svc_apps_management_close(void) {return ESP_OK;}
static const ble_ota_sink_t dummy_sink={0};
const ble_ota_sink_t *svc_assets_sink(void) {return &dummy_sink;}

#ifndef FAKE_OTA_EXTERNAL_CRC
uint32_t esp_rom_crc32_le(uint32_t c,const uint8_t *p,uint32_t n){return esp_crc32_le(c,p,n);}
#endif

#ifndef FAKE_BLE_STOP_SCENE
void ble_ota_pause_advertising(bool paused) {(void)paused;}
#endif
bool test_management_ok;
unsigned test_prepare_aborts;
static uint32_t management_epoch(void) {return test_prepare_aborts;}
static void invalidate(void) {test_prepare_aborts++;}
static bool mutates(uint8_t op) {return op==0x20 || op==0x13;}
static uint16_t request(uint32_t epoch,uint8_t op,const uint8_t *data,uint16_t length,uint8_t *reply,uint16_t *size,bool *reserve) {
 (void)epoch;(void)data;(void)length;(void)reply;*size=0;*reserve=mutates(op) && svc_apps_owns_ble();
 return test_management_ok?TINYRT_OK:TINYRT_BUSY;
}
void fake_register_management(void) {
 static const svc_transfer_management_ops_t ops={management_epoch,invalidate,mutates,request};
 svc_transfer_register_management(&ops);
}
