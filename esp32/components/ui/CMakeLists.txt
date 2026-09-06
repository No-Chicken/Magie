idf_component_register(
    SRCS
        "ui.c"
        "common/lv_lib_pm.c"
        "common/lv_lib_animation.c"
        "common/ui_helpers.c"
        "ui_input.c"
        "common/ui_asset_picker.c"
        "common/ui_language.c"
        "common/ui_wallpaper.c"
        "common/lv_lib_sheet.c"
        "pages/system/ui_page_startup.c"
        "pages/home/ui_page_home.c"
        "pages/home/ui_page_home_panel.c"
        "pages/gif/ui_page_gif.c"
        "pages/system/ui_page_shutdown.c"
        "pages/system/ui_page_charge.c"
        "pages/settings/ui_page_settings.c"
        "pages/menu/ui_menu_host.c"
        "pages/menu/ui_menu_root.c"
        "pages/menu/ui_menu_model.c"
        "pages/menu/views/ui_menu_views.c"
        "subapps/ui_subapps.c"
        "subapps/ui_subapp_icons.c"
        "subapps/pomodoro/ui_menu_pomodoro.c"
        "subapps/codex_usage/ui_menu_codex_usage.c"
        "subapps/weather/ui_menu_weather.c"
        "subapps/weather/weather_art/weather_art.c"
        "pages/menu/views/ui_menu_transfer.c"
        "fonts/ui_font_iconfont96.c"
        "fonts/font_cjk_48.c"
        "fonts/font_cjk_36.c"
        "fonts/font_cjk_24.c"
        "fonts/font_cjk_18.c"
        "fonts/ui_fonts.c"
        "fonts/ui_font_iconfont48.c"
        "fonts/ui_font_iconfont32.c"
        "fonts/ui_font_iconfont36.c"
        "fonts/ui_font_iconfont128.c"
        "common/lv_i18n.c"
    INCLUDE_DIRS
        "."
        "include"
        "common"
        "pages"
        "fonts"
    REQUIRES lvgl bsp_eebadge app_bridge svc
    # gif_player 被 pages/ui_page_gif.c（播动画）和 common/ui_wallpaper.c（解静态
    # 图，静态图就是 frames=1 的 bank）用到；asset_store 是那两处查「素材在哪个
    # offset」的地方。都不出现在 ui 的任何公开头文件里 —— ui_wallpaper.h 对外只给
    # lv_image_dsc_t。
    # esp_timer 同理：GIF 页用 esp_timer_get_time() 当播放节奏的基准时钟。
    PRIV_REQUIRES gif_player asset_store esp_timer espressif__zlib)
