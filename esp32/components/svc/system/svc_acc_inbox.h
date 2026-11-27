#pragma once
#include "acc_frame.h"
#include <string.h>

#define SVC_ACC_QUEUE_SIZE 8u
typedef struct {
    uint8_t type, len, bytes[ACC_PAYLOAD_MAX];
} svc_acc_packet_t;

typedef struct {
    svc_acc_packet_t packets[SVC_ACC_QUEUE_SIZE];
    unsigned head, count;
    bool enabled;
} svc_acc_inbox_t;

/* The caller serializes all inbox operations across UART and guest tasks. */
static inline void svc_acc_inbox_push(svc_acc_inbox_t *box, uint8_t type,
                                      const uint8_t *src, uint8_t len) {
    if (!box->enabled || box->count == SVC_ACC_QUEUE_SIZE || len > ACC_PAYLOAD_MAX) return;
    svc_acc_packet_t *slot = &box->packets[(box->head + box->count) % SVC_ACC_QUEUE_SIZE];
    slot->type = type;
    slot->len = len;
    if (len) memcpy(slot->bytes, src, len);
    box->count++;
}
static inline bool svc_acc_inbox_pop(svc_acc_inbox_t *box, svc_acc_packet_t *out) {
    if (!box->enabled || !box->count) return false;
    *out = box->packets[box->head];
    box->head = (box->head + 1) % SVC_ACC_QUEUE_SIZE;
    box->count--;
    return true;
}

static inline int32_t svc_acc_packet_read(svc_acc_packet_t *packet, bool *available,
                                          void *dst, uint32_t capacity) {
    if (!*available) return -2;
    if (capacity < packet->len || (packet->len && !dst)) return -1;
    if (packet->len) memcpy(dst, packet->bytes, packet->len);
    *available = false;
    return packet->len;
}
