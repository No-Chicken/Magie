# asset_store 管理素材目录、分配和提交，不依赖解码器或 UI。
# 接收服务与播放端共享目录；bank 格式解析由 gif_player 负责。
idf_component_register(
    SRCS
        "asset_store.c"
    INCLUDE_DIRS
        "include"
    # esp_partition 走公开 REQUIRES 是因为 asset_store_open() 的实现要读分区；
    # 头文件本身只用 esp_err_t，所以这里没有像 gif_bank.h 那样的头文件传染问题，
    # 但公开列出让「谁依赖 asset_store 就能读分区」这件事保持显式。
    REQUIRES
        esp_partition)
