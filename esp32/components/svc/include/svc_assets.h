/*
 * svc_assets —— 蓝牙传进来的素材的所有者。
 *
 * 和 svc_ota 是并列的两个 sink，共用同一条 BLE 通道（见 ble_ota.h「多 sink」）：
 * START 里的 target 字节选谁接收，0 = 固件、1 = 素材。所以这里没有任何 GATT 代码，
 * 也没有第二个协议栈 —— 分块、CRC、重传、进度全部是 ble_ota 已经做好的。
 *
 * 归 svc 的理由和 svc_ota 一样（根 README 的 R3「真值在谁手里」）：素材目录是横跨
 * 重启的持久状态，而 app 的规矩是「只搬运，不持有」；写的是分区不是引脚，所以也
 * 不属于 bsp。
 *
 * ── 写入顺序：为什么先写 payload 再写表 ────────────────────────────────────
 * asset_store 的目录只用开头 4 个字节的 magic 判断「盘里有没有素材」，它区分不出
 * 「完整的表」和「写了一半的表」（缺的字节也在分区里，长度校验看不出来）。所以
 * 唯一可靠的顺序是：
 *
 *   1. bank 的字节追加到现有 payload 之后（不碰 0 号扇区）
 *   2. 全收完并校验通过之后，才在内存里拼出新的目录表
 *   3. 把整张表写进 0 号扇区 —— magic 在这一步才落地
 *
 * 任何时刻断连/掉电，flash 上留下的都是「旧的表 + 一段没人引用的垃圾字节」，
 * 而不是「新的表指向一段不完整的 bank」。那段垃圾会被下一次传输覆盖。
 *
 * 这就是为什么 sink 的 write 回调只做追加、finish 才提交：ble_ota 的契约保证
 * write 收到的每一块都已通过 CRC，但它保证不了对端不会中途消失。
 *
 * ── 为什么不校验 bank 的内容 ───────────────────────────────────────────────
 * 收完之后没有解一遍 bank 来确认它能播。理由是代价和收益不匹配：解一帧 466² 要
 * 424 KiB 的缓冲和 30+ ms，而「bank 格式不对」这件事在打开播放页时本来就会被
 * gif_bank_open() 挡住并画占位。把校验放在这里只会让传输多花时间、多占内存，
 * 却不能减少任何一种失败 —— 编码在手机侧，设备这边无法修正，只能拒绝。
 *
 * 只挡两件事：kind 必须是已知值（否则表里会出现谁都不认的 slot），以及容量
 * （asset_store_can_fit，在收第一个字节之前）。
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "asset_store.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** 接收流程当前处在哪一步。语义和 svc_ota_state_t 对齐，UI 那边好共用画法。 */
typedef enum {
    SVC_ASSETS_STATE_IDLE = 0,   /*!< 没人在传 */
    SVC_ASSETS_STATE_RECEIVING,  /*!< 正在收并追加到 storage */
    SVC_ASSETS_STATE_SUCCESS,    /*!< 已提交，目录已更新 */
    SVC_ASSETS_STATE_FAILED,     /*!< 本次失败，err 里是原因；可以重来 */
} svc_assets_state_t;

/** 给 UI 画进度用的快照。和 svc_ota_status_t 一样是纯内存读。 */
typedef struct {
    svc_assets_state_t state;
    int64_t started_us;     /*!< 含失败 START；与固件快照使用同一单调时钟 */
    uint32_t  received;     /*!< 已写入 flash 的字节数 */
    uint32_t  total;        /*!< 对端声明的总字节数；0 = 未知 */
    esp_err_t err;          /*!< state == FAILED 时的原因，否则 ESP_OK */
} svc_assets_status_t;

/**
 * @brief 读当前状态。纯内存读（带互斥），可从 LVGL 定时器里调。
 *
 * 未初始化时返回 IDLE 而不是错误 —— 调用方是页面绘制代码，它需要一个能直接用的值。
 */
