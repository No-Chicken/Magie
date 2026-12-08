#include "wifi_station.h"
#include <stdatomic.h>
#include <string.h>
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "esp_mac.h"
#include "mbedtls/platform_util.h"

static esp_netif_t *station;
static atomic_bool running, online;

static void reconnect(void *arg, esp_event_base_t base, int32_t event, void *data)
{
    if (event == WIFI_EVENT_STA_DISCONNECTED) atomic_store(&online, false);
    if (atomic_load(&running) &&
        (event == WIFI_EVENT_STA_START || event == WIFI_EVENT_STA_DISCONNECTED))
        esp_wifi_connect();
}

/* 保留 lwIP 接口和事件处理器；请求结束时释放射频与驱动缓冲。 */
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

/* 驱动在 init 时初始化 MAC；直连会话可能换过随机地址，联网前恢复出厂地址。 */
static esp_err_t init_driver(const uint8_t mac[6])
{
    esp_err_t err = prepare_interface();
    if (err != ESP_OK) return err;
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    init.nvs_enable = false;
    err = esp_wifi_init(&init);
    if (err != ESP_OK) return err;
    uint8_t factory[6];
    if (!mac && esp_read_mac(factory, ESP_MAC_WIFI_STA) == ESP_OK) mac = factory;
    err = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    if (err == ESP_OK) err = esp_wifi_set_mode(WIFI_MODE_STA);
    if (err == ESP_OK && mac) err = esp_wifi_set_mac(WIFI_IF_STA, mac);
    if (err != ESP_OK) esp_wifi_deinit();
    return err;
}

esp_err_t tinyrt_station_start(const tinyrt_station_profile_t *profile)
{
    esp_err_t err = init_driver(NULL);
    if (err != ESP_OK) return err;

    wifi_config_t config = {0};
    memcpy(config.sta.ssid, profile->ssid, sizeof(profile->ssid));
    memcpy(config.sta.password, profile->password, sizeof(profile->password));
    config.sta.threshold.authmode = profile->password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    config.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    err = esp_wifi_set_config(WIFI_IF_STA, &config);
    mbedtls_platform_zeroize(&config, sizeof(config));
    if (err == ESP_OK) {
        atomic_store(&running, true);
        err = esp_wifi_start();
    }
    if (err != ESP_OK) {
        atomic_store(&running, false);
        esp_wifi_deinit();
    }
    return err;
}

/* Level 13 直连：站点模式启动射频但不连 AP，固定信道，使用调用方给的本地管理 MAC。
 * running 保持 false，断线处理器不会发起连接或扫描。 */
esp_err_t tinyrt_station_start_idle(uint8_t channel, const uint8_t mac[6])
{
    esp_err_t err = init_driver(mac);
    if (err != ESP_OK) return err;
    atomic_store(&running, false);
    err = esp_wifi_start();
    if (err == ESP_OK) err = esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);
    if (err != ESP_OK) {
        esp_wifi_stop();
        esp_wifi_deinit();
    }
    return err;
}

void tinyrt_station_stop(void)
{
    atomic_store(&running, false);
    atomic_store(&online, false);
    esp_wifi_stop();
    esp_wifi_deinit();
}

bool tinyrt_station_online(void)
{
    esp_netif_ip_info_t info;
    bool ready = atomic_load(&running) && esp_netif_is_netif_up(station) &&
                 esp_netif_get_ip_info(station, &info) == ESP_OK && info.ip.addr;
    atomic_store(&online, ready);
    return ready;
}

bool tinyrt_station_has_ip(void)
{
    return atomic_load(&online);
}
