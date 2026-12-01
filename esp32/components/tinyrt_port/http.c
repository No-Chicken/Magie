#include "tinyrt_port_network.h"
#include "net_buf.h"
#include "net_session.h"
#include "tinyrt_runtime.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "http_parser.h"
#include "lwip/sockets.h"
#include <pthread.h>
#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <strings.h>

static const char *TAG = "app_http";

/* Level 9 句柄式 HTTP(S)。工作任务持有连接；正文经 PSRAM 环形缓冲流给应用，
 * 环满时工作任务暂停读取（背压），所以正文总量不受缓冲大小限制。 */
#define HTTP_RX_BYTES (32u * 1024u)
#define HTTP_TX_BYTES (16u * 1024u)
#define HTTP_IO_CHUNK 2048u
#define HTTP_RESPONSE_HEADERS 2048u

typedef struct {
    char url[TINYRT_HTTP_URL_MAX_BYTES + 1];
    char headers[TINYRT_HTTP_HEADERS_MAX_BYTES + 1];
    uint32_t method;
    bool stream_body;
    uint32_t declared_len;
    uint8_t *payload;
    uint32_t payload_len;
    uint32_t total_ms, idle_ms, generation;
    int64_t last_rx_us;
    net_ring_t rx, tx;
    bool tx_done;
    char response_headers[HTTP_RESPONSE_HEADERS];
    uint32_t response_used;
    int32_t status;
    bool headers_ready, eof, failed;
    atomic_bool cancelled;
    int socket;
    TaskHandle_t task;
    int32_t handle;
    bool app_closed, worker_done;
    union {
        uint8_t io[HTTP_IO_CHUNK];
        char location[TINYRT_HTTP_URL_MAX_BYTES + 1];
    };
} http_conn_t;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static http_conn_t *slots[TINYRT_HTTP_MAX_HANDLES + 1];

static bool valid_url(const char *url, size_t length)
{
    size_t prefix = 0;
    if (!url || length > TINYRT_HTTP_URL_MAX_BYTES) return false;
    if (length > 8 && !strncasecmp(url, "https://", 8)) prefix = 8;
    else if (length > 7 && !strncasecmp(url, "http://", 7)) prefix = 7;
    else return false;
    for (size_t i = prefix; i < length; ++i) {
        unsigned char c = url[i];
        if (c <= 32 || c >= 127 || c == '\\' || c == '#') return false;
    }
    struct http_parser_url parsed;
    http_parser_url_init(&parsed);
    return !http_parser_parse_url(url, length, 0, &parsed) &&
           (parsed.field_set & (1 << UF_HOST)) && !(parsed.field_set & (1 << UF_USERINFO));
}

static void free_conn(http_conn_t *c)
{
    net_ring_free(&c->rx);
    net_ring_free(&c->tx);
    free(c->payload);
    free(c);
}

/* 应用关闭和工作任务结束都发生后才释放。调用方持锁。 */
static void release_locked(http_conn_t *c)
{
    if (c->app_closed && c->worker_done) {
        slots[c->handle] = NULL;
        free_conn(c);
    }
}

/* 只保留最终响应的头：每次 fetch_headers 前清空。 */
static esp_err_t on_event(esp_http_client_event_t *event)
{
    http_conn_t *c = event->user_data;
    if (event->event_id == HTTP_EVENT_ON_CONNECTED || event->event_id == HTTP_EVENT_DISCONNECTED) {
        pthread_mutex_lock(&lock);
        c->socket = event->event_id == HTTP_EVENT_ON_CONNECTED ? esp_http_client_get_socket(event->client) : -1;
        if (c->socket >= 0 && atomic_load(&c->cancelled)) shutdown(c->socket, SHUT_RDWR);
        pthread_mutex_unlock(&lock);
        return ESP_OK;
    }
    if (event->event_id == HTTP_EVENT_ON_DATA) {
        const uint8_t *data = event->data;
        uint32_t left = event->data_len;
        while (left && !atomic_load(&c->cancelled)) {
            pthread_mutex_lock(&lock);
            uint32_t n = net_ring_write(&c->rx, data, left);
            pthread_mutex_unlock(&lock);
            data += n;
            left -= n;
            if (left) ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(50));
        }
        c->last_rx_us = esp_timer_get_time();
        return ESP_OK;
    }
    if (event->event_id != HTTP_EVENT_ON_HEADER || !event->header_key || !event->header_value) return ESP_OK;
    size_t key = strlen(event->header_key), value = strlen(event->header_value);
    pthread_mutex_lock(&lock);
    if (!c->headers_ready && !strcasecmp(event->header_key, "Location")) {
        if (value < sizeof(c->location)) memcpy(c->location, event->header_value, value + 1);
        else c->location[0] = '\0';
    }
    if (c->response_used + key + value + 2 <= sizeof(c->response_headers)) {
        memcpy(c->response_headers + c->response_used, event->header_key, key + 1);
        c->response_used += key + 1;
        memcpy(c->response_headers + c->response_used, event->header_value, value + 1);
        c->response_used += value + 1;
    }
    pthread_mutex_unlock(&lock);
    return ESP_OK;
}