esp_err_t svc_assets_status_get(svc_assets_status_t *out);

/**
 * @brief 复制一致的目录快照，与接收提交、删除和清空串行。
 *
 * out 由调用方持有；后续目录变化不会改写这份快照。
 * 素材选择页应保存 slot 快照并用 svc_assets_delete_slot() 删除，不能保留表下标。
 */
esp_err_t svc_assets_directory_get(asset_store_t *out);

/**
 * @brief 在同一个临界区内按 slot 的 offset/length/kind/name 匹配并删除。
 *
 * 表下标因其他删除而改变时仍能找到原素材；找不到返回 ESP_ERR_NOT_FOUND。
 * 正在接收素材返回 ESP_ERR_INVALID_STATE。仅成功时发布目录变化事件。
 * 当前目录没有持久化 UUID；同偏移、长度、类型、名字的替换无法用 slot 区分。
 */
esp_err_t svc_assets_delete_slot(const asset_slot_t *expected);

/**
 * @brief 清空所有素材，回到出厂空盘。
 *
 * 只擦目录的 0 号扇区（asset_store_erase_all），并顺带重读一次内存里的目录，
 * 所以调用之后 asset_store_get() 立刻反映新状态。
 *
 * 和 svc_assets_delete() 的分工：删单个是常规操作，这个是「重来」—— 碎片化到
 * 装不下任何素材时唯一的出路，也是换整套素材时最省的做法。UI 上要问一次「确定
 * 全删？」，因为它不可撤销。
 */
esp_err_t svc_assets_erase_all(void);

/**
 * @brief 删掉第 index 个素材（表下标）。给 UI 的删除入口用。
 *
 * flash 上的字节不搬，那块空间变成一个空洞，下一次蓝牙传输会优先填进去 ——
 * 碎片回收就是这样发生的，没有单独的「整理」动作。细节和取舍见
 * asset_store_delete()。
 *
 * 成功后内存里的目录已经同步，UI 重建页面就能看到变化；常驻在 PSRAM 里的壁纸
 * 需要调用方自己 ui_wallpaper_unload() 再 load 一次（那份是解码结果的缓存，
 * 和目录是两回事）。
 *
 * @return ESP_OK；ESP_ERR_INVALID_ARG 下标越界；
 *         ESP_ERR_INVALID_STATE 正在收素材（先等传完或断连）
 */
esp_err_t svc_assets_delete(uint16_t index);

/**
 * @brief 删掉「第 n 个某类型」。UI 的坐标系是这个，不是表下标。
 *
 * 壁纸页知道的是「当前显示的是第 2 张图片」，而图片和动画混在同一张表里，
 * 两个编号不相等。转换在 asset_store_index_of_kind() 里。
 *
 * @return ESP_OK；ESP_ERR_NOT_FOUND 该类型没有第 n 个；其余同 svc_assets_delete()
 */
esp_err_t svc_assets_delete_nth_of_kind(asset_kind_t kind, uint16_t n);

/** 存储用量快照。给设置页显示「还能放多少」。 */
typedef struct {
    uint32_t total;         /*!< storage 分区总字节 */
    uint32_t free_total;    /*!< 所有空洞加尾部剩余的总和 */
    uint32_t free_largest;  /*!< 最大的一块连续空闲 = 现在最多能收多大的素材 */
    uint16_t used_slots;
    uint16_t max_slots;
} svc_assets_capacity_t;

/**
 * @brief 读存储用量。纯内存计算（遍历 16 个 slot），可从 LVGL 定时器里调。
 *
 * free_total 和 free_largest 差得多就说明碎片化了 —— 显示时该以 free_largest
 * 为准（「最大可放 X」），因为那才是下一次传输真正的上限。
 */
esp_err_t svc_assets_capacity_get(svc_assets_capacity_t *out);

#ifdef __cplusplus
}
#endif
