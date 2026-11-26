#include "svc_wifi.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <string.h>
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "nvs.h"

#define PROFILE_MAX (2 + 32 + 64)
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static esp_netif_t *station;
static unsigned users;
static atomic_bool running;

static bool valid_profile(const uint8_t *p, size_t n)
{
    if (!p || n < 2 || !p[0] || p[0] > 32 || p[1] > 64 ||
        n != 2U + p[0] + p[1] || memchr(p + 2, 0, n - 2)) return false;
    if (p[1] == 64) {
        for (size_t i = 2 + p[0]; i < n; ++i)
            if (!strchr("0123456789abcdefABCDEF", p[i])) return false;
    }
    return !p[1] || p[1] >= 8;
}

esp_err_t svc_wifi_store(const uint8_t *profile, size_t length)
{
    if (length && !valid_profile(profile, length)) return ESP_ERR_INVALID_ARG;
    nvs_handle_t handle;
    esp_err_t err = nvs_open("magie", NVS_READWRITE, &handle);
    if (err != ESP_OK) return err;
    err = length ? nvs_set_blob(handle, "wifi_sta", profile, length)
                 : nvs_erase_key(handle, "wifi_sta");
    if (!length && err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    return err;
}

bool svc_wifi_configured(void)
{
    nvs_handle_t handle;
    if (nvs_open("magie", NVS_READONLY, &handle) != ESP_OK) return false;
    size_t length = 0;
    esp_err_t err = nvs_get_blob(handle, "wifi_sta", NULL, &length);
    nvs_close(handle);
    return err == ESP_OK && length > 2 && length <= PROFILE_MAX;
}

static esp_err_t load_config(wifi_config_t *config)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open("magie", NVS_READONLY, &handle);
    if (err != ESP_OK) return err;
    uint8_t p[PROFILE_MAX];
    size_t size = sizeof(p);
    err = nvs_get_blob(handle, "wifi_sta", p, &size);
    nvs_close(handle);
    if (err != ESP_OK) return err;
    if (!valid_profile(p, size)) return ESP_ERR_INVALID_ARG;
    memcpy(config->sta.ssid, p + 2, p[0]);
    memcpy(config->sta.password, p + 2 + p[0], p[1]);
    config->sta.threshold.authmode = p[1] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    config->sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    return ESP_OK;
}

static void reconnect(void *arg, esp_event_base_t base, int32_t event, void *data)
{
    if (atomic_load(&running) &&
        (event == WIFI_EVENT_STA_START || event == WIFI_EVENT_STA_DISCONNECTED))
        esp_wifi_connect();
}

/* 保留 lwIP 接口和事件处理器；最后一个使用者退出时释放射频与驱动缓冲。 */
static esp_err_t prepare_interface(void)
{
    if (station) return ESP_OK;
    esp_err_t err = esp_netif_init();
    if (err != ESP_OK) return err;
    esp_netif_config_t cfg = ESP_NETIF_DEFAULT_WIFI_STA();
    esp_netif_t *netif = esp_netif_new(&cfg);
    if (!netif) return ESP_ERR_NO_MEM;
    err = esp_netif_attach_wifi_station(netif);
    if (err == ESP_OK) err = esp_wifi_set_default_wifi_sta_handlers();
    if (err == ESP_OK)
        err = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, reconnect, NULL);
    if (err == ESP_OK) station = netif;
    else esp_netif_destroy_default_wifi(netif);
    return err;
}

esp_err_t svc_wifi_acquire(void)
{
    pthread_mutex_lock(&lock);
    esp_err_t err = ESP_OK;
    if (!users) {
        wifi_config_t config = {0};
        err = load_config(&config);
        if (err == ESP_OK) err = prepare_interface();
        if (err == ESP_OK) {
            wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
            init.nvs_enable = false;
            err = esp_wifi_init(&init);
            if (err == ESP_OK) {
                err = esp_wifi_set_storage(WIFI_STORAGE_RAM);
                if (err == ESP_OK) err = esp_wifi_set_mode(WIFI_MODE_STA);
                if (err == ESP_OK) err = esp_wifi_set_config(WIFI_IF_STA, &config);
                if (err == ESP_OK) {
                    atomic_store(&running, true);
                    err = esp_wifi_start();
                }
                if (err != ESP_OK) {
                    atomic_store(&running, false);
                    esp_wifi_deinit();
                }
            }
        }
    }
    if (err == ESP_OK) ++users;
    pthread_mutex_unlock(&lock);
    return err;
}

void svc_wifi_release(void)
{
    pthread_mutex_lock(&lock);
    if (users && --users == 0) {
        atomic_store(&running, false);
        esp_wifi_stop();
        esp_wifi_deinit();
    }
    pthread_mutex_unlock(&lock);
}

esp_err_t svc_wifi_ipv4(char *out, size_t capacity)
{
    if (!out || capacity < 16) return ESP_ERR_INVALID_ARG;
    out[0] = 0;
    pthread_mutex_lock(&lock);
    esp_netif_ip_info_t info;
    bool ready = users && esp_netif_is_netif_up(station) &&
                 esp_netif_get_ip_info(station, &info) == ESP_OK && info.ip.addr;
    if (ready) esp_ip4addr_ntoa(&info.ip, out, capacity);
    pthread_mutex_unlock(&lock);
    return ready ? ESP_OK : ESP_ERR_INVALID_STATE;
}