static void timeout_socket(void *context)
{
    http_conn_t *c = context;
    atomic_store(&c->cancelled, true);
    pthread_mutex_lock(&lock);
    if (c->socket >= 0) shutdown(c->socket, SHUT_RDWR);
    pthread_mutex_unlock(&lock);
}

static esp_http_client_method_t client_method(uint32_t method)
{
    switch (method) {
    case TINYRT_HTTP_POST: return HTTP_METHOD_POST;
    case TINYRT_HTTP_PUT: return HTTP_METHOD_PUT;
    case TINYRT_HTTP_DELETE: return HTTP_METHOD_DELETE;
    case TINYRT_HTTP_PATCH: return HTTP_METHOD_PATCH;
    case TINYRT_HTTP_HEAD: return HTTP_METHOD_HEAD;
    default: return HTTP_METHOD_GET;
    }
}

/* 运行时已校验为 "Name: value\r\n" 行；这里就地切分。 */
static bool apply_headers(esp_http_client_handle_t client, char *h, bool original_origin)
{
    while (*h) {
        char *end = strstr(h, "\r\n");
        if (!end) return false;
        *end = '\0';
        char *colon = strchr(h, ':');
        if (!colon || colon == h) return false;
        *colon = '\0';
        char *value = colon + 1;
        while (*value == ' ' || *value == '\t') ++value;
        /* 跨源后只继承表示格式，凭据、设备标识及其他应用头只发给原站。 */
        bool forward = original_origin || !strcasecmp(h, "Accept") || !strcasecmp(h, "Content-Type");
        esp_err_t err = forward ? esp_http_client_set_header(client, h, value) : ESP_OK;
        *colon = ':';
        *end = '\r';
        if (err != ESP_OK) return false;
        h = end + 2;
    }
    return true;
}

static bool write_all(http_conn_t *c, esp_http_client_handle_t client, const void *data, uint32_t length)
{
    uint32_t sent = 0;
    while (sent < length && !atomic_load(&c->cancelled)) {
        int n = esp_http_client_write(client, (const char *)data + sent, length - sent);
        if (n <= 0) return false;
        sent += n;
    }
    return sent == length;
}

/* 流式上传：定长直接写，未知长度按分块编码。应用写满时本任务等待。 */
static bool send_stream(http_conn_t *c, esp_http_client_handle_t client)
{
    bool chunked = c->declared_len == 0;
    uint32_t sent = 0;
    int64_t idle_deadline = esp_timer_get_time() + (int64_t)c->idle_ms * 1000;
    while (!atomic_load(&c->cancelled)) {
        pthread_mutex_lock(&lock);
        uint32_t n = net_ring_read(&c->tx, c->io, sizeof(c->io));
        bool done = c->tx_done && !c->tx.used;
        pthread_mutex_unlock(&lock);
        if (n) {
            if (!chunked && sent + n > c->declared_len) return false;
            char frame[16];
            int framed = chunked ? snprintf(frame, sizeof(frame), "%" PRIx32 "\r\n", n) : 0;
            if ((framed && !write_all(c, client, frame, framed)) || !write_all(c, client, c->io, n) ||
                (chunked && !write_all(c, client, "\r\n", 2))) return false;
            sent += n;
            idle_deadline = esp_timer_get_time() + (int64_t)c->idle_ms * 1000;
            continue;
        }
        if (done) return chunked ? write_all(c, client, "0\r\n\r\n", 5) : sent == c->declared_len;
        if (esp_timer_get_time() > idle_deadline) return false;
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(20));
    }
    return false;
}

