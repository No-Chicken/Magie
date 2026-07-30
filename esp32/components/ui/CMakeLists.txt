idf_component_register(
    SRCS
        "ui.c"
        "common/lv_lib_pm.c"
        "common/lv_lib_animation.c"
        "common/lv_i18n.c"
        "common/ui_helpers.c"
        "pages/ui_page_startup.c"
        "pages/ui_page_main.c"
        "pages/ui_page_settings.c"
        "fonts/font_cjk_20.c"
    INCLUDE_DIRS
        "."
        "include"
        "common"
        "pages"
        "fonts"
    REQUIRES lvgl bsp_eebadge app_events)
