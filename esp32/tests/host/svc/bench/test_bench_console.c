#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include "svc_apps.h"
#include "svc_accessory.h"
#include "app_frame.h"
#include "svc_apps_test_input.h"
static unsigned checks;
#define CHECK(x) do { checks++; if(!(x)) { fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);exit(1); } } while(0)
#include "svc_apps_test_internal.h"
#include "svc_ota.h"
#include "svc_ota_transport.h"
#include "svc_settings.h"
#include "bsp_display.h"
#include "app_bridge.h"
#include "driver/usb_serial_jtag.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
static unsigned held_locks;
void fake_port_critical_enter(void *p) {(void)p;held_locks++;}
void fake_port_critical_exit(void *p) {(void)p;held_locks--;}
static int64_t now_us;
static char captured_text[32768];
static size_t sent_len,largest_write;
static unsigned writes,zero_writes,short_writes,driver_capacity=256,touches;
static bool always_zero;
static tinyrt_frame_t fixture_frame;
static svc_apps_snapshot_t fixture_snapshot;
static uint32_t configured_tx;
int64_t esp_timer_get_time(void) { return now_us; }
void vTaskDelay(unsigned ticks) { CHECK(!held_locks && ticks>0);now_us+=(int64_t)ticks*1000; }
void vTaskDelete(void *p) { (void)p; }
int xTaskCreate(void (*fn)(void *),const char *name,unsigned stack,void *arg,unsigned priority,void *out)
{ (void)fn;(void)name;(void)stack;(void)arg;(void)priority;(void)out;return 1; }
size_t esp_get_free_heap_size(void) { return UINT32_MAX; }
static unsigned launches;
static unsigned removals;
esp_err_t svc_apps_uninstall(const tinyrt_package_id_t *id,uint32_t *request)
{ CHECK(!strcmp(id->app_id,"demo.wave-sim"));removals++;*request=84;return ESP_OK; }
static unsigned motions;
esp_err_t svc_apps_test_motion(bool enabled,int32_t x,int32_t y,int32_t z)
{ (void)enabled;CHECK(x>=-16000&&x<=16000&&y>=-16000&&y<=16000&&z>=-16000&&z<=16000);motions++;return ESP_OK; }
static unsigned pads;
static uint32_t pad_buttons;
static int32_t pad_sticks,pad_arg;
esp_err_t svc_apps_gamepad(uint32_t buttons,int32_t sticks,int32_t arg)
{ pad_buttons=buttons;pad_sticks=sticks;pad_arg=arg;pads++;return ESP_OK; }
esp_err_t svc_apps_gamepad_latency_get(uint32_t *avg,uint32_t *max){*avg=120;*max=900;return ESP_OK;}
esp_err_t svc_accessory_stats_get(svc_accessory_stats_t *out){memset(out,0,sizeof(*out));out->phase=2;out->crc_err=3;return ESP_OK;}
void tinyrt_frame_release(tinyrt_frame_t *frame) { (void)frame; }
size_t tinyrt_gfx_memory_used(void) { return 0; }
esp_err_t svc_apps_launch(const tinyrt_package_id_t *id,uint32_t *session)
{ CHECK(!strcmp(id->app_id,"demo.wave-sim"));launches++;*session=42;return ESP_OK; }
size_t heap_caps_get_free_size(unsigned caps) { (void)caps;return UINT32_MAX; }
size_t heap_caps_get_largest_free_block(unsigned caps) { (void)caps;return UINT32_MAX; }
void heap_caps_register_failed_alloc_callback(void (*fn)(size_t,uint32_t,const char *)) { (void)fn; }
esp_err_t usb_serial_jtag_driver_install(usb_serial_jtag_driver_config_t *cfg)
{ configured_tx=cfg->tx_buffer_size;driver_capacity=cfg->tx_buffer_size;return ESP_OK; }
void usb_serial_jtag_vfs_use_driver(void) { }
void usb_serial_jtag_vfs_set_rx_line_endings(int mode) { (void)mode; }
int usb_serial_jtag_read_bytes(void *p,unsigned len,unsigned timeout)
{ (void)p;(void)len;(void)timeout;return 0; }
int usb_serial_jtag_write_bytes(const void *data,size_t len,unsigned timeout)
{
    CHECK(!held_locks && timeout==0 && len<=driver_capacity);
    writes++;if(len>largest_write)largest_write=len;
    if(always_zero || zero_writes) { if(zero_writes)zero_writes--;return 0; }
    if(short_writes) { short_writes--;len=len>3?3:len; }
    CHECK(sent_len+len<sizeof(captured_text));memcpy(captured_text+sent_len,data,len);sent_len+=len;captured_text[sent_len]=0;
    return (int)len;
}
tinyrt_frame_t *app_frame_alloc(void) { return &fixture_frame; }
svc_apps_snapshot_t *svc_apps_snapshot_alloc(void) { return &fixture_snapshot; }
void svc_apps_snapshot_free(svc_apps_snapshot_t *p) { (void)p; }
esp_err_t svc_apps_snapshot_get(svc_apps_snapshot_t *s) { *s=fixture_snapshot;return ESP_OK; }
esp_err_t svc_apps_pairing_open(void) { return ESP_OK; }
esp_err_t svc_apps_connection_get(svc_apps_connection_t *c) { memset(c,0,sizeof(*c));return ESP_OK; }
esp_err_t svc_apps_receive_status_get(svc_apps_receive_status_t *r) { memset(r,0,sizeof(*r));return ESP_OK; }
esp_err_t svc_apps_touch(uint32_t session,int32_t x,int32_t y)
{ (void)session;(void)x;(void)y;touches++;CHECK(!held_locks);return ESP_OK; }
esp_err_t svc_apps_input(uint32_t session,int32_t kind,int32_t x,int32_t y)
{ (void)session;(void)kind;(void)x;(void)y;return ESP_OK; }
void svc_apps_stop(uint32_t session) { (void)session; }
esp_err_t svc_apps_frame_get(uint32_t session,uint32_t after,tinyrt_frame_t *f,uint32_t *seq)
{ (void)session;(void)after;(void)f;*seq=UINT32_MAX;return ESP_OK; }
uint32_t esp_rom_crc32_le(uint32_t crc,const uint8_t *p,uint32_t n)
{ (void)crc;(void)p;(void)n;return 0x12345678; }
esp_err_t svc_ota_enable(bool firmware) { (void)firmware; return ESP_OK; }
esp_err_t svc_ota_disable(void) { return ESP_OK; }
esp_err_t svc_ota_status_get(svc_ota_status_t *status) { memset(status,0,sizeof(*status));return ESP_OK; }
bool svc_apps_user_key_owned(void) { return false; }
bool svc_ota_usb_poll(void) { return false; }
int svc_ota_usb_console_read(void *p,unsigned n,unsigned timeout) { return usb_serial_jtag_read_bytes(p,n,timeout); }
bool usb_serial_jtag_is_driver_installed(void) { return false; }
esp_err_t app_event_post(app_event_id_t evt,const void *p,size_t n)
{ (void)evt;(void)p;(void)n;return ESP_OK; }
static uint32_t scratch_maximum=16;
static unsigned scratch_sets,direct_sets;
static bool direct_enabled,direct_active;
void app_frame_scratch_status_get(app_frame_scratch_status_t *out){memset(out,0xff,sizeof(*out));out->max_rows=scratch_maximum;}
esp_err_t app_frame_scratch_max_rows_set(uint32_t rows){scratch_sets++;if(rows!=8&&rows!=16&&rows!=32)return ESP_ERR_INVALID_ARG;scratch_maximum=rows;return ESP_OK;}
void app_frame_scratch_free(void *ptr){free(ptr);}
void bsp_display_direct_enabled_set(bool enabled){direct_sets++;direct_enabled=enabled;}
bool bsp_display_direct_enabled_get(void){return direct_enabled;}
bool bsp_display_direct_active_get(void){return direct_active;}


