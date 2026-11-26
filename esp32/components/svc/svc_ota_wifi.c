#include "svc_ota_transport.h"
#include "svc_transfer_internal.h"
#include "svc_wifi.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "psa/crypto.h"
#include "sdkconfig.h"
#include <stdatomic.h>
#include <string.h>
#include <unistd.h>

#if !CONFIG_SECURE_SIGNED_ON_UPDATE
#error "Wi-Fi OTA requires signed image verification on update"
#endif

#define OTA_PORT 3232
#define POLL_MS 200
#define HEADER_SIZE 72
#define MANIFEST_SIZE 40
#define DIGEST_SIZE 32
#define BLOCK_SIZE 4096
static const char *TAG = "ota_wifi";
static portMUX_TYPE s_guard = portMUX_INITIALIZER_UNLOCKED;
static svc_ota_wifi_offer_t s_offer;
static esp_err_t s_offer_error;
static atomic_bool s_run;
/* start/stop 由 svc_ota 生命周期锁串行调用。 */
static SemaphoreHandle_t s_done;
static bool s_join;

static void publish(const char *ip, const uint8_t *key)
{
    svc_ota_wifi_offer_t offer = {0};
    if (ip) {
        strlcpy(offer.ipv4, ip, sizeof(offer.ipv4));
        memcpy(offer.key, key, sizeof(offer.key));
    }
    portENTER_CRITICAL(&s_guard);
    s_offer = offer;
    s_offer_error = ESP_OK;
    portEXIT_CRITICAL(&s_guard);
}

esp_err_t svc_ota_wifi_offer(svc_ota_wifi_offer_t *out)
{
    portENTER_CRITICAL(&s_guard);
    *out = s_offer;
    esp_err_t err = out->ipv4[0] ? ESP_OK : s_offer_error ? s_offer_error : ESP_ERR_NOT_FINISHED;
    portEXIT_CRITICAL(&s_guard);
    return err;
}

static int readable(int fd)
{
    fd_set fds;
    FD_ZERO(&fds);
    FD_SET(fd, &fds);
    struct timeval timeout = {.tv_usec = POLL_MS * 1000};
    return select(fd + 1, &fds, NULL, NULL, &timeout);
}

static bool read_exact(int fd, uint8_t *out, size_t remaining, int64_t timeout_us)
{
    int64_t deadline = esp_timer_get_time() + timeout_us;
    while (remaining && atomic_load(&s_run) && esp_timer_get_time() < deadline) {
        int ready = readable(fd);
        if (ready < 0) return false;
        if (!ready) continue;
        ssize_t n = recv(fd, out, remaining, 0);
        if (n <= 0) return false;
        out += n;
        remaining -= (size_t)n;
    }
    return remaining == 0;
}

static bool reply(int fd, esp_err_t status, const uint8_t *receipt)
{
    uint32_t word = htonl((uint32_t)status);
    uint8_t bytes[4 + DIGEST_SIZE];
    memcpy(bytes, &word, sizeof(word));
    size_t length = sizeof(word), sent = 0;
    if (receipt) {
        memcpy(bytes + length, receipt, DIGEST_SIZE);
        length += DIGEST_SIZE;
    }
    while (sent < length) {
        ssize_t n = send(fd, bytes + sent, length - sent, 0);
        if (n <= 0) return false;
        sent += (size_t)n;
    }
    return true;
}

/* 只在授权且取得接收权后消费这次窗口。头部先验 HMAC，再开始擦写。 */
static bool receive_image(int fd, psa_key_id_t key)
{
    uint8_t header[HEADER_SIZE];
    if (!read_exact(fd, header, sizeof(header), 3000000)) return false;
    psa_algorithm_t mac = PSA_ALG_HMAC(PSA_ALG_SHA_256);
    if (memcmp(header, "EEW1", 4) ||
        psa_mac_verify(key, mac, header, MANIFEST_SIZE, header + MANIFEST_SIZE, DIGEST_SIZE) != PSA_SUCCESS) {
        reply(fd, ESP_ERR_INVALID_ARG, NULL);
        return false;
    }
    uint32_t size_be, session = 0;
    memcpy(&size_be, header + 4, sizeof(size_be));
    uint32_t total = ntohl(size_be);
    uint8_t *block = heap_caps_malloc(BLOCK_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!block) {
        reply(fd, ESP_ERR_NO_MEM, NULL);
        return false;
    }
    esp_err_t err = svc_transfer_begin(SVC_TRANSFER_WIFI, BLE_OTA_TARGET_APP, total, &session);
    bool acknowledged = reply(fd, err, NULL);
    if (err != ESP_OK) {
        heap_caps_free(block);
        return false;
    }
    publish(NULL, NULL);
    uint8_t digest[DIGEST_SIZE], receipt[DIGEST_SIZE];
    psa_hash_operation_t hash = PSA_HASH_OPERATION_INIT;
    if (!acknowledged) err = ESP_ERR_TIMEOUT;
    if (err == ESP_OK && psa_hash_setup(&hash, PSA_ALG_SHA_256) != PSA_SUCCESS) err = ESP_FAIL;
    uint32_t offset = 0;
    while (err == ESP_OK && offset < total) {
        size_t n = total - offset < BLOCK_SIZE ? total - offset : BLOCK_SIZE;
        if (!read_exact(fd, block, n, 45000000)) err = ESP_ERR_TIMEOUT;
        else if (psa_hash_update(&hash, block, n) != PSA_SUCCESS) err = ESP_FAIL;
        else err = svc_transfer_write(SVC_TRANSFER_WIFI, session, offset, block, n);
        offset += n;
    }
    heap_caps_free(block);
    size_t length = 0;
    if (err == ESP_OK && (psa_hash_finish(&hash, digest, sizeof(digest), &length) != PSA_SUCCESS ||
        length != DIGEST_SIZE || memcmp(digest, header + 8, DIGEST_SIZE))) err = ESP_ERR_INVALID_CRC;
    psa_hash_abort(&hash);
    if (err == ESP_OK) {
        /* 回执绑定本次窗口和同一个镜像；主机区分设备完成回执与普通 TCP 响应。 */
        memcpy(header, "EEOK", 4);
        if (psa_mac_compute(key, mac, header, MANIFEST_SIZE, receipt, sizeof(receipt), &length)
            != PSA_SUCCESS || length != sizeof(receipt)) err = ESP_FAIL;
    }
    if (err == ESP_OK) err = svc_transfer_finish(SVC_TRANSFER_WIFI, session);
    if (err != ESP_OK) svc_transfer_abort(SVC_TRANSFER_WIFI, session);
    /* send 成功仅代表进入 TCP 缓冲。等主机读完并关闭再释放 Wi-Fi 射频。 */
    if (reply(fd, err, err == ESP_OK ? receipt : NULL)) {
        uint8_t ignored;
        read_exact(fd, &ignored, 1, 2000000);
    }
    return true;
}

