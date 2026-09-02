/*
 * ble_ota —— BLE 固件传输通道（GATT server，只做 peripheral）。
 *
 * 本组件只负责「把字节从对端搬过来」这件事：广播、连接、GATT 读写、分片顺序、
 * 命令解析。它**不知道 flash 的存在**，收到的字节交给调用方给的 sink。
 *
 * 为什么要 sink 而不是直接调 svc_ota：UI 只能向下调 svc_*（见根 README R1），
 * 所以「开/关 OTA」必须是 svc 的接口，于是 svc_ota 要依赖本组件；如果本组件反过来
 * 又直接调 svc_ota，依赖就成环了。sink 把这条边翻转成回调，依赖只剩
 * svc_ota -> ble_ota 一条，而且本组件因此变成一个可以单独测试的纯协议层
 * （sink 换成一个只统计字节数的实现，就能在不动 flash 的前提下压测吞吐）。
 *
 * ── 协议 ────────────────────────────────────────────────────────────────
 * 一个自定义 128 位 service，两个 characteristic：
 *
 *   control (write | notify)  命令 + 状态回报
 *   data    (write)           固件字节，按到达顺序直接追加
 *
 * control 的命令都是 1 字节 opcode 加可选负载（多字节整数一律小端）：
 *   0x01 START   + u32 总长度 [+ u8 target]  开始一次传输
 *   0x02 FINISH                           传完了，请校验并切换启动分区
 *   0x03 ABORT                            放弃本次传输
 *   0x04 VERIFY  + u32 块长 + u32 CRC32    对一次账，通过则把这块落 flash
 *   0x05 ERASE   + u8 target               清空那个 target 的存储
 *
 * ERASE 走 sink 表里一个**可选**的回调（erase_all），所以本组件依然不知道「清空」
 * 对某个 target 意味着什么。没实现那个回调的 target 回 ESP_ERR_NOT_SUPPORTED ——
 * 固件那格就是这样：清空 app 分区等于把设备变砖，而它本来就是被下一次 OTA 覆盖的。
 *
 * 为什么删除要走空口命令而不只是一个 C 函数：手机是素材的唯一来源，它必须能腾地方。
 * 16 个 slot 的上限会满（11 MB 的容量几乎不会先满，见 asset_store.h 的容量一节），
 * 而满了之后除了删没有别的出路。
 *
 * START 的 target 字节选「这批字节送到哪」：0 = 固件（写 app 分区），1 = 素材
 * （写 storage 分区）。省略等于 0，所以只刷固件的旧对端不用改。这一个字节就是
 * 「蓝牙图传」需要的全部协议改动 —— 分块、CRC、重传、进度全部照用，本组件也不
 * 需要知道任何一个 target 意味着什么（见下面「多 sink」一节）。
 *
 * ── 多 sink：为什么是表而不是分支 ──────────────────────────────────────────
 * 本组件不认识「固件」和「素材」，它只认识「target 是个下标」。调用方给一张
 * sink 表（ble_ota_start 的参数），START 里的 target 就是查表的下标；表里那一格
 * 是空的就回 ESP_ERR_NOT_SUPPORTED。
 *
 * 这样加一种新的接收对象（比如将来的配置文件、字库）只需要在调用方多注册一个
 * sink，本文件一行都不用改。反过来如果在这里写 if (target == 1) 去调 asset 的
 * 写入函数，这个"纯协议层"就同时知道了 flash 布局和素材格式，也就不再能脱离
 * 它们单独测试。
 *
 * 每条命令处理完都会往 control 发一条 notify（见 ble_ota_ack_t），对端据此判断
 * 成功与否。data 上的写不单独回 notify —— 那会让每个分片多一次空口往返，而
 * 避免这次往返正是分块校验存在的理由（见下面「流控」一节）。
 *
 * ── 流控：为什么是分块而不是逐包确认 ──────────────────────────────────────
 * data characteristic 同时支持 write request（带响应）和 write command（不带）。
 * 对端应当用后者：连续灌满一块，然后停下来对一次账。
 *
 * 一开始只开了 write request，理由是「带响应的写在协议层就是串行的，对端必须等
 * 本机回 ACK 才能发下一包」，这样丢包在物理上不可能发生。正确，但实测代价大得
 * 离谱（Windows 11 + WinRT，MTU 517、2M PHY、连接间隔 15 ms、480 字节一片）：
 *   6.1 KB/s，每片约 76 ms，其中 sink 只占 2 ms，剩下 74 ms 全在等空口。
 * 约 5 个连接间隔才走完一片，而 480 字节在 2M PHY 上的实际发送时间不到 2 ms。
 * 那 74 ms 是 PC 端 BLE 栈在两次写请求之间的固有延迟，设备侧改不动 —— 所以
 * 「设备端同步写 flash 会拖慢传输」这个当初的顾虑在这块板上根本不成立，瓶颈一直
 * 在对端，而逐包确认恰好把每一包都暴露在那个延迟里。
 *
 * write command 是 fire-and-forget：本机来不及处理时 NimBLE 直接丢包，而且
 * **两端都不会察觉**。所以它不能单独用，必须配一层应用层的账：
 *
 *   对端每灌满 CHUNK（BLE_OTA_CHUNK_SIZE）字节就发一条 VERIFY，带上这一块的
 *   长度和 CRC32；本机拿收到的字节对一遍，对得上才落 flash 并回 ok=1，对不上
 *   回 ok=0，对端重发这一块。
 *
 * 关键在于**块在校验通过之前不落 flash**，而是先攒在一块 RAM 缓冲里（见
 * s_chunk）。这不是为了省事，是因为 esp_ota_write 的游标只能前进：一旦把错位的
 * 字节写进去就再也退不回来，"重传这一块" 就无从谈起。缓冲让每一块都成为一个可
 * 重试的原子单位。
 *
 * 于是丢包依然会发生，但代价从「传完几分钟后发现整包报废」变成「几秒内发现并
 * 重传 32 KB」。CRC32 而不是只比长度：BLE 的链路层有 24 位 CRC，包要么完整到达
 * 要么不到达，所以错误形态几乎总是「整包丢失」＝长度不符；但顺序错乱和重复投递
 * 在长度上是看不出来的，而 CRC 一起挡掉，代价只是每块一次 32 KB 的软件 CRC。
 *
 * 换来的结果（同一台机器、同一套连接参数，2.63 MB 镜像，两次不同时间的传输）：
 *   47.6 KB/s / 56.5 s，以及 38.1 KB/s / 70.6 s，两次都是 85 块零重传。
 * 比逐包确认快 6.2～7.8 倍。差的那 25% 全在空口 —— sink 每块恒定约 128 ms，两次
 * 一样，变的是每包的空口时间（Windows 每次连接给的参数和当时的射频环境都不同）。
 * 顺利时的时间构成是每块 wall 660 ms = sink 128 ms + 空口 530 ms / 69 包，也就是
 * 7.7 ms 一包 —— 约半个连接间隔，基本是「每个连接事件都塞满」的状态。于是：
 *  - 空口这边已经接近这套参数的上限。再快要靠更短的连接间隔，而那是对端说了算
 *    （本机请求的是 itvl_min=6 = 7.5 ms，Windows 给到 12 = 15 ms）。
 *  - flash 写入第一次成为可观的一项（15~19%）。要摘掉它得上双缓冲 + 后台写任务，
 *    让写 flash 和收下一块重叠，收益上限就是这不到 20%，代价是一个任务和多一块缓冲。
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ── 空口协议常量 ──────────────────────────────────────────────────────────
 *
 * 放公共头文件而不是 .c 里，因为对端（tools/ota_push.py）必须逐字节对上这些值。
 * 改任何一个都要同步改那个脚本，否则表现是「连上了但 START 就报错」。
 *
 * UUID 是随手生成的 128 位随机值，不属于任何标准 profile：本协议不打算和别人的
 * OTA 工具互通，用标准 UUID 反而会让通用工具误以为自己能刷。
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
 * （svc_ota 注册 0，svc_assets 注册 1）。对端的取值表在 tools/ 下的两个推送脚本里，
 * 必须和这里逐字节对上。
 */
