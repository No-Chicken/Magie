# gif_player 将 EEGF bank 解码为 RGB565 缓冲，不依赖 LVGL。
# 素材目录由独立的 asset_store 管理，接收服务无需依赖解码器。
# requirements 早期展开阶段没有 CONFIG_*；解码库依赖须无条件声明。
idf_component_register(
    SRCS
        "gif_bank.c"
        "gif_player.c"
    INCLUDE_DIRS
        "include"
    # esp_partition 必须走公开 REQUIRES：gif_bank.h 里 gif_bank_t 直接放了一个
    # esp_partition_mmap_handle_t，所以任何 #include "gif_bank.h" 的组件都得能
    # 找到 esp_partition.h。放 PRIV_REQUIRES 会让 ui 那边编不过。
    REQUIRES
        esp_partition
    PRIV_REQUIRES
        esp_timer
        espressif__esp_new_jpeg
        espressif__zlib)
