#include "tinyrt_port_network.h"
#include "wifi_station.h"
#include "tinyrt_runtime.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "http_parser.h"
#include "mbedtls/platform_util.h"
#include "lwip/sockets.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

/* Wasm 回调有时间预算。URL 在回调内复制，射频、DNS、TLS 和响应均由工作任务持有。 */
typedef struct {
    char url[TINYRT_HTTPS_URL_MAX_BYTES + 1];
    uint8_t body[TINYRT_HTTPS_BODY_MAX_BYTES];
    int32_t result;
    int socket;
    atomic_bool cancelled;
    bool finished;
} https_request_t;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static https_request_t *active;
/* 同一时刻只运行一个 Guest。运行时在其退出、异常及销毁时调用 wifi_reset。 */
static tinyrt_station_profile_t session_profile;

static bool valid_url(const char *url, size_t length)
{
    if (!url || length <= 8 || length > TINYRT_HTTPS_URL_MAX_BYTES ||
        memcmp(url, "https://", 8)) return false;
    for (size_t i = 8; i < length; ++i) {
        unsigned char c = url[i];
        if (c <= 32 || c >= 127 || c == '\\' || c == '#') return false;
    }
    struct http_parser_url parsed;
    http_parser_url_init(&parsed);
    return !http_parser_parse_url(url, length, 0, &parsed) &&
           (parsed.field_set & (1 << UF_HOST)) && !(parsed.field_set & (1 << UF_USERINFO));
}

/* 慢速响应也受总时限约束。关闭读写唤醒客户端，套接字仍由其负责释放。 */
static void timeout_socket(void *context)
{
    https_request_t *r = context;
    pthread_mutex_lock(&lock);
    if (r->socket >= 0) shutdown(r->socket, SHUT_RDWR);
    pthread_mutex_unlock(&lock);
}

static int32_t read_body(https_request_t *r, esp_http_client_handle_t client)
{
    int64_t expected = esp_http_client_fetch_headers(client);
    int code = esp_http_client_get_status_code(client);
    if (expected < 0 || expected > sizeof(r->body) || code < 200 || code >= 300) return -1;

    size_t used = 0;
    while (!atomic_load(&r->cancelled)) {
        char extra;
        size_t room = sizeof(r->body) - used;
        char *out = room ? (char *)r->body + used : &extra;
        int count = esp_http_client_read(client, out, room ? room : 1);
        if (count < 0 || (size_t)count > room) return -1;
        if (!count) return esp_http_client_is_complete_data_received(client) ? (int32_t)used : -1;
        used += count;
    }
    return -1;
}

static int32_t download(https_request_t *r)
{
    esp_http_client_config_t config = {
        .url = r->url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .transport_type = HTTP_TRANSPORT_OVER_SSL,
        .timeout_ms = 5000,
        .disable_auto_redirect = true,
        .max_authorization_retries = -1,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) return -1;
    esp_timer_create_args_t args = {.callback = timeout_socket, .arg = r, .name = "https_read"};
    esp_timer_handle_t timer = NULL;
    int32_t result = -1;
    if (esp_timer_create(&args, &timer) == ESP_OK &&
        !atomic_load(&r->cancelled) && esp_http_client_open(client, 0) == ESP_OK) {
        pthread_mutex_lock(&lock);
        r->socket = esp_http_client_get_socket(client);
        pthread_mutex_unlock(&lock);
        if (r->socket >= 0 && !atomic_load(&r->cancelled) &&
            esp_timer_start_once(timer, 15000000) == ESP_OK)
            result = read_body(r, client);
    }
    if (timer) {
        esp_timer_stop_blocking(timer, portMAX_DELAY);
        esp_timer_delete(timer);
    }
    pthread_mutex_lock(&lock);
    r->socket = -1;
    pthread_mutex_unlock(&lock);
    esp_http_client_cleanup(client);
    return result;
}

