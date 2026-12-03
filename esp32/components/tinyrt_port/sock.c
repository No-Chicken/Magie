#include "tinyrt_port_network.h"
#include "net_buf.h"
#include "net_session.h"
#include "tinyrt_runtime.h"
#include "esp_crt_bundle.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_transport.h"
#include "esp_transport_ssl.h"
#include "esp_transport_tcp.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>

static const char *TAG = "app_sock";

/* Level 9 原始套接字。TCP/TLS 用字节环，UDP 用数据报队列；工作任务负责连接与收发，
 * 应用侧只拷贝缓冲，从不等待网络。 */
#define SOCK_RX_BYTES (32u * 1024u)
#define SOCK_TX_BYTES (16u * 1024u)
#define SOCK_IO_CHUNK 2048u
#define UDP_QUEUE 32u

typedef struct dgram {
    struct dgram *next;
    uint32_t length;
    uint8_t data[];
} dgram_t;

typedef struct {
    dgram_t *head, *tail;
    uint32_t count;
} dgram_queue_t;

typedef struct {
    char host[TINYRT_SOCK_HOST_MAX_BYTES + 1];
    uint32_t type, port, timeout_ms, generation;
    atomic_bool cancelled;
    int32_t state, socket;
    net_ring_t rx, tx;
    dgram_queue_t in, out;
    TaskHandle_t task;
    int32_t handle;
    bool app_closed, worker_done;
    uint8_t io[TINYRT_SOCK_DATAGRAM_MAX_BYTES > SOCK_IO_CHUNK ? TINYRT_SOCK_DATAGRAM_MAX_BYTES : SOCK_IO_CHUNK];
} sock_conn_t;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static sock_conn_t *slots[TINYRT_SOCK_MAX_HANDLES + 1];

static void queue_push(dgram_queue_t *q, dgram_t *d)
{
    d->next = NULL;
    if (q->tail) q->tail->next = d;
    else q->head = d;
    q->tail = d;
    q->count++;
}

static dgram_t *queue_pop(dgram_queue_t *q)
{
    dgram_t *d = q->head;
    if (d) {
        q->head = d->next;
        if (!q->head) q->tail = NULL;
        q->count--;
    }
    return d;
}

static void queue_free(dgram_queue_t *q)
{
    for (dgram_t *d; (d = queue_pop(q));) free(d);
}

static void free_conn(sock_conn_t *c)
{
    net_ring_free(&c->rx);
    net_ring_free(&c->tx);
    queue_free(&c->in);
    queue_free(&c->out);
    free(c);
}

static void release_locked(sock_conn_t *c)
{
    if (c->app_closed && c->worker_done) {
        slots[c->handle] = NULL;
        free_conn(c);
    }
}

/* 只有 worker 关闭描述符。注销在 close 之前完成，取消方不会触及复用的 fd。 */
static void set_socket(sock_conn_t *c, int fd)
{
    pthread_mutex_lock(&lock);
    c->socket = fd;
    if (fd >= 0) c->state = TINYRT_NET_OPEN;
    pthread_mutex_unlock(&lock);
}

static bool connect_stream(sock_conn_t *c, esp_transport_handle_t transport)
{
    if (atomic_load(&c->cancelled)) return false;
    if (c->type != TINYRT_SOCK_TLS)
        return esp_transport_connect(transport, c->host, (int)c->port, (int)c->timeout_ms) >= 0;

    int64_t deadline = esp_timer_get_time() + (int64_t)c->timeout_ms * 1000;
    /* TLS 握手每步让回 worker 检查取消；DNS 和首个 TCP 连接等待属于传输库。 */
    while (!atomic_load(&c->cancelled) && esp_timer_get_time() < deadline) {
        int progress = esp_transport_connect_async(transport, c->host, (int)c->port, (int)c->timeout_ms);
        if (progress < 0) return false;
        if (progress > 0) {
            int fd = esp_transport_get_socket(transport);
            int flags = fd >= 0 ? fcntl(fd, F_GETFL, 0) : -1;
            return flags >= 0 && fcntl(fd, F_SETFL, flags & ~O_NONBLOCK) == 0;
        }
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(10));
    }
    return false;
}

