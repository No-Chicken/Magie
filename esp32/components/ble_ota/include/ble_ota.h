/*
 * ble_ota：BLE GATT peripheral，负责连接、命令解析和分块传输。
 * 接收内容通过 sink 回调交付；本组件不操作 Flash，也不依赖 svc。
 *
 * control 支持 write/notify，data 支持 write request/write command。
 * 命令整数均为小端：
 *   0x01 START  + u32 总长度 [+ u8 target]
 *   0x02 FINISH
 *   0x03 ABORT
 *   0x04 VERIFY + u32 块长 + u32 CRC32
 *   0x05 ERASE  + u8 target
 * target 为 sink 表下标；START 省略 target 时取 0。不支持的 target 或
 * erase_all 回调返回 ESP_ERR_NOT_SUPPORTED。传输中不允许 ERASE。
 *
 * 对端按 BLE_OTA_CHUNK_SIZE 分块发送 data，每块后发送 VERIFY 并等待确认。
 * 长度和 CRC 均通过后才调用 sink.write，确认水位只计入已成功交付的字节。
 * 校验失败清空当前块，对端从确认水位重传；sink 写入失败则中止整个传输。
 * 未校验字节必须留在 RAM，避免不可回退的 sink 游标使块重传失效。
 * CRC 用于传输完整性检查，不替代固件签名或素材格式校验。
 *
 * 每条 control 命令通过 ble_ota_ack_t 返回结果，data 不单独发 notify。
 * 详细协议及对端实现见 BLE_PROTOCOL.md 和 tools/internal/ble_ota_proto.py。
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 空口协议常量。变更时须同步 tools/internal/ble_ota_proto.py；UUID 属于自定义服务，
 * 不对应标准 OTA profile。两端常量不一致会导致连接或命令解析失败。
 */
#define BLE_OTA_SVC_UUID128                                                    \
    0x6f, 0x3a, 0xd2, 0x71, 0x8c, 0x5e, 0x4b, 0x19,                            \
    0xa7, 0x42, 0x9d, 0x0c, 0x11, 0xe4, 0x77, 0x53
#define BLE_OTA_CHR_CONTROL_UUID128                                            \
    0x6f, 0x3a, 0xd2, 0x71, 0x8c, 0x5e, 0x4b, 0x19,                            \
    0xa7, 0x42, 0x9d, 0x0c, 0x12, 0xe4, 0x77, 0x53
#define BLE_OTA_CHR_DATA_UUID128                                               \
    0x6f, 0x3a, 0xd2, 0x71, 0x8c, 0x5e, 0x4b, 0x19,                            \
    0xa7, 0x42, 0x9d, 0x0c, 0x13, 0xe4, 0x77, 0x53

/** control 上的命令 opcode。 */
typedef enum {
    BLE_OTA_OP_START  = 0x01,   /*!< + u32 小端总长度 [+ u8 target] */
    BLE_OTA_OP_FINISH = 0x02,
    BLE_OTA_OP_ABORT  = 0x03,
    BLE_OTA_OP_VERIFY = 0x04,   /*!< + u32 块长 + u32 CRC32（都是小端） */
    BLE_OTA_OP_ERASE  = 0x05,   /*!< + u8 target：清空那个 target 的存储 */
} ble_ota_opcode_t;

/**
 * START 里的 target 字节：这批字节送到哪。
 *
 * 本组件只把它当查表下标用，不关心每个值的含义 —— 含义在注册 sink 的那一方
 * （svc_ota 注册 0，svc_assets 注册 1）。对端的取值表在 tools/internal/ble_ota_proto.py 中，
 * 必须和这里逐字节对上。
 */
typedef enum {
    BLE_OTA_TARGET_APP    = 0,  /*!< 固件，写 app 分区（省略 target 时的默认值） */
    BLE_OTA_TARGET_ASSET  = 1,  /*!< 素材，写 storage 分区 */
    BLE_OTA_TARGET_PACKAGE = 2, /*!< TinyRT signed application package */
    BLE_OTA_TARGET_COUNT        /*!< sink 表的长度 */
} ble_ota_target_t;

/** 分块缓冲容量，两端必须一致。大块减少 VERIFY 往返次数，但增加常驻内存
 * 和失败重传成本；超出容量的数据会被拒绝。
 */
#define BLE_OTA_CHUNK_SIZE   (32 * 1024)

/** 固件和素材传输的空闲回收期限，BLE 和 USB 共用。 */
#define OTA_TRANSFER_IDLE_US (45LL * 1000000)

/**
 * control 上回给对端的 notify，固定 8 字节小端。
 *
 * received 是**已经校验通过并落进 flash** 的字节数，不含当前正在攒的那一块。
 * 这个语义是重传能工作的前提：VERIFY 失败时对端就是从这个位置重发一块，所以它
 * 必须是「已确认的水位」而不是「收到过的字节」。
 */
typedef struct __attribute__((packed)) {
    uint8_t  opcode;    /*!< 是哪条命令的回复 */
    uint8_t  ok;        /*!< 1 = 成功 */
    uint16_t err;       /*!< esp_err_t 的低 16 位，失败时用于定位 */
    uint32_t received;  /*!< 已落 flash 的字节数（= 下一块该从哪开始） */
} ble_ota_ack_t;

