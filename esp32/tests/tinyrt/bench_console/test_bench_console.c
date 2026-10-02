#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include "svc_apps.h"
#include "svc_apps_test_input.h"
static unsigned checks;
#define CHECK(x) do { checks++; if(!(x)) { fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);exit(1); } } while(0)
#define CONFIG_TINYRT_TEST_CONSOLE 1
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
static unsigned held_locks;
#define portENTER_CRITICAL(p) ((void)(p),held_locks++)
#define portEXIT_CRITICAL(p) ((void)(p),held_locks--)
#define MALLOC_CAP_INTERNAL 1
#define MALLOC_CAP_8BIT 2
#define MALLOC_CAP_DMA 4
#define ESP_LINE_ENDINGS_LF 0
#define pdMS_TO_TICKS(x) (x)
typedef struct { uint32_t tx_buffer_size,rx_buffer_size; } usb_serial_jtag_driver_config_t;
#define USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT() ((usb_serial_jtag_driver_config_t){256,256})
static int64_t now_us;
static char captured_text[32768];
static size_t sent_len,largest_write;
static unsigned writes,zero_writes,short_writes,driver_capacity=256,touches;
static bool always_zero;
static unsigned log_busy;
static bool stdio_held;
static int ftrylockfile(FILE *stream) {
    CHECK(stream==stdout && !stdio_held);
    if(log_busy) { log_busy--;return -1; }
    stdio_held=true;return 0;
}
static void funlockfile(FILE *stream) { CHECK(stream==stdout && stdio_held);stdio_held=false; }
static tinyrt_frame_t fixture_frame;
static svc_apps_snapshot_t fixture_snapshot;
static uint32_t configured_tx;
static int64_t esp_timer_get_time(void) { return now_us; }
static void vTaskDelay(unsigned ticks) { CHECK(!held_locks && !stdio_held && ticks>0);now_us+=(int64_t)ticks*1000; }
static void vTaskDelete(void *p) { (void)p; }
static int xTaskCreate(void (*fn)(void *),const char *name,unsigned stack,void *arg,unsigned priority,void *out)
{ (void)fn;(void)name;(void)stack;(void)arg;(void)priority;(void)out;return 1; }
static unsigned long esp_get_free_heap_size(void) { return UINT32_MAX; }
static size_t heap_caps_get_free_size(unsigned caps) { (void)caps;return UINT32_MAX; }
static size_t heap_caps_get_largest_free_block(unsigned caps) { (void)caps;return UINT32_MAX; }
static void heap_caps_register_failed_alloc_callback(void (*fn)(size_t,uint32_t,const char *)) { (void)fn; }
static esp_err_t usb_serial_jtag_driver_install(usb_serial_jtag_driver_config_t *cfg)
{ configured_tx=cfg->tx_buffer_size;driver_capacity=cfg->tx_buffer_size;return ESP_OK; }
static void usb_serial_jtag_vfs_use_driver(void) { }
static void usb_serial_jtag_vfs_set_rx_line_endings(int mode) { (void)mode; }
static int usb_serial_jtag_read_bytes(void *p,unsigned len,unsigned timeout)
{ (void)p;(void)len;(void)timeout;return 0; }
static int usb_serial_jtag_write_bytes(const void *data,size_t len,unsigned timeout)
{
    CHECK(!held_locks && !log_busy && timeout==0 && len<=driver_capacity);
    writes++;if(len>largest_write)largest_write=len;
    if(always_zero || zero_writes) { if(zero_writes)zero_writes--;return 0; }
    if(short_writes) { short_writes--;len=len>3?3:len; }
    CHECK(sent_len+len<sizeof(captured_text));memcpy(captured_text+sent_len,data,len);sent_len+=len;captured_text[sent_len]=0;
    return (int)len;
}
static tinyrt_frame_t *app_frame_alloc(void) { return &fixture_frame; }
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
static uint32_t esp_rom_crc32_le(uint32_t crc,const uint8_t *p,uint32_t n)
{ (void)crc;(void)p;(void)n;return 0x12345678; }
#define APP_EVT_TEST_APPS 1
#define APP_EVT_BUTTON_SHORT 2
static esp_err_t app_event_post(int evt,const void *p,size_t n)
{ (void)evt;(void)p;(void)n;return ESP_OK; }
#include "console_under_test.h"