static void receive_body(http_conn_t *c, esp_http_client_handle_t client)
{
    bool head = (c->method & TINYRT_HTTP_METHOD_MASK) == TINYRT_HTTP_HEAD;
    c->last_rx_us = esp_timer_get_time();
    /* read 会等缓冲填满；正文在解析回调里立即入环，包括 fetch_headers 读到的首段。 */
    while (!head && !atomic_load(&c->cancelled) && !esp_http_client_is_complete_data_received(client)) {
        int64_t left = c->last_rx_us + (int64_t)c->idle_ms * 1000 - esp_timer_get_time();
        if (left <= 0) break;
        esp_http_client_set_timeout_ms(client, (int)((left + 999) / 1000));
        int n = esp_http_client_read(client, (char *)c->io, sizeof(c->io));
        if (n <= 0 && n != -ESP_ERR_HTTP_EAGAIN) break;
    }
    pthread_mutex_lock(&lock);
    c->eof = head || esp_http_client_is_complete_data_received(client);
    pthread_mutex_unlock(&lock);
}

static bool is_redirect(int code)
{
    return code == 301 || code == 302 || code == 303 || code == 307 || code == 308;
}

/* 去掉路径里的 "." 和 ".." 段；查询串原样保留。 */
static void normalize_path(char *path)
{
    char *in = path, *out = path;
    while (*in == '/') {
        char *end = in + 1 + strcspn(in + 1, "/?");
        size_t n = end - in;
        if ((n == 2 && in[1] == '.') || (n == 3 && !memcmp(in, "/..", 3))) {
            if (n == 3) {
                while (out > path && out[-1] != '/') --out;
                if (out > path) --out;
            }
            if (*end != '/') *out++ = '/';
        } else {
            memmove(out, in, n);
            out += n;
        }
        in = end;
    }
    memmove(out, in, strlen(in) + 1);
}

static bool redirect_url(http_conn_t *c, bool *original_origin)
{
    const char *base = c->url;
    char *ref = c->location;
    if (!*ref) return false;
    ref[strcspn(ref, "#")] = '\0';
    const char *authority = strstr(base, "://") + 3;
    const char *path = authority + strcspn(authority, "/?");
    const char *query = path + strcspn(path, "?");
    size_t prefix;
    const char *separator = "";
    if (ref[strcspn(ref, ":/?")] == ':') prefix = 0;
    else if (!strncmp(ref, "//", 2)) prefix = authority - base - 2;
    else if (*ref == '/') prefix = path - base;
    else if (*ref == '?') prefix = query - base;
    else if (!*ref) prefix = strlen(base);
    else {
        const char *dir = query;
        while (dir > path && dir[-1] != '/') --dir;
        prefix = dir - base;
        if (dir == path) separator = "/";
    }
    size_t length = prefix + strlen(separator) + strlen(ref);
    if (length > TINYRT_HTTP_URL_MAX_BYTES) return false;
    char *target = net_alloc(length + 1);
    if (!target) return false;
    snprintf(target, length + 1, "%.*s%s%s", (int)prefix, base, separator, ref);

    bool ok = valid_url(target, length);
    bool tls = !strncasecmp(base, "https://", 8);
    bool next_tls = !strncasecmp(target, "https://", 8);
    if (ok && (!tls || next_tls)) {
        struct http_parser_url a, b;
        http_parser_parse_url(base, strlen(base), 0, &a);
        http_parser_parse_url(target, length, 0, &b);
        uint16_t port = a.field_set & (1 << UF_PORT) ? a.port : (tls ? 443 : 80);
        uint16_t next_port = b.field_set & (1 << UF_PORT) ? b.port : (next_tls ? 443 : 80);
        *original_origin = *original_origin && tls == next_tls && port == next_port &&
            a.field_data[UF_HOST].len == b.field_data[UF_HOST].len &&
            !strncasecmp(base + a.field_data[UF_HOST].off, target + b.field_data[UF_HOST].off,
                         a.field_data[UF_HOST].len);
        if (b.field_set & (1 << UF_PATH)) normalize_path(target + b.field_data[UF_PATH].off);
        strcpy(c->url, target);
    } else ok = false;
    free(target);
    return ok;
}

