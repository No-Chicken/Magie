#include "tinyrt_port_network.h"
#include "net_buf.h"
#include "net_session.h"
#include "tinyrt_runtime.h"
#include "esp_crt_bundle.h"
#include "esp_log.h"
#include "esp_websocket_client.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include <inttypes.h>
#include <pthread.h>
#include <stdatomic.h>

static const char *TAG = "app_ws";

/* 每条连接：接收队列超出上限时丢最旧的消息；发送队列满时 ws_send 返回 1。 */
#define WS_INBOX_MESSAGES 128u
#define WS_INBOX_BYTES (256u * 1024u)
#define WS_OUTBOX_MESSAGES 32u

typedef struct ws_msg {
    struct ws_msg *next;
    uint32_t type, length;
    uint8_t data[];
} ws_msg_t;

/* 运行时侧经 slots 访问；关闭后由连接自己的任务销毁客户端并释放实例。
 * 事件回调只在客户端存活期间访问实例。 */
typedef struct {
    char url[TINYRT_HTTP_URL_MAX_BYTES + 1];
    char headers[TINYRT_HTTP_HEADERS_MAX_BYTES + 1];
    uint32_t generation, timeout_ms;
    atomic_bool cancelled;
    atomic_int state;
    TaskHandle_t task;
    int32_t handle;
    QueueHandle_t outbox;
    ws_msg_t *head, *tail;
    uint32_t count, bytes;
    ws_msg_t *partial;
    uint32_t partial_type;
    bool partial_skip;
} ws_conn_t;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static ws_conn_t *slots[TINYRT_WS_MAX_HANDLES + 1];

static void push_locked(ws_conn_t *c, ws_msg_t *m)
{
    m->next = NULL;
    if (c->tail) c->tail->next = m;
    else c->head = m;
    c->tail = m;
    c->count++;
    c->bytes += m->length;
    while (c->count > WS_INBOX_MESSAGES || c->bytes > WS_INBOX_BYTES) {
        ws_msg_t *old = c->head;
        c->head = old->next;
        if (!c->head) c->tail = NULL;
        c->count--;
        c->bytes -= old->length;
        free(old);
    }
}

static void free_list(ws_msg_t *m)
{
    while (m) {
        ws_msg_t *next = m->next;
        free(m);
        m = next;
    }
}

/* 帧可能分多次事件到达（payload_offset），消息也可能分多帧（op_code 0 + fin）。 */
static void on_data(ws_conn_t *c, const esp_websocket_event_data_t *d)
{
    uint8_t op = d->op_code;
    if (op != 0 && op != TINYRT_WS_TEXT && op != TINYRT_WS_BINARY) return;
    pthread_mutex_lock(&lock);
    if (atomic_load(&c->cancelled)) {
        pthread_mutex_unlock(&lock);
        return;
    }
    if (op != 0 && d->payload_offset == 0) {
        free(c->partial);
        c->partial = NULL;
        c->partial_type = op;
        c->partial_skip = false;
    }
    if (c->partial_type && !c->partial_skip && d->data_len > 0) {
        uint32_t used = c->partial ? c->partial->length : 0;
        uint32_t need = used + (uint32_t)d->data_len;
        ws_msg_t *m = need <= TINYRT_WS_MESSAGE_MAX_BYTES ? net_realloc(c->partial, sizeof(*m) + need) : NULL;
        if (!m) {
            ESP_LOGW(TAG, "message dropped (%" PRIu32 " bytes)", need);
            free(c->partial);
            c->partial = NULL;
            c->partial_skip = true;
        } else {
            if (!c->partial) m->length = 0;
            memcpy(m->data + m->length, d->data_ptr, d->data_len);
            m->length = need;
            c->partial = m;
        }
    }
    bool frame_done = d->payload_offset + d->data_len >= d->payload_len;
    if (c->partial_type && frame_done && d->fin) {
        ws_msg_t *m = c->partial;
        if (!m && !c->partial_skip) {
            m = net_realloc(NULL, sizeof(*m));
            if (m) m->length = 0;
        }
        if (m && !c->partial_skip) {
            m->type = c->partial_type;
            push_locked(c, m);
        } else free(m);
        c->partial = NULL;
        c->partial_type = 0;
        c->partial_skip = false;
    }
    pthread_mutex_unlock(&lock);
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)base;
    ws_conn_t *c = arg;
    switch (id) {
    case WEBSOCKET_EVENT_CONNECTED:
        atomic_store(&c->state, TINYRT_NET_OPEN);
        break;
    case WEBSOCKET_EVENT_DATA:
        on_data(c, data);
        break;
    case WEBSOCKET_EVENT_DISCONNECTED:
    case WEBSOCKET_EVENT_CLOSED:
    case WEBSOCKET_EVENT_ERROR:
        atomic_store(&c->state, TINYRT_NET_CLOSED);
        xTaskNotifyGive(c->task);
        break;
    default:
        break;
    }
}

