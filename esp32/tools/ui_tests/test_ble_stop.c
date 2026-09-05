#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define BLE_HS_CONN_HANDLE_NONE 0xffff
#define BLE_ERR_REM_USER_CONN_TERM 0x13
#define ESP_LOGE(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#expr); exit(1); \
} } while(0)

static bool s_enabled, s_host_synced;
static uint16_t s_conn_handle;
static bool callbacks_running;
static int aborted, stopped, deinitialized, stop_result;
static void xfer_abort(void)
{
    /* 调用者任务不能在接收回调可能引用缓冲时释放它。 */
    CHECK(!callbacks_running);
    aborted++;
}
static int ble_gap_adv_stop(void) { return 0; }
static int ble_gap_terminate(uint16_t conn, int reason)
{ (void)conn; (void)reason; return 0; }
static int nimble_port_stop(void)
{
    stopped++;
    if (!stop_result) callbacks_running=false;
    return stop_result;
}
static esp_err_t nimble_port_deinit(void)
{
    CHECK(!callbacks_running);
    CHECK(aborted==1);
    deinitialized++;
    return ESP_OK;
}

#include "ble_stop_under_test.h"

static void reset(void)
{
    s_enabled=s_host_synced=callbacks_running=true;
    s_conn_handle=1;
    aborted=stopped=deinitialized=stop_result=0;
}

int main(void)
{
    reset();
    CHECK(ble_ota_stop()==ESP_OK);
    CHECK(stopped==1 && aborted==1 && deinitialized==1);
    CHECK(!s_enabled && !s_host_synced && s_conn_handle==BLE_HS_CONN_HANDLE_NONE);
    CHECK(ble_ota_stop()==ESP_OK);
    CHECK(stopped==1 && aborted==1 && deinitialized==1);
    puts("PASS stop waits for callbacks before abort/free, then deinit; repeated stop is idle");
    reset(); stop_result=1;
    CHECK(ble_ota_stop()==ESP_FAIL);
    CHECK(aborted==0 && deinitialized==0 && callbacks_running);
    puts("PASS failed host stop must not free live transfer resources");
    return 0;
}