static void run(http_conn_t *c)
{
    esp_http_client_config_t config = {
        .url = c->url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = (int)c->idle_ms,
        .disable_auto_redirect = true,
        .max_authorization_retries = -1,
        .buffer_size = 4096,
        .buffer_size_tx = TINYRT_HTTP_HEADERS_MAX_BYTES + 512,
        .event_handler = on_event,
        .user_data = c,
    };
    uint32_t method = c->method & TINYRT_HTTP_METHOD_MASK;
    esp_timer_handle_t timer = NULL;
    esp_timer_create_args_t args = {.callback = timeout_socket, .arg = c, .name = "app_http"};
    bool ready = !c->total_ms || (esp_timer_create(&args, &timer) == ESP_OK &&
                                 esp_timer_start_once(timer, (uint64_t)c->total_ms * 1000) == ESP_OK);
    bool original_origin = true;
    bool stream_body = c->stream_body;
    uint32_t payload_len = c->payload_len;
    esp_http_client_handle_t client = NULL;
    for (unsigned redirects = 0; ready && !atomic_load(&c->cancelled); ++redirects) {
        config.method = client_method(method);
        client = esp_http_client_init(&config);
        if (!client || !apply_headers(client, c->headers, original_origin)) break;
        int write_len = stream_body ? (c->declared_len ? (int)c->declared_len : -1) : (int)payload_len;
        if (esp_http_client_open(client, write_len) != ESP_OK) break;
        pthread_mutex_lock(&lock);
        c->response_used = 0;
        pthread_mutex_unlock(&lock);
        bool sent = stream_body ? send_stream(c, client) : write_all(c, client, c->payload, payload_len);
        if (!sent || atomic_load(&c->cancelled)) break;
        c->location[0] = '\0';
        int64_t length = esp_http_client_fetch_headers(client);
        int code = esp_http_client_get_status_code(client);
        if (length < 0 || code <= 0) break;
        bool to_get = (code == 303 && method != TINYRT_HTTP_HEAD) ||
                      ((code == 301 || code == 302) && method == TINYRT_HTTP_POST);
        if (is_redirect(code) && redirects < 5 && (!stream_body || to_get)) {
            if (!redirect_url(c, &original_origin)) break;
            if (to_get) {
                method = TINYRT_HTTP_GET;
                payload_len = 0;
                stream_body = false;
            }
            pthread_mutex_lock(&lock);
            c->socket = -1;
            c->rx.head = c->rx.used = 0;
            pthread_mutex_unlock(&lock);
            esp_http_client_cleanup(client);
            client = NULL;
            continue;
        }
        pthread_mutex_lock(&lock);
        c->status = code;
        c->headers_ready = true;
        pthread_mutex_unlock(&lock);
        receive_body(c, client);
        break;
    }
    if (timer) {
        esp_timer_stop_blocking(timer, portMAX_DELAY);
        esp_timer_delete(timer);
    }
    pthread_mutex_lock(&lock);
    c->socket = -1;
    pthread_mutex_unlock(&lock);
    if (client) esp_http_client_cleanup(client);
}

static void worker(void *context)
{
    http_conn_t *c = context;
    uint32_t wait = c->idle_ms > 15000 ? c->idle_ms : 15000;
    if (net_session_wait_online(c->generation, &c->cancelled, wait)) run(c);
    pthread_mutex_lock(&lock);
    if (!c->headers_ready) {
        c->status = -1;
        c->rx.head = c->rx.used = 0;
    }
    if (!c->eof) c->failed = true;
    c->headers_ready = true;
    c->worker_done = true;
    release_locked(c);
    pthread_mutex_unlock(&lock);
    vTaskDelete(NULL);
}

int32_t tinyrt_port_http_request(uint32_t method, const char *url, uint32_t url_len,
                                 const char *headers, uint32_t headers_len,
                                 const void *body, uint32_t body_len, uint32_t total_ms, uint32_t idle_ms)
{
    bool stream = (method & TINYRT_HTTP_STREAM_BODY) != 0;
    if ((method & TINYRT_HTTP_METHOD_MASK) > TINYRT_HTTP_HEAD || !valid_url(url, url_len) ||
        headers_len > TINYRT_HTTP_HEADERS_MAX_BYTES || (headers_len && !headers) ||
        (!stream && (body_len > TINYRT_HTTP_BODY_MAX_BYTES || (body_len && !body))) ||
        (stream && body_len > INT32_MAX) || !idle_ms) return -1;
    if (!net_session_configured()) return -2;
    pthread_mutex_lock(&lock);
    int32_t handle = 0;
    for (int32_t h = 1; h <= (int32_t)TINYRT_HTTP_MAX_HANDLES && !handle; ++h)
        if (!slots[h]) handle = h;
    if (!handle) {
        pthread_mutex_unlock(&lock);
        return 0;
    }
    http_conn_t *c = net_alloc(sizeof(*c));
    if (!c) {
        pthread_mutex_unlock(&lock);
        return -2;
    }
    c->handle = handle;
    if (net_ring_init(&c->rx, HTTP_RX_BYTES) || (stream && net_ring_init(&c->tx, HTTP_TX_BYTES)) ||
        (!stream && body_len && !(c->payload = net_alloc(body_len)))) {
        free_conn(c);
        pthread_mutex_unlock(&lock);
        return -2;
    }
    memcpy(c->url, url, url_len);
    if (headers_len) memcpy(c->headers, headers, headers_len);
    if (!stream && body_len) memcpy(c->payload, body, body_len);
    c->payload_len = stream ? 0 : body_len;
    c->declared_len = stream ? body_len : 0;
    c->stream_body = stream;
    c->tx_done = !stream;
    c->method = method;
    c->total_ms = total_ms;
    c->idle_ms = idle_ms;
    c->status = TINYRT_NET_PENDING;
    c->socket = -1;
    atomic_init(&c->cancelled, false);
    c->generation = net_session_generation();

    if (xTaskCreate(worker, "app_http", 8192, c, 3, &c->task) == pdPASS) slots[handle] = c;
    else handle = -2;
    pthread_mutex_unlock(&lock);
    if (handle <= 0) {
        free_conn(c);
        if (handle < 0) ESP_LOGW(TAG, "worker start failed");
    }
    return handle;
}

