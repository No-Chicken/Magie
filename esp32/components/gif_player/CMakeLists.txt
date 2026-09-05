# gif_player：flash 里的预编码动画 -> 一块 RGB565 缓冲。
#
# 不依赖 lvgl，也不被 ui 以外的东西依赖。这条边界是有意的：将来写蓝牙接收的
# 那一侧要往 bank 里写，它只需要 gif_bank.h，不该为此把 lvgl/fonts/i18n
# 整条树拖进去。
#
# 「分区里有哪些素材」不在这里，在 components/asset_store —— 那一层跟解码无关，
# 收字节的一侧需要它但不需要解码器。这里只回答「offset 处那个 bank 长什么样」。
#
# esp_new_jpeg 和 zlib 无条件列出，不做 CONFIG 开关：REQUIRES/PRIV_REQUIRES
# 是在 ESP-IDF 的早期 requirements 展开阶段求值的，那时 CONFIG_* 还没定义，
# 加了守卫只会静默展开成空（在 ui 组件上踩过一次）。两个库本来都已经在
# esp_lv_decoder 的依赖树里，链接器会丢掉没用到的那个。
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
