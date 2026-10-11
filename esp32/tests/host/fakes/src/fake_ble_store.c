#include "fake_ble_store.h"
fake_ble_mapping_t mappings[2];

/* IDF deletes RAM first, then attempts a durable write. Inject failure there. */
int ram[9], durable[9], delete_calls, flush_calls, clear_error, clear_error_type, flush_error;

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
int ble_store_util_bonded_peers(ble_addr_t *peers,int *count,int capacity) {
    CHECK(!callbacks_running || capacity==1);
    *count=ram[1]<capacity?ram[1]:capacity;
    for(int i=0;i<*count;i++)peers[i]=mappings[i].identity;
    return 0;
}
int ble_store_util_delete_all(int type,const union ble_store_key *key) {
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