static http_conn_t *slot(int32_t handle)
{
    http_conn_t *c = handle > 0 && handle <= (int32_t)TINYRT_HTTP_MAX_HANDLES ? slots[handle] : NULL;
    return c && !c->app_closed ? c : NULL;
}

int32_t tinyrt_port_http_write(int32_t handle, const void *data, uint32_t length)
{
    pthread_mutex_lock(&lock);
    http_conn_t *c = slot(handle);
    int32_t rc = -1;
    if (c && c->stream_body && !c->tx_done && !c->worker_done && (!length || data)) {
        if (!length) c->tx_done = true, rc = 0;
        else rc = (int32_t)net_ring_write(&c->tx, data, length);
        xTaskNotifyGive(c->task);
    }
    pthread_mutex_unlock(&lock);
    return rc;
}

int32_t tinyrt_port_http_status(int32_t handle)
{
    pthread_mutex_lock(&lock);
    http_conn_t *c = slot(handle);
    int32_t rc = c ? c->status : -1;
    pthread_mutex_unlock(&lock);
    return rc;
}

int32_t tinyrt_port_http_read(int32_t handle, void *dst, uint32_t capacity)
{
    pthread_mutex_lock(&lock);
    http_conn_t *c = slot(handle);
    int32_t rc = -1;
    if (c && dst && capacity && !c->headers_ready) rc = TINYRT_NET_PENDING;
    else if (c && dst && capacity) {
        uint32_t n = net_ring_read(&c->rx, dst, capacity);
        if (n) {
            rc = (int32_t)n;
            if (!c->worker_done) xTaskNotifyGive(c->task);
        } else rc = c->eof ? 0 : (c->failed ? -1 : TINYRT_NET_PENDING);
    }
    pthread_mutex_unlock(&lock);
    return rc;
}

int32_t tinyrt_port_http_header(int32_t handle, const char *name, uint32_t name_len,
                                void *dst, uint32_t capacity)
{
    pthread_mutex_lock(&lock);
    http_conn_t *c = slot(handle);
    int32_t rc = -1;
    if (c && !c->headers_ready) rc = TINYRT_NET_PENDING;
    else if (c) {
        rc = -2;
        for (uint32_t i = 0; i < c->response_used;) {
            const char *key = c->response_headers + i;
            size_t key_len = strlen(key);
            const char *value = key + key_len + 1;
            size_t value_len = strlen(value);
            if (key_len == name_len && !strncasecmp(key, name, name_len)) {
                if (value_len > capacity) rc = TINYRT_NET_SHORT_BUFFER;
                else {
                    memcpy(dst, value, value_len);
                    rc = (int32_t)value_len;
                }
                break;
            }
            i += key_len + value_len + 2;
        }
    }
    pthread_mutex_unlock(&lock);
    return rc;
}

void tinyrt_port_http_close(int32_t handle)
{
    pthread_mutex_lock(&lock);
    http_conn_t *c = slot(handle);
    if (c) {
        c->app_closed = true;
        atomic_store(&c->cancelled, true);
        if (!c->worker_done) {
            if (c->socket >= 0) shutdown(c->socket, SHUT_RDWR);
            xTaskNotifyGive(c->task);
        }
        release_locked(c);
    }
    pthread_mutex_unlock(&lock);
}

void tinyrt_port_http_close_all(void)
{
    for (int32_t h = 1; h <= (int32_t)TINYRT_HTTP_MAX_HANDLES; ++h) tinyrt_port_http_close(h);
}

bool tinyrt_port_http_busy(void)
{
    pthread_mutex_lock(&lock);
    bool busy = false;
    for (int32_t h = 1; h <= (int32_t)TINYRT_HTTP_MAX_HANDLES; ++h) busy |= slot(h) != NULL;
    pthread_mutex_unlock(&lock);
    return busy;
}
