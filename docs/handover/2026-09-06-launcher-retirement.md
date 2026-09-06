# 2026-09-06 独立 Launcher 清理记录

当前产品使用 main Home/Sheet/MenuHost；旧 Launcher 不作为备用运行时保留。

## 删除与保留范围

- 删除 80 个旧 UI 文件：pages 根目录五组页面/浮层、四 APP 旧 app/controller/view、app_registry/gesture_router/ui_page_lifecycle/ui_metrics、独占 animations/assets、EEPaki 字体/锁文件/三个语料文件。
- 删除 11 组旧 UI host targets 与测试源码，完整删除对应 CMake source/options/include/run target 块，并清理 app-events-host 运行列表。
- 删除纯旧 UI 架构/资源测试、旧导航 trace parser/回归以及 verify-fonts 旧入口。
- 四个混合 UI/BSP/业务架构审计保留于 esp32/tests/historical，改为 .historical.ps1 后缀；调用立即抛出 RETIRED_LAUNCHER_AUDIT，未当成通过或跳过成功。
- 原 app_interaction_bindings_test.c 中独立 WALLPAPER_BSP_HOST_TEST 分支完整拆出为 wallpaper_bsp_image_test.c；原 BSP 目标与底层源码保留。
- 保留 main ui.c、Home/MenuHost/Sheet、lv_lib_pm/lv_lib_animation/lv_lib_sheet、ui_helpers/ui_input/ui_notify/ui_wallpaper/ui_asset_picker/i18n、CJK/iconfont/ui_fonts 字体角色。业务 domain/tasks/app_bridge 与旧 EEPA/transport/storage/player 底层组件保留。

## 来源导入与历史文档

source-lock.json/source-map.json 继续保存原始来源与 sourceSetSha256。import-source.ps1 仍读取并校验所有锁定来源字节，再跳过全部 40 条 components/ui/ 目标映射（25 adapt-required，15 unchanged），因此旧 unchanged 字体/资源不会因目标已删除而被重新导入，也不校验 main 新 UI 是否等于旧 UI 来源。非 UI 的导入规则与整套来源哈希校验保持不变。

当前 main 的 CMake、build.ps1、main-ui 回归和 i18n-generator 不调用此历史来源导入器。当前字体继续使用 generate_ui_fonts.ps1 和 strings.csv；旧 import-source 的 VerifyOnly 仍需可用的锁定来源仓库。source-integrity 中保留的旧 UI 文字路径用于来源映射及非法路径拒绝样例，不是读取已删除的生产 UI。

docs/architecture/firmware-architecture.md 与迁移 inventory 已加退役说明。旧 docs/superpowers 的设计和计划是执行当时的历史记录；其独立 Launcher/UI 段落不描述当前产品。

## 验证

- Fresh CMake configure/generate：esp32/.cache/host-tests/launcher-retirement-check，成功；所有剩余 host target 源文件可解析，无删除后悬空 CMake 引用。
- 仅构建并运行 wallpaper_bsp_image_test_run，成功：EEBADGE_WALLPAPER_BSP_OK exact=434312 invalid=10 lifetime=idempotent。
- 修改后的测试 runner/importer 及四份历史审计 PowerShell 语法解析成功。
- components、tools/ui_tests 与 host CMake 中旧 Launcher 路由/控制器/资源引用为零。
- 当前产品全套回归、双 profile 固件构建与提交由主任务负责；本清理子任务未访问硬件或提交。

## 原路径移除清单

