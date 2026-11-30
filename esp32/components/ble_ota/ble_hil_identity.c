/* Isolated identity for a signed hardware-test fixture. */
#include "ble_hil_identity.h"
#include "acc_wipe.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "psa/crypto.h"

extern const uint8_t hil_key_start[] asm("_binary_magie_ble_hil_key_start");

esp_err_t ble_hil_identity_address(uint8_t out_be[6])
{
    esp_err_t result = esp_read_mac(out_be, ESP_MAC_BT);
    if (result != ESP_OK) return result;
    out_be[0] |= 0xc0;
    out_be[5] ^= 0x40;
    return ESP_OK;
}

esp_err_t ble_hil_new_challenge(uint32_t *pin, uint8_t challenge[16])
{
    const psa_algorithm_t alg = PSA_ALG_HMAC(PSA_ALG_SHA_256);
    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    mbedtls_svc_key_id_t key = MBEDTLS_SVC_KEY_ID_INIT;
    uint8_t mac[32];
    size_t length = 0;
    psa_set_key_type(&attr, PSA_KEY_TYPE_HMAC);
    psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_SIGN_MESSAGE);
    psa_set_key_algorithm(&attr, alg);
    psa_status_t status = psa_crypto_init();
    if (status == PSA_SUCCESS)
        status = psa_import_key(&attr, hil_key_start, 32, &key);
    psa_reset_key_attributes(&attr);
    if (status != PSA_SUCCESS) return ESP_FAIL;
    esp_fill_random(challenge, 16);
    status = psa_mac_compute(key, alg, challenge, 16, mac, sizeof(mac), &length);
    psa_status_t destroyed = psa_destroy_key(key);
    if (status == PSA_SUCCESS && length == sizeof(mac) && destroyed == PSA_SUCCESS) {
        uint32_t value = (uint32_t)mac[0] << 24 | (uint32_t)mac[1] << 16 |
                         (uint32_t)mac[2] << 8 | mac[3];
        *pin = value % 1000000u;
    } else {
        status = PSA_ERROR_GENERIC_ERROR;
    }
    acc_wipe(mac, sizeof(mac));
    return status == PSA_SUCCESS ? ESP_OK : ESP_FAIL;
}