static void clear_output(void)
{ sent_len=0;captured_text[0]=0;writes=zero_writes=short_writes=0;always_zero=false;largest_write=0;now_us=0; }
int main(void)
{
    svc_apps_test_start();
    clear_output();log_busy=3;
    command("APP_TEST_BACK",&fixture_frame,&fixture_snapshot);
    CHECK(now_us==3000 && writes==1 && !stdio_held);
    tx_retries=0;
    clear_output();zero_writes=2;short_writes=2;
    command("APP_TEST_TOUCH 1 2",&fixture_frame,&fixture_snapshot);
    CHECK(touches==1 && writes>0);
    CHECK(strstr(captured_text,"APP_TEST TOUCH err=0 x=1 y=2\n")!=NULL);
    CHECK(captured_text[0]=='\n');
    CHECK(now_us<300000 && !held_locks);
    CHECK(configured_tx==1024 && tx_retries==4 && tx_failures==0);
    clear_output();always_zero=true;
    command("APP_TEST_TOUCH 1 2",&fixture_frame,&fixture_snapshot);
    CHECK(touches==2 && sent_len==0 && now_us==250000 && writes==250);
    CHECK(tx_failures==1 && tx_format_failures==0);
    clear_output();command("APP_TEST_STATUS",&fixture_frame,&fixture_snapshot);
    CHECK(strstr(captured_text,"tx_failures=1 ") && strstr(captured_text,"tx_format_failures=0"));
    CHECK(tx_failures==1);
    fprintf(stderr,"PASS driver zero/short retries preserve bytes and never re-execute TOUCH; timeout is bounded\n");

    clear_output();
    memset(fixture_snapshot.error_text,'E',sizeof(fixture_snapshot.error_text)-1);
    fixture_snapshot.error_text[sizeof(fixture_snapshot.error_text)-1]=0;
    static char longest_function[65];memset(longest_function,'F',64);longest_function[64]=0;
    failed_function=longest_function;failed_size=UINT32_MAX;failed_caps=failed_count=UINT32_MAX;
    fixture_snapshot.session=UINT32_MAX;fixture_snapshot.count=TINYRT_STORE_MAX_APPS;
    for(unsigned i=0;i<fixture_snapshot.count;i++) {
        char *id=fixture_snapshot.apps[i].app.id.app_id;
        memset(id,'A',sizeof(fixture_snapshot.apps[i].app.id.app_id)-1);
        id[sizeof(fixture_snapshot.apps[i].app.id.app_id)-1]=0;
        fixture_snapshot.apps[i].app.id.version=UINT32_MAX;
        fixture_snapshot.apps[i].app.package_size=UINT32_MAX;
    }
    command("APP_TEST_STATUS",&fixture_frame,&fixture_snapshot);
    CHECK(strstr(captured_text,fixture_snapshot.error_text) && strstr(captured_text,longest_function));
    unsigned apps=0;for(char *p=captured_text;(p=strstr(p,"APP_TEST APP "))!=NULL;p++)apps++;
    CHECK(apps==TINYRT_STORE_MAX_APPS && tx_format_failures==0 && largest_write<512);
    fixture_frame.count=1;fixture_frame.pixel_bytes=122880;
    tinyrt_draw_command_t *c=&fixture_frame.commands[0];
    c->kind=TINYRT_DRAW_TEXT;c->x=INT32_MIN;c->y=INT32_MAX;c->rgb=UINT32_MAX;
    memset(c->text,'T',sizeof(c->text)-1);c->text[sizeof(c->text)-1]=0;
    clear_output();command("APP_TEST_FRAME",&fixture_frame,&fixture_snapshot);
    CHECK(strstr(captured_text,c->text) && strstr(captured_text,"APP_TEST FRAME err=0") &&
          strstr(captured_text,"APP_TEST PIXELS bytes=122880 crc=12345678"));
    CHECK(tx_format_failures==0 && tx_failures==1);
    fprintf(stderr,"PASS maximum catalog, STATUS/error text and 63-byte frame text are complete\n");

    clear_output();char boundary[511];memset(boundary,'Z',sizeof(boundary)-1);boundary[510]=0;
    boundary[509]=0;
    CHECK(diagnostic_reply("%s\n",boundary) && sent_len==511 && captured_text[510]=='\n');
    clear_output();boundary[509]='Z';
    CHECK(!diagnostic_reply("%s\n",boundary) && sent_len==0 && writes==0);
    CHECK(tx_format_failures==1 && tx_failures==2);
    CHECK(!held_locks);
    fprintf(stderr,"PASS oversized record reports failure instead of emitting truncated diagnostics\n");
    fprintf(stderr,"BENCH_CONSOLE %u checks PASS\n",checks);
    return 0;
}
