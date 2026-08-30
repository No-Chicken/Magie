idf_component_register(
    SRCS
        "ui.c"
        "common/lv_lib_pm.c"
        "common/lv_lib_animation.c"
        "common/ui_page_lifecycle.c"
        "common/ui_helpers.c"
        "common/ui_metrics.c"
        "common/lv_lib_sheet.c"
        "common/app_registry.c"
        "common/gesture_router.c"
        "animations/common/page_transition.c"
        "animations/weather/weather_animation.c"
        "animations/pomodoro/pomodoro_animation.c"
        "animations/codex_usage/codex_usage_animation.c"
        "pages/ui_page_startup.c"
        "pages/ui_wallpaper_rebind_modal.c"
        "pages/ui_settings_panel.c"
        "pages/ui_global_settings_sheet.c"
        "pages/ui_global_settings_bridge.c"
        "pages/ui_page_launcher.c"
        "apps/wallpaper/wallpaper_app.c"
        "apps/wallpaper/wallpaper_controller.c"
        "apps/wallpaper/wallpaper_navigation_session_closer.c"
        "apps/wallpaper/wallpaper_runtime.c"
        "apps/wallpaper/wallpaper_surface.c"
        "apps/wallpaper/wallpaper_view.c"
        "apps/weather/weather_app.c"
        "apps/weather/weather_controller.c"
        "apps/weather/weather_view.c"
        "apps/pomodoro/pomodoro_app.c"
        "apps/pomodoro/pomodoro_controller.c"
        "apps/pomodoro/pomodoro_view.c"
        "apps/codex_usage/codex_usage_app.c"
        "apps/codex_usage/codex_usage_controller.c"
        "apps/codex_usage/codex_usage_view.c"
        "assets/weather/weather_paper_assets.c"
        "assets/wallpaper/wallpaper_assets.c"
        "assets/wallpaper/wallpaper_asset_registry.c"
        "fonts/eepaki_fonts.c"
        "fonts/eepaki_font_12.c"
        "fonts/eepaki_font_16.c"
        "fonts/eepaki_font_18.c"
        "fonts/eepaki_font_20.c"
        "fonts/eepaki_font_22.c"
        "fonts/eepaki_font_28.c"
        "fonts/eepaki_font_36.c"
        "fonts/eepaki_font_38.c"
        "fonts/eepaki_font_58.c"
        "fonts/font_cjk_36.c"
        "fonts/font_cjk_24.c"
        "fonts/font_cjk_18.c"
        "fonts/ui_fonts.c"
        "fonts/font_icon_32.c"
        "fonts/font_icon_28.c"
        "images/img_wallpaper_1.c"
        "images/img_wallpaper_2.c"
        "images/img_wallpaper_3.c"
        "common/lv_i18n.c"
    INCLUDE_DIRS
        "."
        "include"
        "common"
        "pages"
        "apps/wallpaper"
        "apps/weather"
        "apps/pomodoro"
        "apps/codex_usage"
        "fonts"
        "images"
        "assets/weather"
        "assets/wallpaper"
        "animations/common"
        "animations/weather"
        "animations/pomodoro"
        "animations/codex_usage"
    REQUIRES lvgl bsp_eebadge app_bridge svc wallpaper_animation
    PRIV_REQUIRES esp_timer)

target_compile_definitions(${COMPONENT_LIB} PRIVATE
    EEBADGE_NAVIGATION_TRACE=1)

# lv_i18n.h/.c are generated from i18n/strings.csv. Keep registration above
# literal/declarative for the architecture gate and perform generation only in
# ESP-IDF's real build pass.
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    idf_build_get_property(python PYTHON)
    add_custom_command(
        OUTPUT
            "${CMAKE_CURRENT_SOURCE_DIR}/common/lv_i18n.h"
            "${CMAKE_CURRENT_SOURCE_DIR}/common/lv_i18n.c"
        COMMAND ${python}
            "${CMAKE_CURRENT_SOURCE_DIR}/i18n/gen_i18n.py"
            "${CMAKE_CURRENT_SOURCE_DIR}/i18n/strings.csv"
            "${CMAKE_CURRENT_SOURCE_DIR}/common"
        DEPENDS
            "${CMAKE_CURRENT_SOURCE_DIR}/i18n/strings.csv"
            "${CMAKE_CURRENT_SOURCE_DIR}/i18n/gen_i18n.py"
        COMMENT "Generating lv_i18n.h/.c from strings.csv"
        VERBATIM)
endif()