以下为本次工作树中移除的原路径；其中四个 mixed audit 在 historical 目录保存了内容，BSP 测试分支已拆出，其他条目删除。
- `esp32/components/ui/animations/codex_usage/codex_usage_animation.c`
- `esp32/components/ui/animations/codex_usage/codex_usage_animation.h`
- `esp32/components/ui/animations/common/page_transition.c`
- `esp32/components/ui/animations/common/page_transition.h`
- `esp32/components/ui/animations/pomodoro/pomodoro_animation.c`
- `esp32/components/ui/animations/pomodoro/pomodoro_animation.h`
- `esp32/components/ui/animations/weather/weather_animation.c`
- `esp32/components/ui/animations/weather/weather_animation.h`
- `esp32/components/ui/apps/codex_usage/codex_usage_app.c`
- `esp32/components/ui/apps/codex_usage/codex_usage_app.h`
- `esp32/components/ui/apps/codex_usage/codex_usage_controller.c`
- `esp32/components/ui/apps/codex_usage/codex_usage_controller.h`
- `esp32/components/ui/apps/codex_usage/codex_usage_view.c`
- `esp32/components/ui/apps/codex_usage/codex_usage_view.h`
- `esp32/components/ui/apps/pomodoro/pomodoro_app.c`
- `esp32/components/ui/apps/pomodoro/pomodoro_app.h`
- `esp32/components/ui/apps/pomodoro/pomodoro_controller.c`
- `esp32/components/ui/apps/pomodoro/pomodoro_controller.h`
- `esp32/components/ui/apps/pomodoro/pomodoro_view.c`
- `esp32/components/ui/apps/pomodoro/pomodoro_view.h`
- `esp32/components/ui/apps/wallpaper/wallpaper_app.c`
- `esp32/components/ui/apps/wallpaper/wallpaper_app.h`
- `esp32/components/ui/apps/wallpaper/wallpaper_controller.c`
- `esp32/components/ui/apps/wallpaper/wallpaper_controller.h`
- `esp32/components/ui/apps/wallpaper/wallpaper_navigation_session_closer.c`
- `esp32/components/ui/apps/wallpaper/wallpaper_navigation_session_closer.h`
- `esp32/components/ui/apps/wallpaper/wallpaper_runtime.c`
- `esp32/components/ui/apps/wallpaper/wallpaper_runtime.h`
- `esp32/components/ui/apps/wallpaper/wallpaper_surface.c`
- `esp32/components/ui/apps/wallpaper/wallpaper_surface.h`
- `esp32/components/ui/apps/wallpaper/wallpaper_view.c`
- `esp32/components/ui/apps/wallpaper/wallpaper_view.h`
- `esp32/components/ui/apps/weather/weather_app.c`
- `esp32/components/ui/apps/weather/weather_app.h`
- `esp32/components/ui/apps/weather/weather_controller.c`
- `esp32/components/ui/apps/weather/weather_controller.h`
- `esp32/components/ui/apps/weather/weather_view.c`
- `esp32/components/ui/apps/weather/weather_view.h`
- `esp32/components/ui/assets/assets-lock.json`
- `esp32/components/ui/assets/wallpaper/source/eepaki_builtin.png`
- `esp32/components/ui/assets/wallpaper/tools/generate_wallpaper_asset.ps1`
- `esp32/components/ui/assets/wallpaper/wallpaper_asset_registry.c`
- `esp32/components/ui/assets/wallpaper/wallpaper_asset_registry.h`
- `esp32/components/ui/assets/wallpaper/wallpaper_assets.c`
- `esp32/components/ui/assets/wallpaper/wallpaper_assets.h`
- `esp32/components/ui/assets/weather/weather_paper_assets.c`
- `esp32/components/ui/assets/weather/weather_paper_assets.h`
- `esp32/components/ui/common/app_registry.c`
- `esp32/components/ui/common/app_registry.h`
- `esp32/components/ui/common/gesture_router.c`
- `esp32/components/ui/common/gesture_router.h`
- `esp32/components/ui/common/ui_metrics.c`
- `esp32/components/ui/common/ui_metrics.h`
- `esp32/components/ui/common/ui_page_lifecycle.c`
- `esp32/components/ui/common/ui_page_lifecycle.h`
- `esp32/components/ui/fonts/corpus/codex-usage-ui-corpus-v1.txt`
- `esp32/components/ui/fonts/corpus/launcher-ui-corpus-v1.txt`
- `esp32/components/ui/fonts/corpus/weather-ui-corpus-v2.txt`
- `esp32/components/ui/fonts/eepaki_font_12.c`
- `esp32/components/ui/fonts/eepaki_font_16.c`
- `esp32/components/ui/fonts/eepaki_font_18.c`
- `esp32/components/ui/fonts/eepaki_font_20.c`
- `esp32/components/ui/fonts/eepaki_font_22.c`
- `esp32/components/ui/fonts/eepaki_font_28.c`
- `esp32/components/ui/fonts/eepaki_font_36.c`
- `esp32/components/ui/fonts/eepaki_font_38.c`
- `esp32/components/ui/fonts/eepaki_font_58.c`
- `esp32/components/ui/fonts/eepaki_fonts.c`
- `esp32/components/ui/fonts/eepaki_fonts.h`
- `esp32/components/ui/fonts/font-lock.json`
- `esp32/components/ui/pages/ui_global_settings_bridge.c`
- `esp32/components/ui/pages/ui_global_settings_bridge.h`
- `esp32/components/ui/pages/ui_global_settings_sheet.c`
- `esp32/components/ui/pages/ui_global_settings_sheet.h`
- `esp32/components/ui/pages/ui_page_launcher.c`
- `esp32/components/ui/pages/ui_page_launcher.h`
- `esp32/components/ui/pages/ui_settings_panel.c`
- `esp32/components/ui/pages/ui_settings_panel.h`
- `esp32/components/ui/pages/ui_wallpaper_rebind_modal.c`
- `esp32/components/ui/pages/ui_wallpaper_rebind_modal.h`
- `esp32/tests/architecture/codex-pomodoro-ui.test.ps1`
- `esp32/tests/architecture/component-layering.test.ps1`
- `esp32/tests/architecture/display-performance.test.ps1`
- `esp32/tests/architecture/home-navigation-contract.test.ps1`
- `esp32/tests/architecture/launcher-wallpaper-layering.test.ps1`
- `esp32/tests/architecture/project-structure.test.ps1`
- `esp32/tests/architecture/simulator-interaction-parity.test.ps1`
- `esp32/tests/architecture/wallpaper-single-owner-navigation.test.ps1`
- `esp32/tests/architecture/wallpaper-value-contract.test.ps1`
- `esp32/tests/architecture/weather-ui-contract.test.ps1`
- `esp32/tests/bsp/display-performance.test.ps1`
- `esp32/tests/host/app_interaction_bindings_test.c`
- `esp32/tests/host/fakes/fake_ui_settings_services.c`
- `esp32/tests/host/gesture_arena_test.c`
- `esp32/tests/host/global_settings_sheet_test.c`
- `esp32/tests/host/home_navigation_test.c`
- `esp32/tests/host/page_manager_test.c`
- `esp32/tests/host/pomodoro_view_test.c`
- `esp32/tests/host/wallpaper_navigation_session_closer_test.c`
- `esp32/tests/host/wallpaper_rebind_modal_test.c`
- `esp32/tests/host/wallpaper_runtime_test.c`
- `esp32/tests/host/wallpaper_surface_test.c`
- `esp32/tests/host/wallpaper_view_footer_test.c`
- `esp32/tests/porting/ui-assets.test.ps1`
- `esp32/tests/workflow/navigation-trace-parser.test.ps1`
- `esp32/tools/fonts/verify-fonts.ps1`
- `esp32/tools/parse_navigation_trace.py`

## 主任务最终验证

Suite all 10/10、完整 app-events-host、eebadge_v1 与 eebadge_s3 构建均通过。AppBridge 旧 Launcher 命名/payload已删除，仅保留数值空槽，464 字节 ABI 通过编译断言。补充 Host fake 的 LVGL 兼容类型并强化主线页面生命周期测试。功能映射、修复和限制见 ../reports/2026-09-06-main-launcher-apps.md。