static int listen_on(const char *ip)
{
    struct sockaddr_in address = {.sin_family = AF_INET, .sin_port = htons(OTA_PORT)};
    if (inet_pton(AF_INET, ip, &address.sin_addr) != 1) return -1;
    int fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd < 0) return -1;
    int reuse = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    if (bind(fd, (struct sockaddr *)&address, sizeof(address)) == 0 && listen(fd, 1) == 0) return fd;
    close(fd);
    return -1;
}

static esp_err_t serve(psa_key_id_t key, const uint8_t *raw_key)
{
    int server = -1;
    char bound[16] = "";
    esp_err_t err = ESP_OK;
    int64_t deadline = esp_timer_get_time() + 30000000;
    while (atomic_load(&s_run)) {
        char current[16] = "";
        if (svc_wifi_ipv4(current, sizeof(current)) != ESP_OK) current[0] = 0;
        if (server >= 0 && strcmp(current, bound)) {
            close(server);
            server = -1;
            deadline = esp_timer_get_time() + 30000000;
            publish(NULL, NULL);
        }
        if (server < 0) {
            if (!current[0] || (server = listen_on(current)) < 0) {
                if (esp_timer_get_time() >= deadline) {err = ESP_ERR_TIMEOUT; break;}
                vTaskDelay(pdMS_TO_TICKS(POLL_MS));
                continue;
            }
            strlcpy(bound, current, sizeof(bound));
            publish(bound, raw_key);
        }
        int ready = readable(server);
        if (ready < 0) {err = ESP_FAIL; break;}
        if (!ready) continue;
        int fd = accept(server, NULL, NULL);
        if (fd < 0) continue;
        struct timeval timeout = {.tv_sec = 1};
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
        bool consumed = receive_image(fd, key);
        close(fd);
        if (consumed) break;
    }
    if (server >= 0) close(server);
    publish(NULL, NULL);
    return err;
}

static void worker(void *unused)
{
    (void)unused;
    esp_err_t err = svc_wifi_acquire();
    if (err == ESP_OK) {
        uint8_t raw_key[sizeof(s_offer.key)];
        esp_fill_random(raw_key, sizeof(raw_key));
        psa_key_attributes_t attrs = PSA_KEY_ATTRIBUTES_INIT;
        psa_set_key_usage_flags(&attrs, PSA_KEY_USAGE_VERIFY_MESSAGE | PSA_KEY_USAGE_SIGN_MESSAGE);
        psa_set_key_algorithm(&attrs, PSA_ALG_HMAC(PSA_ALG_SHA_256));
        psa_set_key_type(&attrs, PSA_KEY_TYPE_HMAC);
        psa_key_id_t key = 0;
        if (psa_crypto_init() == PSA_SUCCESS && psa_import_key(&attrs, raw_key, sizeof(raw_key), &key) == PSA_SUCCESS) {
            err = serve(key, raw_key);
            psa_destroy_key(key);
        } else err = ESP_FAIL;
        psa_reset_key_attributes(&attrs);
        svc_wifi_release();
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Wi-Fi OTA unavailable: %s", esp_err_to_name(err));
        portENTER_CRITICAL(&s_guard);
        s_offer_error = err;
        portEXIT_CRITICAL(&s_guard);
    }
    xSemaphoreGive(s_done);
    vTaskDelete(NULL);
}

esp_err_t svc_ota_wifi_start(void)
{
    if (s_join) return ESP_ERR_INVALID_STATE;
    publish(NULL, NULL);
    if (!s_done) s_done = xSemaphoreCreateBinary();
    if (!s_done) return ESP_ERR_NO_MEM;
    atomic_store(&s_run, true);
    /* 栈留在内部 RAM 以便 Flash 验签；联网和 DHCP 都在后台。 */
    s_join = xTaskCreate(worker, "ota_wifi", 12288, NULL, 3, NULL) == pdPASS;
    return s_join ? ESP_OK : ESP_ERR_NO_MEM;
}

void svc_ota_wifi_stop(void)
{
    if (!s_join) return;
    atomic_store(&s_run, false);
    xSemaphoreTake(s_done, portMAX_DELAY);
    s_join = false;
}