static void run_stream(sock_conn_t *c)
{
    esp_transport_handle_t t = c->type == TINYRT_SOCK_TLS ? esp_transport_ssl_init() : esp_transport_tcp_init();
    if (!t) return;
    if (c->type == TINYRT_SOCK_TLS) esp_transport_ssl_crt_bundle_attach(t, esp_crt_bundle_attach);
    if (!connect_stream(c, t) || atomic_load(&c->cancelled)) {
        esp_transport_destroy(t);
        return;
    }
    set_socket(c, esp_transport_get_socket(t));
    while (!atomic_load(&c->cancelled)) {
        pthread_mutex_lock(&lock);
        uint32_t n = net_ring_read(&c->tx, c->io, SOCK_IO_CHUNK);
        pthread_mutex_unlock(&lock);
        for (uint32_t sent = 0; sent < n && !atomic_load(&c->cancelled);) {
            int w = esp_transport_write(t, (const char *)c->io + sent, (int)(n - sent), (int)c->timeout_ms);
            if (w <= 0) goto done;
            sent += w;
        }
        pthread_mutex_lock(&lock);
        uint32_t space = net_ring_space(&c->rx);
        bool more = c->tx.used != 0;
        pthread_mutex_unlock(&lock);
        if (!space) {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(10));
            continue;
        }
        int ready = esp_transport_poll_read(t, more ? 0 : 10);
        if (ready < 0) break;
        if (!ready) continue;
        int r = esp_transport_read(t, (char *)c->io, (int)(space < SOCK_IO_CHUNK ? space : SOCK_IO_CHUNK), 0);
        if (r < 0) break;
        if (r > 0) {
            pthread_mutex_lock(&lock);
            net_ring_write(&c->rx, c->io, (uint32_t)r);
            pthread_mutex_unlock(&lock);
        }
    }
done:
    set_socket(c, -1);
    esp_transport_close(t);
    esp_transport_destroy(t);
}

static void run_udp(sock_conn_t *c)
{
    char port[8];
    snprintf(port, sizeof(port), "%u", (unsigned)c->port);
    struct addrinfo hints = {.ai_family = AF_UNSPEC, .ai_socktype = SOCK_DGRAM}, *res = NULL;
    if (getaddrinfo(c->host, port, &hints, &res) || !res) return;
    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    bool ok = fd >= 0 && !connect(fd, res->ai_addr, res->ai_addrlen);
    freeaddrinfo(res);
    if (!ok) {
        if (fd >= 0) close(fd);
        return;
    }
    struct timeval tv = {.tv_sec = 0, .tv_usec = 10000};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    set_socket(c, fd);
    while (!atomic_load(&c->cancelled)) {
        pthread_mutex_lock(&lock);
        dgram_t *d = queue_pop(&c->out);
        pthread_mutex_unlock(&lock);
        if (d) {
            uint32_t length = d->length;
            int sent = send(fd, d->data, length, 0);
            int error = errno;
            free(d);
            /* Wi-Fi 发送缓冲满时 lwIP 返回 ENOMEM 等：数据报语义下丢掉这一个，连接保持。 */
            if (sent < 0 && (error == ENOMEM || error == ENOBUFS || error == EAGAIN || error == EWOULDBLOCK)) continue;
            if (sent != (int)length) break;
            continue;
        }
        int r = recv(fd, c->io, sizeof(c->io), 0);
        if (r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) continue;
        if (r < 0) break;
        dgram_t *in = net_alloc(sizeof(*in) + (uint32_t)r);
        if (!in) continue;
        in->length = (uint32_t)r;
        memcpy(in->data, c->io, (uint32_t)r);
        pthread_mutex_lock(&lock);
        queue_push(&c->in, in);
        if (c->in.count > UDP_QUEUE) free(queue_pop(&c->in));
        pthread_mutex_unlock(&lock);
    }
    set_socket(c, -1);
    close(fd);
}

static void worker(void *context)
{
    sock_conn_t *c = context;
    uint32_t wait = c->timeout_ms > 15000 ? c->timeout_ms : 15000;
    if (net_session_wait_online(c->generation, &c->cancelled, wait)) {
        if (c->type == TINYRT_SOCK_UDP) run_udp(c);
        else run_stream(c);
    }
    pthread_mutex_lock(&lock);
    c->state = TINYRT_NET_CLOSED;
    c->worker_done = true;
    release_locked(c);
    pthread_mutex_unlock(&lock);
    vTaskDelete(NULL);
}