typedef enum {
    BLE_OTA_TARGET_APP    = 0,  /*!< 固件，写 app 分区（省略 target 时的默认值） */
    BLE_OTA_TARGET_ASSET  = 1,  /*!< 素材，写 storage 分区 */
    BLE_OTA_TARGET_COUNT        /*!< sink 表的长度 */
} ble_ota_target_t;

/**
 * 一块多大。对端必须用同一个值：本机的块缓冲就这么大，超了直接拒。
 *
 * 32 KB 是两头折中的结果。往大走：每块的固定开销（一次 VERIFY 往返，约 76 ms）
 * 摊得更薄，但一次丢包要重传的字节更多，而且这块 RAM 一直占着。往小走：重传便宜，
 * 但 76 ms 的往返开始重新变成主要成本 —— 4 KB 一块的话每 4 KB 就有 76 ms，等于
 * 又退回逐包确认的量级。
 *
 * 32 KB 下 2.6 MB 镜像 = 85 块 = 约 6.5 s 的确认开销，占比可以忽略；而缓冲从
 * PSRAM 分配（8 MB 用不完），不动内部 SRAM。
 */
#define BLE_OTA_CHUNK_SIZE   (32 * 1024)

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
 * 收到的字节往哪去。
 *
 * 四个回调都在 **NimBLE host 任务**里被调用，不是调用方自己的任务：
 *  - 因此实现里可以阻塞（同步写 flash 就是预期用法，一块 32 KB 实测 128 ms），
 *    但不要死等一个需要别的任务推进的条件 —— 那会把整个 BLE 协议栈停住。
 *  - 因此实现里访问的状态必须自己加锁：LVGL 任务会同时读它来画进度。
 *  - **栈是 NimBLE host 任务的栈**，而它默认只有 4 KB。finish 里做验签
 *    （esp_ota_end 要算 2.6 MB 的 SHA-256 再验 RSA-3072）峰值约 8 KB，实测会把
 *    默认栈撑爆并在 100% 处重启。所以 sdkconfig.defaults 把
 *    CONFIG_BT_NIMBLE_HOST_TASK_STACK_SIZE 提到了 12288。
 *    更干净的形态是 finish 只登记一下就返回，让另一个任务去做验签、完成后补一条
 *    notify —— 那样这个栈可以退回 4096，代价是协议多一个「校验中」状态。
 *
 * 生命周期保证：begin 之后必然跟着 finish 或 abort 之一（含连接中断的情况，
 * 那时是 abort），所以实现方不需要自己处理「对端消失了」。
 */