static void worker(void *context)
{
    https_request_t *r = context;
    int32_t result = -1;
    tinyrt_station_profile_t profile = {0};
    pthread_mutex_lock(&lock);
    if (!atomic_load(&r->cancelled)) profile = session_profile;
    pthread_mutex_unlock(&lock);
    bool started = profile.ssid[0] && tinyrt_station_start(&profile) == ESP_OK;
    mbedtls_platform_zeroize(&profile, sizeof(profile));
    if (started) {
        int64_t deadline = esp_timer_get_time() + 15000000;
        while (!atomic_load(&r->cancelled) && esp_timer_get_time() < deadline) {
            if (tinyrt_station_online()) {
                result = download(r);
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        tinyrt_station_stop();
    }
    pthread_mutex_lock(&lock);
    if (atomic_load(&r->cancelled)) {
        active = NULL;
        free(r);
    } else {
        r->finished = true;
        r->result = result;
    }
    pthread_mutex_unlock(&lock);
    vTaskDelete(NULL);
}

int32_t tinyrt_port_https_get(const char *url, uint32_t length)
{
    if (!valid_url(url, length)) return -1;
    pthread_mutex_lock(&lock);
    int32_t rc = -2;
    if (!active && session_profile.ssid[0]) {
        https_request_t *r = calloc(1, sizeof(*r));
        if (r) {
            atomic_init(&r->cancelled, false);
            memcpy(r->url, url, length);
            r->socket = -1;
            if (xTaskCreate(worker, "app_https", 8192, r, 3, NULL) == pdPASS) {
                active = r;
                rc = 0;
            } else free(r);
        }
    }
    pthread_mutex_unlock(&lock);
    return rc;
}

int32_t tinyrt_port_https_read(void *dst, uint32_t capacity)
{
    pthread_mutex_lock(&lock);
    int32_t rc = -1;
    if (dst && active && !atomic_load(&active->cancelled)) {
        if (!active->finished) rc = TINYRT_HTTPS_PENDING;
        else if (active->result > (int32_t)capacity) rc = TINYRT_HTTPS_SHORT_BUFFER;
        else {
            rc = active->result;
            if (rc > 0) memcpy(dst, active->body, rc);
            free(active);
            active = NULL;
        }
    }
    pthread_mutex_unlock(&lock);
    return rc;
}

static void cancel_locked(void)
{
    if (active && active->finished) {
        free(active);
        active = NULL;
    } else if (active) {
        atomic_store(&active->cancelled, true);
        if (active->socket >= 0) shutdown(active->socket, SHUT_RDWR);
    }
}

void tinyrt_port_https_cancel(void)
{
    pthread_mutex_lock(&lock);
    cancel_locked();
    pthread_mutex_unlock(&lock);
}

void tinyrt_port_wifi_reset(void)
{
    pthread_mutex_lock(&lock);
    cancel_locked();
    mbedtls_platform_zeroize(&session_profile, sizeof(session_profile));
    pthread_mutex_unlock(&lock);
}

int32_t tinyrt_port_wifi_configure(const char *ssid, uint32_t ssid_len,
                                  const char *password, uint32_t password_len)
{
    if (!ssid_len && !password_len) {
        tinyrt_port_wifi_reset();
        return 0;
    }
    if (!ssid || !ssid_len || ssid_len > sizeof(session_profile.ssid) || memchr(ssid, 0, ssid_len))
        return -1;
    if (password_len && (!password || password_len < 8 ||
        password_len > sizeof(session_profile.password) || memchr(password, 0, password_len))) return -1;
    if (password_len == sizeof(session_profile.password)) {
        for (uint32_t i = 0; i < password_len; ++i)
            if (!strchr("0123456789abcdefABCDEF", password[i])) return -1;
    }
    pthread_mutex_lock(&lock);
    int32_t result = -2;
    if (!active || active->finished || atomic_load(&active->cancelled)) {
        mbedtls_platform_zeroize(&session_profile, sizeof(session_profile));
        memcpy(session_profile.ssid, ssid, ssid_len);
        if (password_len) memcpy(session_profile.password, password, password_len);
        result = 0;
    }
    pthread_mutex_unlock(&lock);
    return result;
}

int32_t tinyrt_port_wifi_status(void)
{
    pthread_mutex_lock(&lock);
    int32_t result = 0;
    if (session_profile.ssid[0]) {
        bool online = active && !atomic_load(&active->cancelled) && tinyrt_station_has_ip();
        result = online ? 2 : 1;
    }
    pthread_mutex_unlock(&lock);
    return result;
}