int svc_settings_lock_timeout_get(void) { return 0; }
esp_err_t svc_settings_lock_timeout_set(int seconds) {(void)seconds;return ESP_OK;}
static void clear_output(void)
{ sent_len=0;captured_text[0]=0;writes=zero_writes=short_writes=0;always_zero=false;largest_write=0;now_us=0; }
int main(void)
{
    fixture_snapshot.count=1;
    memcpy(fixture_snapshot.apps[0].app.id.app_id,"demo.wave-sim",sizeof("demo.wave-sim"));
    svc_apps_test_command("APP_TEST_LAUNCH demo.wave-sim",&fixture_frame,&fixture_snapshot);
    CHECK(launches==1&&strstr(captured_text,"APP_TEST LAUNCH err=0 session=42")!=NULL);
    svc_apps_test_command("APP_TEST_LAUNCH demo.missing",&fixture_frame,&fixture_snapshot);
    CHECK(launches==1);
    svc_apps_test_command("APP_TEST_REMOVE demo.wave-sim",&fixture_frame,&fixture_snapshot);
    CHECK(removals==1&&strstr(captured_text,"APP_TEST REMOVE err=0 session=84")!=NULL);
    svc_apps_test_command("APP_TEST_REMOVE demo.missing",&fixture_frame,&fixture_snapshot);
    CHECK(removals==1);
    svc_apps_test_command("APP_TEST_MOTION -1000 0 1000",&fixture_frame,&fixture_snapshot);
    CHECK(motions==1);
    svc_apps_test_command("APP_TEST_MOTION 16001 0 0",&fixture_frame,&fixture_snapshot);
    CHECK(motions==1);
    svc_apps_test_command("APP_TEST_MOTION off",&fixture_frame,&fixture_snapshot);
    CHECK(motions==2);
    svc_apps_test_command("APP_TEST_PAD 8001 127 -127 0 5 255 0",&fixture_frame,&fixture_snapshot);
    CHECK(pads==1&&pad_buttons==0x8001u&&pad_sticks==(int32_t)0x0500817Fu&&pad_arg==(0xFF|1<<16));
    const char *invalid_pad[]={"APP_TEST_PAD 10000 0 0 0 0 0 0","APP_TEST_PAD 1 128 0 0 0 0 0","APP_TEST_PAD 1 0 0 0 0 -1 0",
                               "APP_TEST_PAD 1 0 0 0 0 0","APP_TEST_PAD 1 0 0 0 0 0 0 ","APP_TEST_PAD x 0 0 0 0 0 0"};
    for(unsigned i=0;i<sizeof(invalid_pad)/sizeof(invalid_pad[0]);i++)
        svc_apps_test_command(invalid_pad[i],&fixture_frame,&fixture_snapshot);
    CHECK(pads==1);
    svc_apps_test_command("APP_TEST_PAD off",&fixture_frame,&fixture_snapshot);
    CHECK(pads==2&&pad_buttons==0&&pad_arg==0);
    const char *invalid_direct[]={"APP_TEST_DIRECT 2","APP_TEST_DIRECT -1","APP_TEST_DIRECT 1 ","APP_TEST_DIRECT 1x","APP_TEST_DIRECT 01"};
    for(unsigned i=0;i<sizeof(invalid_direct)/sizeof(invalid_direct[0]);i++)
        svc_apps_test_command(invalid_direct[i],&fixture_frame,&fixture_snapshot);
    CHECK(direct_sets==0);
    svc_apps_test_command("APP_TEST_DIRECT 1",&fixture_frame,&fixture_snapshot);CHECK(direct_sets==1&&direct_enabled);
    svc_apps_test_command("APP_TEST_DIRECT 0",&fixture_frame,&fixture_snapshot);CHECK(direct_sets==2&&!direct_enabled);
    const char *valid_scratch[]={"APP_TEST_SCRATCH 8","APP_TEST_SCRATCH 16","APP_TEST_SCRATCH 32"};
    const unsigned row_values[]={8,16,32};
    for(unsigned i=0;i<3;i++){svc_apps_test_command(valid_scratch[i],&fixture_frame,&fixture_snapshot);CHECK(scratch_maximum==row_values[i]);}
    CHECK(scratch_sets==3);
    const char *invalid_scratch[]={"APP_TEST_SCRATCH 0","APP_TEST_SCRATCH 12","APP_TEST_SCRATCH 16 ","APP_TEST_SCRATCH 8x","APP_TEST_SCRATCH 08"};
    for(unsigned i=0;i<sizeof(invalid_scratch)/sizeof(invalid_scratch[0]);i++){
        svc_apps_test_command(invalid_scratch[i],&fixture_frame,&fixture_snapshot);CHECK(scratch_maximum==32);
    }
    fprintf(stderr,"PASS exact DIRECT and 8/16/32 SCRATCH controls reject malformed values\n");
    svc_apps_test_start();
    clear_output();
    svc_apps_test_command("APP_TEST_BACK",&fixture_frame,&fixture_snapshot);
    CHECK(now_us==0 && writes==1);
    clear_output();
    svc_apps_test_command("APP_TEST_ACC_STATS",&fixture_frame,&fixture_snapshot);
    CHECK(strstr(captured_text,"APP_TEST ACC err=0 phase=2 crc_err=3")!=NULL&&strstr(captured_text,"deliver_avg_us=120 deliver_max_us=900")!=NULL);
    svc_apps_test_tx_retries=0;
    clear_output();zero_writes=2;short_writes=2;
    svc_apps_test_command("APP_TEST_TOUCH 1 2",&fixture_frame,&fixture_snapshot);
    CHECK(touches==1 && writes>0);
    CHECK(strstr(captured_text,"APP_TEST TOUCH err=0 x=1 y=2\n")!=NULL);
    CHECK(captured_text[0]=='\n');
    CHECK(now_us<300000 && !held_locks);
    CHECK(configured_tx==1024 && svc_apps_test_tx_retries==4 && svc_apps_test_tx_failures==0);
    clear_output();always_zero=true;
    svc_apps_test_command("APP_TEST_TOUCH 1 2",&fixture_frame,&fixture_snapshot);
    CHECK(touches==2 && sent_len==0 && now_us==250000 && writes==250);
    CHECK(svc_apps_test_tx_failures==1 && svc_apps_test_tx_format_failures==0);
    clear_output();svc_apps_test_command("APP_TEST_STATUS",&fixture_frame,&fixture_snapshot);
    CHECK(strstr(captured_text,"tx_failures=1 ") && strstr(captured_text,"tx_format_failures=0"));
    CHECK(svc_apps_test_tx_failures==1);
    CHECK(strstr(captured_text,"APP_TEST SCRATCH active=4294967295 bytes=4294967295") && strstr(captured_text,"max_rows=32"));
    fprintf(stderr,"PASS driver zero/short retries preserve bytes and never re-execute TOUCH; timeout is bounded\n");

    clear_output();
    memset(fixture_snapshot.error_text,'E',sizeof(fixture_snapshot.error_text)-1);
    fixture_snapshot.error_text[sizeof(fixture_snapshot.error_text)-1]=0;
    static char longest_function[65];memset(longest_function,'F',64);longest_function[64]=0;
    svc_apps_test_failed_function=longest_function;svc_apps_test_failed_size=UINT32_MAX;svc_apps_test_failed_caps=svc_apps_test_failed_count=UINT32_MAX;
    fixture_snapshot.session=UINT32_MAX;fixture_snapshot.count=TINYRT_STORE_MAX_APPS;
    for(unsigned i=0;i<fixture_snapshot.count;i++) {
        char *id=fixture_snapshot.apps[i].app.id.app_id;
        memset(id,'A',sizeof(fixture_snapshot.apps[i].app.id.app_id)-1);
        id[sizeof(fixture_snapshot.apps[i].app.id.app_id)-1]=0;
        fixture_snapshot.apps[i].app.id.version=UINT32_MAX;
        fixture_snapshot.apps[i].app.package_size=UINT32_MAX;
    }
    svc_apps_test_command("APP_TEST_STATUS",&fixture_frame,&fixture_snapshot);
    CHECK(strstr(captured_text,fixture_snapshot.error_text) && strstr(captured_text,longest_function));
    unsigned apps=0;for(char *p=captured_text;(p=strstr(p,"APP_TEST APP "))!=NULL;p++)apps++;
    CHECK(apps==TINYRT_STORE_MAX_APPS && svc_apps_test_tx_format_failures==0 && largest_write<512);
    fixture_frame.count=1;fixture_frame.pixel_bytes=122880;
    tinyrt_draw_command_t *c=&fixture_frame.commands[0];
    c->kind=TINYRT_DRAW_TEXT;c->x=INT32_MIN;c->y=INT32_MAX;c->rgb=UINT32_MAX;
    memset(c->text,'T',sizeof(c->text)-1);c->text[sizeof(c->text)-1]=0;
    clear_output();svc_apps_test_command("APP_TEST_FRAME",&fixture_frame,&fixture_snapshot);
    CHECK(strstr(captured_text,c->text) && strstr(captured_text,"APP_TEST FRAME err=0") &&
          strstr(captured_text,"APP_TEST PIXELS bytes=122880 crc=12345678"));
    CHECK(svc_apps_test_tx_format_failures==0 && svc_apps_test_tx_failures==1);
    fprintf(stderr,"PASS maximum catalog, STATUS/error text and 63-byte frame text are complete\n");

    clear_output();char boundary[511];memset(boundary,'Z',sizeof(boundary)-1);boundary[510]=0;
    boundary[509]=0;
    CHECK(svc_apps_test_diagnostic_reply("%s\n",boundary) && sent_len==511 && captured_text[510]=='\n');
    clear_output();boundary[509]='Z';
    CHECK(!svc_apps_test_diagnostic_reply("%s\n",boundary) && sent_len==0 && writes==0);
    CHECK(svc_apps_test_tx_format_failures==1 && svc_apps_test_tx_failures==2);
    CHECK(!held_locks);
    fprintf(stderr,"PASS oversized record reports failure instead of emitting truncated diagnostics\n");
    fprintf(stderr,"BENCH_CONSOLE %u checks PASS\n",checks);
    return 0;
}