static esp_websocket_client_handle_t open_client(ws_conn_t *c)
{
    esp_websocket_client_config_t config = {
        .uri = c->url,
        .headers = c->headers[0] ? c->headers : NULL,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .buffer_size = 4096,
        .task_stack = 8192,
        .task_prio = 4,
        .task_name = "app_ws_io",
        .disable_auto_reconnect = true,
        .network_timeout_ms = (int)c->timeout_ms,
    };
    esp_websocket_client_handle_t client = esp_websocket_client_init(&config);
    if (!client) return NULL;
    if (esp_websocket_register_events(client, WEBSOCKET_EVENT_ANY, on_event, c) != ESP_OK ||
        esp_websocket_client_start(client) != ESP_OK) {
        esp_websocket_client_destroy(client);
        return NULL;
    }
    return client;
}

static void drain_outbox(ws_conn_t *c, esp_websocket_client_handle_t client, TickType_t wait)
{
    ws_msg_t *m;
    while (xQueueReceive(c->outbox, &m, wait) == pdTRUE) {
        wait = 0;
        if (client && !atomic_load(&c->cancelled) && atomic_load(&c->state) == TINYRT_NET_OPEN) {
            TickType_t timeout = pdMS_TO_TICKS(c->timeout_ms);
            int sent = m->type == TINYRT_WS_TEXT
                ? esp_websocket_client_send_text(client, (const char *)m->data, m->length, timeout)
                : esp_websocket_client_send_bin(client, (const char *)m->data, m->length, timeout);
            if (sent < 0) {
                ESP_LOGW(TAG, "send failed");
                atomic_store(&c->state, TINYRT_NET_CLOSED);
            }
        }
        free(m);
    }
}

static void task(void *arg)
{
    ws_conn_t *c = arg;
    esp_websocket_client_handle_t client = NULL;
    uint32_t wait = c->timeout_ms > 15000 ? c->timeout_ms : 15000;
    if (net_session_wait_online(c->generation, &c->cancelled, wait) && !atomic_load(&c->cancelled))
        client = open_client(c);
    if (!client) atomic_store(&c->state, TINYRT_NET_CLOSED);
    while (!atomic_load(&c->cancelled)) {
        if (client && atomic_load(&c->state) == TINYRT_NET_CLOSED) {
            esp_websocket_client_destroy(client);
            client = NULL;
        }
        if (client) drain_outbox(c, client, pdMS_TO_TICKS(10));
        else ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(200));
    }
    /* 即使 SDK 仍在结束握手或连接，也先归还消息缓冲。 */
    drain_outbox(c, NULL, 0);
    pthread_mutex_lock(&lock);
    free_list(c->head);
    free(c->partial);
    c->head = c->tail = c->partial = NULL;
    pthread_mutex_unlock(&lock);
    if (client) {
        if (esp_websocket_client_is_connected(client))
            esp_websocket_client_close(client, pdMS_TO_TICKS(1000));
        esp_websocket_client_destroy(client);
    }
    vQueueDelete(c->outbox);
    pthread_mutex_lock(&lock);
    slots[c->handle] = NULL;
    free(c);
    pthread_mutex_unlock(&lock);
    vTaskDelete(NULL);
}