/**
 * begin/write/finish/erase_all 在 NimBLE host 任务执行。
 * abort 通常由 host 调用，也可能在 ble_ota_stop() 等待 host 停止后由调用者执行。
 * 共享状态须由实现方同步保护，不能依赖所有回调都属于同一个任务。
 * 回调可同步处理数据，但阻塞会暂停 host 的协议处理，不得无限等待其他任务。
 * finish 的哈希和验签使用 host 栈，CONFIG_BT_NIMBLE_HOST_TASK_STACK_SIZE
 * 必须覆盖这条调用链；栈不足会导致溢出。
 * begin 成功后以 finish 或 abort 结束；连接中断会触发 abort。
 */
typedef struct {
    /** 一次新传输开始。@p total_len 是对端声明的总字节数（可能是 0 = 未知）。 */
    esp_err_t (*begin)(void *ctx, uint32_t total_len);
    /**
     * 追加一段字节，按到达顺序，不会重排也不会跳空。
     *
     * 只在一块通过 CRC 校验之后才被调用，每次一整块（最后一块可能不足
     * BLE_OTA_CHUNK_SIZE）。传输校验不替代内容校验或签名验证；sink 仍负责
     * 对应业务校验，无须为块重传撤销已确认写入。
     */
    esp_err_t (*write)(void *ctx, const void *data, size_t len);
    /** 对端声明传完了。返回值决定回给对端的 ACK 结果。 */
    esp_err_t (*finish)(void *ctx);
    /** 放弃：对端主动 ABORT，或连接断了，或前面某一步失败了。必须幂等。 */
    void      (*abort)(void *ctx);
    /**
     * 清空这个 target 的全部内容（可选，允许为 NULL）。
     *
     * NULL 表示「这个 target 不支持清空」，对端会收到 ESP_ERR_NOT_SUPPORTED。
     * 固件那格刻意留 NULL：擦掉正在运行的 app 分区等于自杀，而覆盖它是 OTA 本来
     * 就在做的事。
     *
     * 传输进行中不会被调用（本组件先挡掉），所以实现方不需要考虑和 write 并发。
     */
    esp_err_t (*erase_all)(void *ctx);
    void *ctx;                  /*!< 原样回传给上面四个回调 */
} ble_ota_sink_t;

/** Versioned management channel; no service/runtime dependency. */
typedef struct {
    uint16_t (*request)(void *ctx, uint8_t opcode, const uint8_t *payload,
        uint16_t length, uint8_t *reply, uint16_t *reply_length);
    void (*disconnected)(void *ctx);
    void *ctx;
} ble_ota_management_t;
typedef struct {
    bool bonded, connected, authenticated, pairing_open, passkey_visible;
    uint32_t passkey;
} ble_ota_security_status_t;
/* Configure before start; copied by value. reply_length is input capacity / output length. */
esp_err_t ble_ota_management_configure(const ble_ota_management_t *);
/* Local physical action only. Never exposed through an unauthenticated command. */
esp_err_t ble_ota_pairing_open(uint32_t duration_ms);
/* 仅本地确认入口：静止 host 后删除对端配对记录，保留本机 IRK 和其他 NVS。
 * duration_ms 为 0 时重启后保持配对窗口关闭。
 * 传输中拒绝。停止或持久化失败保留所有权，允许重试或关闭。 */
esp_err_t ble_ota_pairing_recover(uint32_t duration_ms);
void ble_ota_security_status_get(ble_ota_security_status_t *);
#ifdef MAGIE_BLE_HIL
/** 当前 HIL 设备正在执行 DISPLAY 时，复制其公开的 16 字节挑战。 */
bool ble_ota_hil_display_challenge(uint8_t out[16]);
#endif

/**
 * @brief 拉起 BLE 协议栈并开始广播。
 *
 * 幂等：已经在广播时直接返回 ESP_OK。**第二次调用不会更新 sink 表** —— 通道是
 * 共享的（一次连接可以既刷固件又传素材），所以注册应当在开启之前一次做完。
 *
 * @param sinks  一张 BLE_OTA_TARGET_COUNT 长的表，下标就是 START 里的 target。
 *               表本身会被拷走，但各 ctx 指向的对象必须活到 ble_ota_stop() 之后。
 *               允许某几格为 NULL（那个 target 会被回 ESP_ERR_NOT_SUPPORTED），
 *               全空用于设置中的配对页，只开放认证、不接收数据。
 * @return ESP_ERR_INVALID_ARG（sinks 为 NULL 或某格缺回调）、
 *         协议栈初始化的错误码。
 */
esp_err_t ble_ota_start(const ble_ota_sink_t *const *sinks);

/**
 * @brief 停广播、断连接、关协议栈，把射频和 RAM 都还回去。
 *
 * 传输进行中调用会先触发 sink 的 abort。幂等。
 */
esp_err_t ble_ota_stop(void);

/** 协议栈已拉起（在广播，或已被连上）。 */
bool ble_ota_is_enabled(void);

/** 当前有对端连着。 */
bool ble_ota_is_connected(void);

/* 仅调节广播，不删除配对或停止协议栈；在 host 队列执行。 */
void ble_ota_pause_advertising(bool paused);

#ifdef __cplusplus
}
#endif
