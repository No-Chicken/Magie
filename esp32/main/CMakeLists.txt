idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS "."
    # asset_store 而不是 gif_player：main 只调 asset_store_init()（开机读一次
    # 素材目录），解码是 ui 那边进页面才做的事。
    REQUIRES bsp_eebadge ui app app_bridge svc asset_store)
