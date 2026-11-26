#pragma once
#include "svc_ota_transport.h"

/* USB 共用请求体；所有整数是 little endian。
 * QUERY 空；START target:u8,total:u32,nonce:u32；DATA session/offset/crc:u32 + block；
 * FINISH/CANCEL/STATUS session:u32。响应 err/session/offset/state:u32，
 * state 0=idle,1=receiving,2=success,3=failed；QUERY offset 返回最大块长度、state 返回协议版本1。
 * USB: "EEOT",version:u8=1,type:u8,sequence:u32,length:u32,payload,crc:u32。
 * 帧 CRC 覆盖 version 到 payload；ACK type=type|0x80，sequence 原样回送。
 * INFO 空请求，独立响应 err:u32 + schema1 UTF-8 JSON，不改变原16字节ACK。
 */
#define OTA_WIRE_MAX (SVC_OTA_BLOCK_MAX + 12U)
enum { OTA_QUERY=1, OTA_START, OTA_DATA, OTA_FINISH, OTA_CANCEL, OTA_STATUS, OTA_INFO, OTA_ERASE, OTA_MANAGEMENT, OTA_RESULT_ACK, OTA_WIFI_PROFILE, OTA_WIFI_OFFER };
typedef struct {
    svc_transfer_channel_t channel;
    uint8_t target;
    uint32_t session, total, offset, state, start_nonce;
    esp_err_t error;
    int64_t last_request;
} svc_ota_wire_t;
uint32_t svc_ota_wire_u32(const uint8_t *p);
void svc_ota_wire_put(uint8_t *p, uint32_t value);
void svc_ota_wire_request(svc_ota_wire_t *wire, uint8_t type,
                          const uint8_t *data, size_t size, uint8_t reply[16]);
void svc_ota_wire_reset(svc_ota_wire_t *wire);
void svc_ota_wire_expire(svc_ota_wire_t *wire);

/* INFO 不改变会话或进度，返回独立 err:u32 + JSON。 */
size_t svc_ota_wire_info(size_t request_size,uint8_t *reply,size_t capacity);
