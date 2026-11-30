#include "ble_pairing_store.h"
#ifdef MAGIE_BLE_HIL
#include "ble_hil_identity.h"
#endif
#include "host/ble_hs.h"
#include "host/ble_store.h"
#include "nvs.h"
#include <stddef.h>
#include <stdio.h>

esp_err_t ble_pairing_store_has_peers(bool *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    *out=false;
    nvs_handle_t handle;
#ifdef MAGIE_BLE_HIL
    esp_err_t err=nvs_open(MAGIE_BLE_HIL_NAMESPACE,NVS_READONLY,&handle);
#else
    esp_err_t err=nvs_open("nimble_bond",NVS_READONLY,&handle);
#endif
    if (err==ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
    if (err!=ESP_OK) return err;
    /* IDF 6.1 ble_store_nvs.c：OUR_SEC 的持久化键从 1 开始。
     * 与 owner 枚举相同，只检查记录存在；不复制绑定标志或解析密钥布局。 */
    for (unsigned i=1; i<=MYNEWT_VAL(BLE_STORE_MAX_BONDS); i++) {
        char key[16];size_t size=0;
        snprintf(key,sizeof(key),"our_sec_%u",i);
        err=nvs_get_blob(handle,key,NULL,&size);
        if (err==ESP_ERR_NVS_NOT_FOUND) { err=ESP_OK;continue; }
        if (err!=ESP_OK) break;
        if (!size) { err=ESP_ERR_INVALID_SIZE;break; }
        *out=true;break;
    }
    nvs_close(handle);
    return err;
}

/* ESP-IDF 6.1 的 config store 先删除 RAM，再提交 NVS。提交失败后不能只
 * 重调 delete_all：RAM 已没有该条，必须先补一次该类型的持久化。
 * 这些导出函数的声明来自 IDF 的 ble_store_config_priv.h；升级 IDF 时须
 * 复核 ble_store_config.c / ble_store_nvs.c 的删除及重试契约。
 * 不调用 ble_store_clear()：它还会删除设备本身的 LOCAL_IRK。 */
#if !MYNEWT_VAL(BLE_STORE_CONFIG_PERSIST)
#error "Pairing recovery requires persistent NimBLE config store"
#endif
int ble_store_config_persist_our_secs(void);
int ble_store_config_persist_peer_secs(void);
int ble_store_config_persist_cccds(void);
int ble_store_config_persist_csfcs(void);
int ble_store_config_persist_rpa_recs(void);
#if MYNEWT_VAL(ENC_ADV_DATA)
int ble_store_config_persist_eads(void);
#endif
static const struct { int type; int (*persist)(void); } s_peer_types[] = {
#if MYNEWT_VAL(BLE_STORE_MAX_BONDS)
    { BLE_STORE_OBJ_TYPE_PEER_SEC, ble_store_config_persist_peer_secs },
#endif
#if MYNEWT_VAL(BLE_STORE_MAX_CCCDS)
    { BLE_STORE_OBJ_TYPE_CCCD, ble_store_config_persist_cccds },
#endif
#if MYNEWT_VAL(BLE_STORE_MAX_CSFCS)
    { BLE_STORE_OBJ_TYPE_CSFC, ble_store_config_persist_csfcs },
#endif
    { BLE_STORE_OBJ_TYPE_PEER_ADDR, ble_store_config_persist_rpa_recs },
#if MYNEWT_VAL(ENC_ADV_DATA)
    { BLE_STORE_OBJ_TYPE_ENC_ADV_DATA, ble_store_config_persist_eads },
#endif
#if MYNEWT_VAL(BLE_STORE_MAX_BONDS)
    /* owner 枚举依据 OUR_SEC；最后才删，部分失败后重开仍保持已绑定状态。 */
    { BLE_STORE_OBJ_TYPE_OUR_SEC, ble_store_config_persist_our_secs },
#endif
};
static int s_pending_type = -1;
void ble_pairing_store_reset(void) { s_pending_type = -1; }
static int clear_peer_addresses(void)
{
#if MYNEWT_VAL(BLE_STORE_MAX_BONDS)
    /* IDF 6.1 的 RPA 查找不支持 ANY：key 必须匹配实际 RPA 或 peer identity。
     * OUR_SEC 此时仍完整，通过公开 API 枚举身份，不读取 NimBLE 私有数组。 */
    ble_addr_t peers[MYNEWT_VAL(BLE_STORE_MAX_BONDS)];
    int count=0;
    int rc=ble_store_util_bonded_peers(peers,&count,MYNEWT_VAL(BLE_STORE_MAX_BONDS));
    if (rc) return rc;
    for (int i=0; i<count; i++) {
        union ble_store_key key={0};
        key.rpa_rec.peer_rpa_addr=peers[i];
        rc=ble_store_util_delete_all(BLE_STORE_OBJ_TYPE_PEER_ADDR,&key);
        if (rc) return rc;
    }
#endif
    return 0;
}
int ble_pairing_store_clear_peers(void)
{
    if (s_pending_type >= 0) {
        int rc = s_peer_types[s_pending_type].persist();
        if (rc) return rc;
        s_pending_type = -1;
    }
    union ble_store_key key = {0};
    for (size_t i=0; i<sizeof(s_peer_types)/sizeof(s_peer_types[0]); i++) {
        int rc = s_peer_types[i].type==BLE_STORE_OBJ_TYPE_PEER_ADDR ?
            clear_peer_addresses() : ble_store_util_delete_all(s_peer_types[i].type, &key);
        if (rc) { s_pending_type=(int)i; return rc; }
    }
    return 0;
}
