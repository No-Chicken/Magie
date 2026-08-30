# lv_i18n.h/.c are generated from i18n/strings.csv (single source of truth for
# UI strings, see i18n/gen_i18n.py) instead of being hand-maintained -- adding
# a phrase/language only touches the CSV, and a missing translation is a hard
# build failure instead of a silent empty string at runtime.
#
# Generated into common/ (not build/) on purpose: that's the same place the
# file always lived, so editors/clangd resolve #include "lv_i18n.h" as soon as
# the generator has run once (`idf.py build`, or standalone for a quick local
# refresh: `python i18n/gen_i18n.py i18n/strings.csv common`), without needing
# a full CMake configure to discover a build-dir include path. common/lv_i18n.h
# and common/lv_i18n.c are gitignored -- strings.csv is the only committed
# source of truth.
set(UI_I18N_CSV "${CMAKE_CURRENT_SOURCE_DIR}/i18n/strings.csv")
set(UI_I18N_GEN_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/i18n/gen_i18n.py")
set(UI_I18N_GEN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/common")
set(UI_I18N_GEN_H "${UI_I18N_GEN_DIR}/lv_i18n.h")
set(UI_I18N_GEN_C "${UI_I18N_GEN_DIR}/lv_i18n.c")

# add_custom_command()/idf_build_get_property() are not valid during ESP-IDF's
# early "requirements expansion" pass (each component's CMakeLists.txt is run
# in a restricted `cmake -P` script mode just to read REQUIRES/PRIV_REQUIRES) --
# guard them so only the real build invokes the generator.
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    idf_build_get_property(python PYTHON)

    add_custom_command(
        OUTPUT "${UI_I18N_GEN_H}" "${UI_I18N_GEN_C}"
        COMMAND ${python} "${UI_I18N_GEN_SCRIPT}" "${UI_I18N_CSV}" "${UI_I18N_GEN_DIR}"
        DEPENDS "${UI_I18N_CSV}" "${UI_I18N_GEN_SCRIPT}"
        COMMENT "Generating lv_i18n.h/.c from strings.csv"
        VERBATIM)
endif()

# The wallpapers are ~434 KB of hex literals each, so they dominate compile
# time. Keep them out of SRCS entirely when disabled rather than relying on
# --gc-sections to drop them from the image: the goal of the switch is a faster
# build, and a discarded array still had to be compiled first.
if(CONFIG_EEBADGE_UI_DEMO_WALLPAPERS)
    set(UI_WALLPAPER_SRCS
        "images/img_wallpaper_1.c"
        "images/img_wallpaper_2.c"
        "images/img_wallpaper_3.c")
else()
    set(UI_WALLPAPER_SRCS "")
endif()

idf_component_register(
    SRCS
        "ui.c"
        "common/lv_lib_pm.c"
        "common/lv_lib_animation.c"
        "common/ui_helpers.c"
        "common/lv_lib_sheet.c"
        "pages/ui_page_startup.c"
        "pages/ui_page_home.c"
        "pages/ui_page_home_panel.c"
        "pages/ui_page_gif.c"
        "pages/ui_page_shutdown.c"
        "pages/ui_page_charge.c"
        "pages/ui_page_settings.c"
        "pages/ui_page_ota.c"
        "fonts/font_cjk_36.c"
        "fonts/font_cjk_24.c"
        "fonts/font_cjk_18.c"
        "fonts/ui_fonts.c"
        "fonts/ui_font_iconfont48.c"
        "fonts/ui_font_iconfont32.c"
        "fonts/ui_font_iconfont128.c"
        ${UI_WALLPAPER_SRCS}
        "${UI_I18N_GEN_C}"
    INCLUDE_DIRS
        "."
        "include"
        "common"
        "pages"
        "fonts"
        "images"
    REQUIRES lvgl bsp_eebadge app_bridge svc
    # gif_player 只被 pages/ui_page_gif.c 用到，不出现在 ui 的任何公开头文件里。
    # esp_timer 同理：GIF 页用 esp_timer_get_time() 当播放节奏的基准时钟。
    PRIV_REQUIRES gif_player esp_timer)