int32_t tinyrt_port_ws_open(const char *url, uint32_t url_len, const char *headers, uint32_t headers_len,
                            uint32_t timeout_ms)
{
    if (!url || !url_len || url_len > TINYRT_HTTP_URL_MAX_BYTES || !timeout_ms ||
        headers_len > TINYRT_HTTP_HEADERS_MAX_BYTES || (headers_len && !headers)) return -1;
    if (!((url_len > 6 && !memcmp(url, "wss://", 6)) || (url_len > 5 && !memcmp(url, "ws://", 5))))
        return -1;
    if (!net_session_configured()) return -2;
    pthread_mutex_lock(&lock);
    int32_t handle = 0;
    for (int32_t h = 1; h <= (int32_t)TINYRT_WS_MAX_HANDLES && !handle; ++h)
        if (!slots[h]) handle = h;
    if (!handle) {
        pthread_mutex_unlock(&lock);
        return 0;
    }
    ws_conn_t *c = net_alloc(sizeof(*c));
    if (!c) {
        pthread_mutex_unlock(&lock);
        return -2;
    }
    c->handle = handle;
    memcpy(c->url, url, url_len);
    if (headers_len) memcpy(c->headers, headers, headers_len);
    atomic_init(&c->cancelled, false);
    atomic_init(&c->state, TINYRT_NET_CONNECTING);
    c->generation = net_session_generation();
    c->timeout_ms = timeout_ms;
    c->outbox = xQueueCreate(WS_OUTBOX_MESSAGES, sizeof(ws_msg_t *));
    if (c->outbox && xTaskCreate(task, "app_ws", 6144, c, 4, &c->task) == pdPASS) slots[handle] = c;
    else handle = -2;
    pthread_mutex_unlock(&lock);
    if (handle <= 0) {
        if (c->outbox) vQueueDelete(c->outbox);
        free(c);
    }
    return handle;
}

static ws_conn_t *slot(int32_t handle)
{
    ws_conn_t *c = handle > 0 && handle <= (int32_t)TINYRT_WS_MAX_HANDLES ? slots[handle] : NULL;
    return c && !atomic_load(&c->cancelled) ? c : NULL;
}

int32_t tinyrt_port_ws_state(int32_t handle)
{
    pthread_mutex_lock(&lock);
    ws_conn_t *c = slot(handle);
    int32_t state = c ? atomic_load(&c->state) : TINYRT_NET_IDLE;
    pthread_mutex_unlock(&lock);
    return state;
}

int32_t tinyrt_port_ws_send(int32_t handle, uint32_t type, const void *data, uint32_t length)
{
    if ((type != TINYRT_WS_TEXT && type != TINYRT_WS_BINARY) ||
        length > TINYRT_WS_MESSAGE_MAX_BYTES || (length && !data)) return -1;
    pthread_mutex_lock(&lock);
    ws_conn_t *c = slot(handle);
    int32_t rc = c ? 1 : -1;
    if (c && atomic_load(&c->state) == TINYRT_NET_OPEN) {
        ws_msg_t *m = net_realloc(NULL, sizeof(*m) + length);
        if (m) {
            m->type = type;
            m->length = length;
            if (length) memcpy(m->data, data, length);
            if (xQueueSend(c->outbox, &m, 0) == pdTRUE) rc = 0;
            else free(m);
        }
    }
    pthread_mutex_unlock(&lock);
    return rc;
}

int32_t tinyrt_port_ws_recv(int32_t handle, void *dst, uint32_t capacity, uint32_t *type)
{
    pthread_mutex_lock(&lock);
    ws_conn_t *c = slot(handle);
    int32_t rc = -1;
    ws_msg_t *m = c ? c->head : NULL;
    if (m) {
        if (m->length > capacity) rc = TINYRT_NET_SHORT_BUFFER;
        else {
            if (m->length) memcpy(dst, m->data, m->length);
            *type = m->type;
            rc = (int32_t)m->length;
            c->head = m->next;
            if (!c->head) c->tail = NULL;
            c->count--;
            c->bytes -= m->length;
            free(m);
        }
    } else if (c && atomic_load(&c->state) != TINYRT_NET_CLOSED) {
        rc = TINYRT_NET_PENDING;
    }
    pthread_mutex_unlock(&lock);
    return rc;
}

void tinyrt_port_ws_close(int32_t handle)
{
    pthread_mutex_lock(&lock);
    ws_conn_t *c = slot(handle);
    if (c) {
        /* 工作任务看到 cancelled 后可立即释放 c。 */
        xTaskNotifyGive(c->task);
        atomic_store(&c->cancelled, true);
    }
    pthread_mutex_unlock(&lock);
}

void tinyrt_port_ws_close_all(void)
{
    for (int32_t h = 1; h <= (int32_t)TINYRT_WS_MAX_HANDLES; ++h) tinyrt_port_ws_close(h);
}

bool tinyrt_port_ws_busy(void)
{
    pthread_mutex_lock(&lock);
    bool busy = false;
    for (int32_t h = 1; h <= (int32_t)TINYRT_WS_MAX_HANDLES; ++h) busy |= slot(h) != NULL;
    pthread_mutex_unlock(&lock);
    return busy;
}
