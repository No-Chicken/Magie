# asset_store：storage 分区里「有哪些素材」的目录。
#
# 为什么是独立组件、而不是留在 gif_player 里（它原来在那儿）：这一层回答的是
# 「分区里有几个素材、各自在哪个 offset、是图还是动画」，跟怎么解码没有从属
# 关系。壁纸能走同一条解码路径，是因为静态图在**格式**上是 frames=1 的 bank ——
# 那是格式复用，不构成职责归属。
#
# 拆开的实际收益在写入侧：蓝牙接收要往目录里写，它需要 asset_store.h，但完全
# 不需要解码器。留在 gif_player 里的话，一个只管收字节的模块会被迫拖进
# esp_new_jpeg + zlib 整条依赖树。
#
# 依赖方向是 gif_player -> asset_store（slot->offset 直接喂给 gif_bank_open()），
# 反过来不成立：这一层不认识 bank 的内部结构，也不该认识。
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
