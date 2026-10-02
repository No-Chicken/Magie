#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { checks++; if(!(x)) { fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x); exit(1); } } while(0)
static unsigned checks;
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
#define MYNEWT_VAL(x) 3
#define BLE_STORE_OBJ_TYPE_OUR_SEC 1
#define BLE_STORE_OBJ_TYPE_PEER_SEC 2
#define BLE_STORE_OBJ_TYPE_CCCD 3
#define BLE_STORE_OBJ_TYPE_CSFC 8
#define BLE_STORE_OBJ_TYPE_PEER_ADDR 6
#define BLE_STORE_OBJ_TYPE_ENC_ADV_DATA 5
#define BLE_STORE_OBJ_TYPE_LOCAL_IRK 7
#define BLE_HS_CONN_HANDLE_NONE 0xffff
#define BLE_ERR_REM_USER_CONN_TERM 0x13
#define BLE_ATT_ERR_UNLIKELY 14
#define BLE_OTA_TARGET_COUNT 3
#define BLE_GAP_EVENT_CONNECT 1
typedef struct { uint8_t type, val[6]; } ble_addr_t;
union ble_store_key { int unused; struct { ble_addr_t peer_rpa_addr;uint8_t idx; } rpa_rec; };
static struct { ble_addr_t identity,rpa;bool in_ram,in_nvs; } mappings[2];
static int ble_addr_cmp(const ble_addr_t *a,const ble_addr_t *b) { return memcmp(a,b,sizeof(*a)); }
/* IDF deletes RAM first, then attempts a durable write. Inject failure there. */
static int ram[9], durable[9], delete_calls, flush_calls, clear_error, clear_error_type, flush_error;
static bool callbacks_running;
static int persist(int type) {
    CHECK(!callbacks_running && type!=BLE_STORE_OBJ_TYPE_LOCAL_IRK);flush_calls++;
    if(flush_error)return flush_error;
    if(type==BLE_STORE_OBJ_TYPE_PEER_ADDR)
        for(unsigned i=0;i<2;i++)mappings[i].in_nvs=mappings[i].in_ram;
    durable[type]=ram[type];return 0;
}
int ble_store_config_persist_our_secs(void) { return persist(1); }
int ble_store_config_persist_peer_secs(void) { return persist(2); }
int ble_store_config_persist_cccds(void) { return persist(3); }
int ble_store_config_persist_csfcs(void) { return persist(8); }
int ble_store_config_persist_rpa_recs(void) { return persist(6); }
int ble_store_config_persist_eads(void) { return persist(5); }
static int ble_store_util_bonded_peers(ble_addr_t *peers,int *count,int capacity) {
    CHECK(!callbacks_running && capacity>=ram[1]);
    *count=ram[1];
    for(int i=0;i<*count;i++)peers[i]=mappings[i].identity;
    return 0;
}
static int ble_store_util_delete_all(int type,const union ble_store_key *key) {
    CHECK(!callbacks_running && type>=1 && type<=8 && type!=4 && type!=7);delete_calls++;
    if(type==BLE_STORE_OBJ_TYPE_PEER_ADDR) {
        /* IDF 6.1 ble_store_config_find_rpa_rec: exact RPA OR identity match.
         * An all-zero key is not a wildcard for this type. */
        for(unsigned i=0;i<2;i++) {
            if(!mappings[i].in_ram || (ble_addr_cmp(&key->rpa_rec.peer_rpa_addr,&mappings[i].rpa) &&
                ble_addr_cmp(&key->rpa_rec.peer_rpa_addr,&mappings[i].identity)))continue;
            mappings[i].in_ram=false;ram[type]--;
            if(clear_error && (!clear_error_type || clear_error_type==type))return clear_error;
            mappings[i].in_nvs=false;durable[type]--;
        }
        return 0;
    }
    CHECK(key->unused==0);
    if(ram[type]) {
        ram[type]--;if(clear_error && (!clear_error_type || clear_error_type==type))return clear_error;
        durable[type]--;
    }
    ram[type]=durable[type]=0;return 0;
}
#include "store_under_test.h"
static bool s_enabled, s_host_synced, s_port_stopped, s_xfer_active;
static bool s_recovering, s_recovery_cleared;
static unsigned s_callbacks;
static int s_security_lock, critical;
#define portENTER_CRITICAL(p) do { (void)(p);CHECK(!critical);critical=1; } while(0)
#define portEXIT_CRITICAL(p) do { (void)(p);CHECK(critical);critical=0; } while(0)
typedef struct { bool bonded,connected,authenticated,pairing_open,passkey_visible;uint32_t passkey; } ble_ota_security_status_t;
static ble_ota_security_status_t s_security;
static int64_t s_pairing_until_us;
static bool s_owner_valid;
static uint8_t s_owner[8];
static uint16_t s_conn_handle;
typedef struct { int value; } ble_ota_sink_t;
static ble_ota_sink_t s_sinks[3];
static bool s_sink_valid[3];
static int stopped,deinitialized,started,aborted,disconnected,paired,stop_error,deinit_error,start_error;
static int wrapper_calls, terminated;
struct ble_gatt_access_ctxt { int unused; };
struct ble_gap_event { int type;struct { int status;uint16_t conn_handle; } connect; };
static int management_access_inner(uint16_t c,uint16_t a,struct ble_gatt_access_ctxt *x,void *p)
{ (void)c;(void)a;(void)x;(void)p;wrapper_calls++;return 0; }
#define ctrl_access_inner management_access_inner
#define data_access_inner management_access_inner
static int gap_event_inner(struct ble_gap_event *e,void *a) { (void)e;(void)a;wrapper_calls++;return 0; }
static void on_sync_inner(void) { wrapper_calls++; }
static void on_reset_inner(int r) { (void)r;wrapper_calls++; }
static int ble_gap_adv_stop(void) { CHECK(!critical);return 0; }
static int ble_gap_terminate(uint16_t c,int reason) { (void)c;(void)reason;terminated++;return 0; }
static int nimble_port_stop(void) {
    CHECK(!critical);stopped++;
    /* Old connection events cannot enter product state once recovery claims gate. */
    if(!stop_error)callbacks_running=false;return stop_error;
}
static int nimble_port_deinit(void) { CHECK(!critical && !callbacks_running);deinitialized++;return deinit_error; }
static void xfer_abort(void) { CHECK(!callbacks_running);aborted++;s_xfer_active=false; }
static void management_disconnect(void) { CHECK(!callbacks_running);disconnected++;s_security.connected=s_security.authenticated=s_security.passkey_visible=false; }
static const char *esp_err_to_name(int e) { (void)e;return "test"; }
static esp_err_t ble_ota_start(const ble_ota_sink_t *const *sinks) {
    CHECK(!critical && !s_enabled && sinks[0]==NULL && sinks[1]==NULL && sinks[2]->value==42);started++;
    if(start_error)return start_error;
    s_enabled=callbacks_running=s_host_synced=true;return ESP_OK;
}
static esp_err_t ble_ota_pairing_open(uint32_t ms) {
    CHECK(s_enabled && !s_security.bonded && ms==120000);paired++;return ESP_OK;
}
#include "lifecycle_under_test.h"
static void reset(void) {
    s_enabled=s_host_synced=callbacks_running=true;s_port_stopped=s_xfer_active=false;
    s_recovering=s_recovery_cleared=false;s_callbacks=0;
    s_security=(ble_ota_security_status_t){.bonded=true,.connected=true,.authenticated=true,.passkey_visible=true,.passkey=123456};
    s_owner_valid=true;s_pairing_until_us=999;s_conn_handle=5;
    memset(s_owner,1,sizeof(s_owner));
    stopped=deinitialized=started=aborted=disconnected=paired=0;
    stop_error=deinit_error=start_error=clear_error=clear_error_type=flush_error=0;delete_calls=flush_calls=0;
    wrapper_calls=terminated=0;
    for(int i=1;i<9;i++)ram[i]=durable[i]=2;
    for(unsigned i=0;i<2;i++) {
        mappings[i].identity=(ble_addr_t){.type=0,.val={1,2,3,4,5,(uint8_t)(10+i)}};
        mappings[i].rpa=(ble_addr_t){.type=1,.val={11,12,13,14,15,(uint8_t)(20+i)}};
        mappings[i].in_ram=mappings[i].in_nvs=true;
    }
    s_sink_valid[2]=true;s_sinks[2].value=42;
    ble_pairing_store_reset();
}
int main(void) {
    reset();s_xfer_active=true;CHECK(ble_ota_pairing_recover(120000)==ESP_ERR_INVALID_STATE);CHECK(!stopped && !delete_calls);
    s_xfer_active=false;CHECK(callback_enter());CHECK(ble_ota_pairing_recover(120000)==ESP_ERR_INVALID_STATE);
    callback_leave();CHECK(!stopped && !s_recovering);
    s_host_synced=false;CHECK(ble_ota_pairing_recover(120000)==ESP_ERR_INVALID_STATE);s_host_synced=true;
    CHECK(ble_ota_pairing_recover(0)==ESP_ERR_INVALID_ARG);CHECK(!stopped);
    stop_error=1;CHECK(ble_ota_pairing_recover(120000)==ESP_FAIL);
    CHECK(s_enabled && s_recovering && callbacks_running && !delete_calls && !deinitialized);
    CHECK(management_access(5,0,NULL,NULL)==BLE_ATT_ERR_UNLIKELY);
    CHECK(ctrl_access(5,0,NULL,NULL)==BLE_ATT_ERR_UNLIKELY);
    CHECK(data_access(5,0,NULL,NULL)==BLE_ATT_ERR_UNLIKELY);
    struct ble_gap_event event={.type=BLE_GAP_EVENT_CONNECT,.connect={.status=0,.conn_handle=8}};
    CHECK(gap_event(&event,NULL)==0);on_sync();on_reset(3);
    CHECK(!wrapper_calls && terminated>=1 && s_security.authenticated);
    stop_error=0;clear_error=7;CHECK(ble_ota_pairing_recover(120000)==ESP_FAIL);
    CHECK(!callbacks_running && s_port_stopped && !s_security.authenticated && !s_security.connected);
    CHECK(ram[2]==1 && durable[2]==2 && !paired && !started && !deinitialized);
    CHECK(ram[1]==2 && durable[1]==2); /* owner anchor survives a partial failure */
    int before=delete_calls;flush_error=9;CHECK(ble_ota_pairing_recover(120000)==ESP_FAIL);
    CHECK(delete_calls==before && durable[2]==2);
    clear_error=flush_error=0;deinit_error=ESP_FAIL;
    CHECK(ble_ota_pairing_recover(120000)==ESP_FAIL && !paired && !started);
    CHECK(s_recovery_cleared && s_port_stopped && !s_security.authenticated);
    CHECK(ram[6]==0 && durable[6]==0); /* Both nonzero identity -> RPA mappings removed. */
    for(int i=1;i<9;i++)if(i!=4 && i!=7)CHECK(!ram[i] && !durable[i]);
    CHECK(ram[7]==2 && durable[7]==2);
    before=delete_calls;deinit_error=0;start_error=ESP_FAIL;
    CHECK(ble_ota_pairing_recover(120000)==ESP_FAIL && !s_enabled && !paired);
    CHECK(delete_calls==before);start_error=0;
    CHECK(ble_ota_pairing_recover(120000)==ESP_OK && paired==1 && !s_recovering);
    CHECK(stopped==2 && !s_security.bonded && !s_owner_valid && !s_security.passkey && !s_pairing_until_us);
    CHECK(s_conn_handle==BLE_HS_CONN_HANDLE_NONE && ram[7]==2 && durable[7]==2);
    CHECK(management_access(8,0,NULL,NULL)==0 && ctrl_access(8,0,NULL,NULL)==0 && data_access(8,0,NULL,NULL)==0);
    CHECK(wrapper_calls==3 && s_callbacks==0);
    /* Cancel/close after failed clear must not reopen a pairing window. */
    reset();clear_error=7;CHECK(ble_ota_pairing_recover(120000)==ESP_FAIL);
    CHECK(ble_ota_stop()==ESP_OK && !s_enabled && !paired);
    CHECK(durable[1]==2 && durable[2]==2 && !s_recovering);
    /* RPA deletion also removes RAM before durable commit. Keep OUR_SEC until
     * the missed persist succeeds, then clear the second peer mapping too. */
    reset();clear_error=7;clear_error_type=BLE_STORE_OBJ_TYPE_PEER_ADDR;
    CHECK(ble_ota_pairing_recover(120000)==ESP_FAIL);
    CHECK(ram[6]==1 && durable[6]==2 && ram[1]==2 && durable[1]==2 && !paired);
    CHECK(!mappings[0].in_ram && mappings[0].in_nvs && mappings[1].in_ram && mappings[1].in_nvs);
    before=delete_calls;clear_error=0;flush_error=9;
    CHECK(ble_ota_pairing_recover(120000)==ESP_FAIL && delete_calls==before && ram[1]==2);
    flush_error=0;CHECK(ble_ota_pairing_recover(120000)==ESP_OK && paired==1);
    CHECK(!ram[6] && !durable[6] && !ram[1] && !durable[1]);
    CHECK(!mappings[0].in_nvs && !mappings[1].in_nvs && ram[7]==2 && durable[7]==2);
    printf("PAIRING %u checks PASS\n",checks);return 0;
}