typedef struct {
    /** 一次新传输开始。@p total_len 是对端声明的总字节数（可能是 0 = 未知）。 */
    esp_err_t (*begin)(void *ctx, uint32_t total_len);
    /**
     * 追加一段字节，按到达顺序，不会重排也不会跳空。
     *
     * 只在一块通过 CRC 校验之后才被调用，每次一整块（最后一块可能不足
     * BLE_OTA_CHUNK_SIZE）。也就是说这里收到的字节已经是可信的，实现方不需要
     * 自己校验，也不需要能撤销上一次写入。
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

/**
 * @brief 拉起 BLE 协议栈并开始广播。
 *
 * 幂等：已经在广播时直接返回 ESP_OK。**第二次调用不会更新 sink 表** —— 通道是
 * 共享的（一次连接可以既刷固件又传素材），所以注册应当在开启之前一次做完。
 *
 * @param sinks  一张 BLE_OTA_TARGET_COUNT 长的表，下标就是 START 里的 target。
 *               表本身会被拷走，但各 ctx 指向的对象必须活到 ble_ota_stop() 之后。
 *               允许某几格为 NULL（那个 target 会被回 ESP_ERR_NOT_SUPPORTED），
 *               但至少要有一格非 NULL。
 * @return ESP_ERR_INVALID_ARG（sinks 为 NULL、全空、或某格缺回调）、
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

#ifdef __cplusplus
}
#endif