int32_t tinyrt_port_sock_open(uint32_t type, const char *host, uint32_t host_len, uint32_t port, uint32_t timeout_ms)
{
    if (type < TINYRT_SOCK_TCP || type > TINYRT_SOCK_UDP || !host || !host_len ||
        host_len > TINYRT_SOCK_HOST_MAX_BYTES || memchr(host, 0, host_len) || !port || port > 65535 || !timeout_ms)
        return -1;
    if (!net_session_configured()) return -2;
    pthread_mutex_lock(&lock);
    int32_t handle = 0;
    for (int32_t h = 1; h <= (int32_t)TINYRT_SOCK_MAX_HANDLES && !handle; ++h)
        if (!slots[h]) handle = h;
    if (!handle) {
        pthread_mutex_unlock(&lock);
        return 0;
    }
    sock_conn_t *c = net_alloc(sizeof(*c));
    if (!c) {
        pthread_mutex_unlock(&lock);
        return -2;
    }
    c->handle = handle;
    if (type != TINYRT_SOCK_UDP && (net_ring_init(&c->rx, SOCK_RX_BYTES) || net_ring_init(&c->tx, SOCK_TX_BYTES))) {
        free_conn(c);
        pthread_mutex_unlock(&lock);
        return -2;
    }
    memcpy(c->host, host, host_len);
    c->type = type;
    c->port = port;
    c->timeout_ms = timeout_ms;
    c->state = TINYRT_NET_CONNECTING;
    c->socket = -1;
    c->generation = net_session_generation();
    atomic_init(&c->cancelled, false);
    uint32_t stack = type == TINYRT_SOCK_TLS ? 8192 : 4096;
    if (xTaskCreate(worker, "app_sock", stack, c, 3, &c->task) == pdPASS) slots[handle] = c;
    else handle = -2;
    pthread_mutex_unlock(&lock);
    if (handle <= 0) {
        free_conn(c);
        if (handle < 0) ESP_LOGW(TAG, "worker start failed");
    }
    return handle;
}

static sock_conn_t *slot(int32_t handle)
{
    sock_conn_t *c = handle > 0 && handle <= (int32_t)TINYRT_SOCK_MAX_HANDLES ? slots[handle] : NULL;
    return c && !c->app_closed ? c : NULL;
}

int32_t tinyrt_port_sock_state(int32_t handle)
{
    pthread_mutex_lock(&lock);
    sock_conn_t *c = slot(handle);
    int32_t state = c ? c->state : TINYRT_NET_IDLE;
    pthread_mutex_unlock(&lock);
    return state;
}

int32_t tinyrt_port_sock_send(int32_t handle, const void *data, uint32_t length)
{
    pthread_mutex_lock(&lock);
    sock_conn_t *c = slot(handle);
    int32_t rc = -1;
    if (c && data && length && c->state != TINYRT_NET_CLOSED) {
        if (c->state != TINYRT_NET_OPEN) rc = 0;
        else if (c->type != TINYRT_SOCK_UDP) rc = (int32_t)net_ring_write(&c->tx, data, length);
        else if (length > TINYRT_SOCK_DATAGRAM_MAX_BYTES) rc = -1;
        else if (c->out.count >= UDP_QUEUE) rc = 0;
        else {
            dgram_t *d = net_alloc(sizeof(*d) + length);
            rc = 0;
            if (d) {
                d->length = length;
                memcpy(d->data, data, length);
                queue_push(&c->out, d);
                rc = (int32_t)length;
            }
        }
        if (rc > 0) xTaskNotifyGive(c->task);
    }
    pthread_mutex_unlock(&lock);
    return rc;
}

int32_t tinyrt_port_sock_recv(int32_t handle, void *dst, uint32_t capacity)
{
    pthread_mutex_lock(&lock);
    sock_conn_t *c = slot(handle);
    int32_t rc = -1;
    if (c && dst && capacity) {
        if (c->type != TINYRT_SOCK_UDP) {
            uint32_t n = net_ring_read(&c->rx, dst, capacity);
            if (n) {
                rc = (int32_t)n;
                if (!c->worker_done) xTaskNotifyGive(c->task);
            }
        } else if (c->in.head) {
            if (c->in.head->length > capacity) rc = TINYRT_NET_SHORT_BUFFER;
            else {
                dgram_t *d = queue_pop(&c->in);
                memcpy(dst, d->data, d->length);
                rc = (int32_t)d->length;
                free(d);
            }
        }
        if (rc == -1 && c->state != TINYRT_NET_CLOSED) rc = TINYRT_NET_PENDING;
    }
    pthread_mutex_unlock(&lock);
    return rc;
}

void tinyrt_port_sock_close(int32_t handle)
{
    pthread_mutex_lock(&lock);
    sock_conn_t *c = slot(handle);
    if (c) {
        c->app_closed = true;
        atomic_store(&c->cancelled, true);
        if (c->socket >= 0) shutdown(c->socket, SHUT_RDWR);
        if (!c->worker_done) xTaskNotifyGive(c->task);
        release_locked(c);
    }
    pthread_mutex_unlock(&lock);
}

void tinyrt_port_sock_close_all(void)
{
    for (int32_t h = 1; h <= (int32_t)TINYRT_SOCK_MAX_HANDLES; ++h) tinyrt_port_sock_close(h);
}

bool tinyrt_port_sock_busy(void)
{
    pthread_mutex_lock(&lock);
    bool busy = false;
    for (int32_t h = 1; h <= (int32_t)TINYRT_SOCK_MAX_HANDLES; ++h) busy |= slot(h) != NULL;
    pthread_mutex_unlock(&lock);
    return busy;
}
