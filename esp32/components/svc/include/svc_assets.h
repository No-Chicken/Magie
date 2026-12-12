/*
 * svc_assets 接收 BLE / USB 传入的图片和动画，并管理素材目录。
 * 图片传输页通过 svc_transfer 注册素材接收器（target 1）。
 *
 * begin 扣除 EENV 信封长度，检查空闲槽位，按扇区分配并擦除连续空间。
 * write 解析信封并校验类型，再把 bank 写到分配的区域，可能复用删除留下的空洞。
 * finish 收齐后才调用 asset_store_commit() 更新 EEAS 目录并广播变化。
 * 传输中断时，未提交的 bank 不在目录里。目录日志和恢复规则见 asset_store/README.md。
 *
 * 传输校验不保证素材可播放。页面打开素材时由 gif_bank_open() 校验 EEGF 头和帧表，
 * 解码由 gif_player 完成。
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
    uint32_t  received;     /*!< 已写入 flash 的 bank 字节数，不含 EENV 信封 */
    uint32_t  total;        /*!< 对端声明的总字节数扣除 EENV 信封后的长度 */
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
 * @brief 清空素材目录，重新加载内存目录并通知页面。
 *
 * 擦除第 0 个扇区会清除所有目录项及同扇区内的素材字节。后续扇区按需复用。
 */
esp_err_t svc_assets_erase_all(void);

/**
 * @brief 按当前目录下标删除单个素材。跨交互保存的选择请使用 svc_assets_delete_slot()。
 *
 * 成功后同步内存目录并发布 APP_EVT_ASSETS_CHANGED。以编号索引的壁纸缓存需要失效。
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

#ifdef __cplusplus
}
#endif
