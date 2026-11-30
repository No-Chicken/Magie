/* NimBLE 平台替身：保留真实 GATT 注册表和 GAP 回调。 */
#include "fake_ble_host.h"
#include "host/ble_store.h"
#include "host/ble_sm.h"
#include "host/ble_hs_stop.h"
#include "nimble/nimble_port.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_bt.h"
#include "nvs.h"
#include <stdlib.h>
#include <string.h>
struct ble_hs_cfg ble_hs_cfg;
uint16_t fake_att_mtu = 23;
uint16_t ble_att_mtu(uint16_t conn) { (void)conn; return fake_att_mtu; }
bool fake_ble_stored_bond;
int fake_ble_store_error,fake_ble_store_reads;
esp_err_t nvs_open(const char *name,nvs_open_mode_t mode,nvs_handle_t *handle)
{
#ifdef MAGIE_BLE_HIL
    const char *expected="magie_hil_bond";
#else
    const char *expected="nimble_bond";
#endif
    if(strcmp(name,expected) || mode!=NVS_READONLY)return ESP_ERR_INVALID_ARG;
    *handle=1;return fake_ble_store_error;
}
void nvs_close(nvs_handle_t handle) { (void)handle; }
esp_err_t nvs_get_blob(nvs_handle_t handle,const char *key,void *data,size_t *size)
{
    (void)handle;fake_ble_store_reads++;
    if(data || strncmp(key,"our_sec_",8))return ESP_ERR_INVALID_ARG;
    if(strcmp(key,"our_sec_1") || !fake_ble_stored_bond)return ESP_ERR_NVS_NOT_FOUND;
    *size=64;return ESP_OK;
}
int fake_ble_conn_find_calls,fake_ble_terminations;
int fake_ble_param_requests, fake_ble_param_result;
struct ble_gap_upd_params fake_ble_last_params;
const struct ble_gatt_svc_def *fake_ble_services;
ble_gap_event_fn *fake_ble_gap_callback;
void *fake_ble_gap_arg;
void fake_ble_host_reset(void) { memset(&ble_hs_cfg,0,sizeof(ble_hs_cfg));fake_ble_services=NULL;fake_ble_gap_callback=NULL;fake_ble_gap_arg=NULL;fake_ble_conn_find_calls=fake_ble_terminations=0; }
int fake_ble_gatt_write(unsigned index,uint16_t conn,const uint8_t *data,uint16_t size)
{
    const struct ble_gatt_chr_def *chr=&fake_ble_services[0].characteristics[index];
    struct os_mbuf m={0};memcpy(m.data,data,size);m.size=m.om_len=size;m.om_data=m.data;
    struct ble_gatt_access_ctxt ctxt={BLE_GATT_ACCESS_OP_WRITE_CHR,&m};
    return chr->access_cb(conn,chr->val_handle?*chr->val_handle:0,&ctxt,chr->arg);
}
int ble_addr_cmp(const ble_addr_t *a,const ble_addr_t *b) { return memcmp(a,b,sizeof(*a)); }
#ifndef FAKE_BLE_STOP_SCENE
int ble_gatts_count_cfg(const struct ble_gatt_svc_def *p) { (void)p;return 0; }
int ble_gatts_add_svcs(const struct ble_gatt_svc_def *p) { fake_ble_services=p;return 0; }
esp_err_t nimble_port_init(void) { return ESP_OK; }
esp_err_t esp_nimble_deinit(void) { return ESP_OK; }
esp_err_t esp_bt_controller_disable(void) { return ESP_OK; }
esp_err_t esp_bt_controller_deinit(void) { return ESP_OK; }
TaskHandle_t xTaskGetCurrentTaskHandle(void) { static int caller;return &caller; }
TaskHandle_t xTaskCreateStaticPinnedToCore(void (*fn)(void *),const char *name,unsigned stack,void *arg,unsigned priority,StackType_t *buffer,StaticTask_t *tcb,int core)
{
    (void)fn;(void)name;(void)stack;(void)arg;(void)priority;(void)buffer;(void)core;
#ifdef FAKE_BLE_ACC_SCENE
    return tcb;
#else
    (void)tcb;return NULL;
#endif
}
eTaskState eTaskGetState(TaskHandle_t task) { (void)task;return eSuspended; }
void vTaskSuspend(TaskHandle_t task) { (void)task; }
void vTaskDelete(TaskHandle_t task) { (void)task; }
void vTaskDelay(unsigned ticks) { (void)ticks; }
int ble_hs_stop(struct ble_hs_stop_listener *l,void (*fn)(int,void *),void *arg) { (void)l;fn(0,arg);return 0; }
size_t heap_caps_get_free_size(unsigned caps) { (void)caps;return 64u*1024u; }
size_t heap_caps_get_largest_free_block(unsigned caps) { (void)caps;return 32u*1024u; }
void heap_caps_print_heap_info(unsigned caps) { (void)caps; }
struct ble_npl_event *ble_npl_eventq_get(struct ble_npl_eventq *q,uint32_t timeout) { (void)q;(void)timeout;return NULL; }
void ble_npl_event_run(struct ble_npl_event *e) { e->fn(e); }
int ble_gap_terminate(uint16_t conn,int reason) { (void)conn;(void)reason;return 0; }
int ble_gap_adv_stop(void) { return 0; }
#endif
int ble_svc_gap_device_name_set(const char *name) { (void)name;return 0; }
void ble_store_config_init(void) {}
#ifndef FAKE_BLE_STORE_SCENE
int ble_store_util_bonded_peers(ble_addr_t *p,int *n,int capacity) {
    *n = fake_ble_stored_bond && capacity > 0 ? 1 : 0;
    if (*n) *p = (ble_addr_t){0};
    return 0;
}
int ble_store_util_delete_all(int type,const union ble_store_key *key) { (void)type;(void)key;return 0; }
int ble_store_config_persist_our_secs(void) { return 0; }
int ble_store_config_persist_peer_secs(void) { return 0; }
int ble_store_config_persist_cccds(void) { return 0; }
int ble_store_config_persist_csfcs(void) { return 0; }
int ble_store_config_persist_rpa_recs(void) { return 0; }
int ble_store_config_persist_eads(void) { return 0; }
#endif
#ifndef FAKE_BLE_MANAGEMENT_SCENE
int ble_gap_conn_find(uint16_t conn,struct ble_gap_conn_desc *d) { (void)conn;fake_ble_conn_find_calls++;memset(d,0,sizeof(*d));return 0; }
struct os_mbuf *ble_hs_mbuf_from_flat(const void *p,uint16_t n) { struct os_mbuf *m=calloc(1,sizeof(*m));if(m){memcpy(m->data,p,n);m->size=m->om_len=n;m->om_data=m->data;}return m; }
int ble_hs_mbuf_to_flat(struct os_mbuf *m,void *p,uint16_t cap,uint16_t *n) { if(m->size>cap)return 1;memcpy(p,m->data,m->size);*n=m->size;return 0; }
int ble_gatts_notify_custom(uint16_t conn,uint16_t attr,struct os_mbuf *m) { (void)conn;(void)attr;free(m);return 0; }
#endif
int ble_gap_adv_set_fields(const struct ble_hs_adv_fields *f) { (void)f;return 0; }
int ble_gap_adv_start(uint8_t type,const ble_addr_t *p,int32_t duration,const struct ble_gap_adv_params *params,ble_gap_event_fn *fn,void *arg)
{ (void)type;(void)p;(void)duration;(void)params;fake_ble_gap_callback=fn;fake_ble_gap_arg=arg;return 0; }
int ble_gap_security_initiate(uint16_t conn) { (void)conn;return 0; }
int ble_gap_update_params(uint16_t conn,const struct ble_gap_upd_params *p)
{ (void)conn;fake_ble_param_requests++;fake_ble_last_params=*p;return fake_ble_param_result; }
int ble_gap_set_prefered_le_phy(uint16_t conn,uint8_t tx,uint8_t rx,uint16_t phy) { (void)conn;(void)tx;(void)rx;(void)phy;return 0; }
int ble_hs_id_infer_auto(int privacy,uint8_t *type) { (void)privacy;*type=0;return 0; }
int ble_hs_id_copy_addr(uint8_t type,uint8_t *addr,int *privacy) { (void)type;(void)privacy;memset(addr,0,6);return 0; }
int ble_hs_util_ensure_addr(int privacy) { (void)privacy;return 0; }
#ifndef MAGIE_BLE_HIL
int ble_sm_inject_io(uint16_t conn,struct ble_sm_io *io) { (void)conn;(void)io;return 0; }
#endif
#ifndef FAKE_BLE_EXTERNAL_RANDOM
uint32_t esp_random(void) { return 123456; }
#endif
uint32_t esp_rom_crc32_le(uint32_t crc,const uint8_t *p,uint32_t n)
{ crc=~crc;while(n--){crc^=*p++;for(unsigned b=0;b<8;b++)crc=(crc>>1)^(0xedb88320u & (0u-(crc&1u)));}return ~crc; }

int fake_ble_gatt_access(unsigned index,uint16_t conn,struct ble_gatt_access_ctxt *ctxt)
{
 const struct ble_gatt_chr_def *chr=&fake_ble_services[0].characteristics[index];
 return chr->access_cb(conn,chr->val_handle?*chr->val_handle:0,ctxt,chr->arg);
}
