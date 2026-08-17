Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$esp32 = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$ui = Join-Path $esp32 'components/ui'

$retiredPaths = @(
    'pages/ui_page_home.c',
    'pages/ui_page_home.h',
    'pages/ui_page_home_wallpaper.c',
    'pages/ui_page_home_wallpaper.h',
    'pages/ui_page_home_panel.c',
    'pages/ui_page_home_panel.h',
    'pages/ui_page_settings.c',
    'pages/ui_page_settings.h',
    'apps/wallpaper/wallpaper_rgb565_blit.c',
    'apps/wallpaper/wallpaper_rgb565_blit.h'
)
foreach ($relativePath in $retiredPaths) {
    if (Test-Path -LiteralPath (Join-Path $ui $relativePath)) {
        throw "Retired Home/Settings/compositor path remains: $relativePath"
    }
}

$productionUi = @(
    Get-ChildItem -LiteralPath (Join-Path $esp32 'components') -Recurse -File |
        Where-Object { $_.Extension -in @('.c', '.h') } |
        ForEach-Object {
            Get-Content -Raw -LiteralPath $_.FullName
        }
) -join "`n"
foreach ($retiredToken in @(
    'bsp_display_set_rgb565_pre_submit_callback',
    'wallpaper_rgb565_copy_rect_under_nonzero'
)) {
    if ($productionUi.Contains($retiredToken)) {
        throw "Retired Wallpaper compositor token remains: $retiredToken"
    }
}

$pmHeader = Get-Content -Raw (Join-Path $ui 'common/lv_lib_pm.h')
$pmSource = Get-Content -Raw (Join-Path $ui 'common/lv_lib_pm.c')
$gestureHeader = Get-Content -Raw (Join-Path $ui 'common/gesture_router.h')
$gestureSource = Get-Content -Raw (Join-Path $ui 'common/gesture_router.c')
$metricsHeader = Get-Content -Raw (Join-Path $ui 'common/ui_metrics.h')
$metricsSource = Get-Content -Raw (Join-Path $ui 'common/ui_metrics.c')
$wallpaperSurface = Get-Content -Raw (
    Join-Path $ui 'apps/wallpaper/wallpaper_surface.c')
$wallpaperController = Get-Content -Raw (
    Join-Path $ui 'apps/wallpaper/wallpaper_controller.c')
$wallpaperApp = Get-Content -Raw (
    Join-Path $ui 'apps/wallpaper/wallpaper_app.c')
$launcher = Get-Content -Raw (Join-Path $ui 'pages/ui_page_launcher.c')
$startup = Get-Content -Raw (Join-Path $ui 'pages/ui_page_startup.c')
$lifecycle = Get-Content -Raw (Join-Path $ui 'common/ui_page_lifecycle.c')
$uiSource = Get-Content -Raw (Join-Path $ui 'ui.c')
$globalSettings = Get-Content -Raw (
    Join-Path $ui 'pages/ui_global_settings_sheet.c')
$globalSettingsBridge = Get-Content -Raw (
    Join-Path $ui 'pages/ui_global_settings_bridge.c')
$uiCmake = Get-Content -Raw (Join-Path $ui 'CMakeLists.txt')
$appRegistry = Get-Content -Raw (Join-Path $ui 'common/app_registry.c')
$modal = Get-Content -Raw (
    Join-Path $ui 'pages/ui_wallpaper_rebind_modal.c')
$wallpaperView = Get-Content -Raw (
    Join-Path $ui 'apps/wallpaper/wallpaper_view.c')
$wallpaperViewHeader = Get-Content -Raw (
    Join-Path $ui 'apps/wallpaper/wallpaper_view.h')
$pomodoroView = Get-Content -Raw (
    Join-Path $ui 'apps/pomodoro/pomodoro_view.c')
$pageTransition = Get-Content -Raw (
    Join-Path $ui 'animations/common/page_transition.c')

$pageShape = [regex]::Match(
    $pmHeader,
    '(?s)typedef\s+struct\s*\{(?<Body>.*?)\}\s*lv_lib_pm_page_t\s*;')
if (-not $pageShape.Success -or
    [regex]::Matches($pageShape.Groups['Body'].Value, ';').Count -ne 4) {
    throw 'Generic page descriptor must remain exactly four fields'
}

foreach ($contract in @(
    'LV_LIB_PM_TRANSITION_NONE', 'LV_LIB_PM_TRANSITION_LEFT',
    'LV_LIB_PM_TRANSITION_RIGHT', 'LV_LIB_PM_TRANSITION_UP',
    'LV_LIB_PM_TRANSITION_DOWN', 'lv_lib_pm_goto_root_ex',
    'lv_lib_pm_push_ex', 'lv_lib_pm_pop_ex'
)) {
    if (-not ($pmHeader + $pmSource).Contains($contract)) {
        throw "Directional page-manager contract missing: $contract"
    }
}
foreach ($animation in @(
    'LV_SCR_LOAD_ANIM_MOVE_LEFT', 'LV_SCR_LOAD_ANIM_MOVE_RIGHT',
    'LV_SCR_LOAD_ANIM_MOVE_TOP', 'LV_SCR_LOAD_ANIM_MOVE_BOTTOM'
)) {
    if (-not $pmSource.Contains($animation)) {
        throw "Directional screen animation missing: $animation"
    }
}
if ($pmSource -notmatch 'flush_pending_destroy\s*\(') {
    throw 'Page manager lost pending-destroy ownership'
}
if ($pmHeader -notmatch 'lv_lib_pm_set_resident_root\s*\(' -or
    $pmSource -notmatch 'LV_EVENT_SCREEN_UNLOADED' -or
    $pmSource -notmatch 's_resident_hide_owed' -or
    $uiSource -notmatch
        'lv_lib_pm_set_resident_root\s*\(\s*"launcher"\s*,\s*NULL') {
    throw 'Launcher is not the resident root'
}
if ($pmSource -notmatch
        '(?s)bool\s+lv_lib_pm_transition_active\s*\([^)]*\)\s*\{.*?s_destroy_timer\s*!=\s*NULL\s*\|\|\s*s_resident_hide_owed') {
    throw 'Resident hide handoff is not part of the transition input fence'
}
if ($pmSource -notmatch '(?s)lv_timer_create\s*\(.*?if\s*\(transition_timer\s*==\s*NULL\).*?return\s+ESP_ERR_NO_MEM.*?will_leave') {
    throw 'Transition completion ownership is not allocated before navigation acceptance'
}
if ($pmSource -notmatch '(?s)lv_display_get_screen_loading.*?lv_anim_refr_now') {
    throw 'Rapid reverse navigation is not synchronized with LVGL screen loading'
}

foreach ($arena in @(
    'GESTURE_ROUTER_DIRECTION_LOCK_PX 12', 'GESTURE_OWNER_MODAL',
    'GESTURE_OWNER_SETTINGS_SHEET', 'GESTURE_OWNER_LAUNCHER',
    'GESTURE_OWNER_WALLPAPER', 'GESTURE_OWNER_PAGE',
    'gesture_router_press', 'gesture_router_update',
    'gesture_router_release', 'gesture_router_cancel',
    'gesture_router_press_lost', 'gesture_router_indev_reset'
)) {
    if (-not ($gestureHeader + $gestureSource).Contains($arena)) {
        throw "Single-owner gesture arena missing: $arena"
    }
}
if ($gestureSource -notmatch '(?s)modal_capture.*?current_capture.*?sheet_control_hit.*?sheet_open.*?started_in_bottom.*?GESTURE_OWNER_WALLPAPER.*?GESTURE_OWNER_PAGE') {
    throw 'Gesture arena priority is not explicit and ordered'
}
if ($gestureSource -match 'started_in_top') {
    throw 'Page-local gesture router still competes with global top-edge Settings ownership'
}
if ($globalSettings -notmatch
        '(?s)lv_obj_t\s*\*top\s*=\s*lv_layer_top\s*\(\s*\).*?s_sensor\s*=\s*lv_obj_create\s*\(\s*top\s*\)' -or
    $globalSettings -notmatch
        'GESTURE_ROUTER_DIRECTION_LOCK_PX') {
    throw 'Global Settings does not own the top-layer 12px gesture sensor'
}
if ($uiSource -notmatch
        '(?s)ui_global_settings_sheet_init\s*\(\s*ui_global_settings_bridge_callbacks\s*\(\s*\)\s*\)' -or
    $globalSettingsBridge -notmatch
        '(?s)obscured_changed.*?wallpaper_controller_visit_active\s*\(.*?wallpaper_controller_set_settings_obscured' -or
    $globalSettingsBridge -match 'wallpaper_root') {
    throw 'ui_init does not install global Settings with attached Wallpaper obscuring'
}
if ($uiCmake -notmatch '"pages/ui_global_settings_bridge\.c"') {
    throw 'UI component does not compile the global Settings bridge'
}
if ($modal -notmatch
        'ui_global_settings_sheet_set_modal_blocked\s*\(\s*true\s*\)' -or
    $modal -notmatch
        'ui_global_settings_sheet_set_modal_blocked\s*\(\s*false\s*\)') {
    throw 'Rebind modal does not explicitly outrank the global Settings sensor'
}
if ($uiSource -notmatch
        '(?s)app_registry_route_state\s*\(\s*&(?:msg|message)\s*\).*?(?:msg|message)\.type\s*==\s*APP_UI_STATE_WALLPAPER.*?ui_wallpaper_rebind_modal_state\s*\(\s*&(?:msg|message)\s*\)' -or
    $modal -notmatch
        '(?s)ui_global_settings_sheet_set_modal_blocked\s*\(\s*true\s*\)\s*;\s*if\s*\(\s*!valid\s*\(\s*s_overlay\s*\)\s*&&\s*!ui_global_settings_bridge_prepare_wallpaper_modal\s*\(\s*\)\s*\).*?if\s*\(\s*!create_modal\s*\(\s*\)\s*\)' -or
    $globalSettingsBridge -notmatch
        '(?s)ui_global_settings_bridge_prepare_wallpaper_modal.*?wallpaper_controller_visit_active\s*\(\s*\).*?wallpaper_controller_prepare_modal_preemption\s*\(\s*\)') {
    throw 'Wallpaper state must settle controller/view before modal construction'
}
if ($wallpaperController -notmatch
        '(?s)wallpaper_controller_set_settings_obscured\s*\([^)]*\)\s*\{\s*if\s*\(\s*!wallpaper_controller_visit_active\s*\(\s*\)\s*\)\s*\{\s*return\s*;') {
    throw 'Late Settings callback can still obscure an inactive Wallpaper visit'
}
if ($wallpaperView -notmatch
        'ui_metrics_top_edge\s*\(\s*\)') {
    throw 'Wallpaper management does not reject reserved top-band fallthrough'
}
if ($wallpaperViewHeader -notmatch
        'WALLPAPER_VIEW_DIRECTION_LOCK_PX\s+GESTURE_ROUTER_DIRECTION_LOCK_PX') {
    throw 'Page-local wallpaper drag does not share the single axis lock'
}

foreach ($metric in @(
    'lv_display_get_horizontal_resolution',
    'lv_display_get_vertical_resolution',
    'ui_metrics_width', 'ui_metrics_height',
    'ui_metrics_top_edge', 'ui_metrics_bottom_edge',
    'ui_metrics_round_safe_size'
)) {
    if (-not ($metricsHeader + $metricsSource).Contains($metric)) {
        throw "Runtime display metric missing: $metric"
    }
}
if (-not $uiCmake.Contains('common/ui_metrics.c')) {
    throw 'ui_metrics.c is not registered in the UI component'
}

if ($startup -notmatch 'lv_lib_pm_goto_root_ex\s*\(\s*"launcher"') {
    throw 'Startup does not finish at Launcher'
}
if ($launcher -notmatch '(?s)lv_lib_pm_push_ex\s*\(.*?LV_LIB_PM_TRANSITION_LEFT') {
    throw 'Launcher does not push apps left'
}
if ($launcher -match 'lv_lib_pm_pop_ex\s*\(\s*LV_LIB_PM_TRANSITION_DOWN' -or
    $launcher -match 'goto_root_ex\s*\(\s*"wallpaper"') {
    throw 'Launcher still exits downward to a Wallpaper root'
}
if ($launcher -notmatch '(?s)owner\s*!=\s*GESTURE_OWNER_NONE.*?s_consume_trailing_click\s*=\s*true.*?lv_indev_wait_release') {
    throw 'Launcher axis-lock sequences can still fall through to app CLICKED'
}
foreach ($controllerPath in @(
    'apps/weather/weather_controller.c',
    'apps/pomodoro/pomodoro_controller.c',
    'apps/codex_usage/codex_usage_controller.c',
    'apps/wallpaper/wallpaper_controller.c'
)) {
    $controller = Get-Content -Raw (Join-Path $ui $controllerPath)
    if ($controller -notmatch
            'lv_lib_pm_pop_ex\s*\(\s*LV_LIB_PM_TRANSITION_RIGHT') {
        throw "App exit is not a symmetric right pop: $controllerPath"
    }
    if ($controller -match 'lv_lib_pm_goto_direct\s*\(\s*"launcher"') {
        throw "App exit still clears the root stack: $controllerPath"
    }
    if ($controller -notmatch
            'ESP_ERR_NOT_FOUND' -or
        $controller -notmatch
            'lv_lib_pm_goto_root_ex\s*\(\s*"launcher"') {
        throw "App NOT_FOUND fallback is not Launcher: $controllerPath"
    }
    $destroyName = [IO.Path]::GetFileNameWithoutExtension($controllerPath)
    $destroyName = $destroyName -replace '_controller$', ''
    $destroy = [regex]::Match(
        $controller,
        "(?ms)^void ${destroyName}_controller_destroy\s*\([^)]*\)\s*\{" +
        '(?<Body>.*?)^\}')
    $destroyBusinessPattern =
        'APP_UI_CMD_|deactivate_session\s*\(|post_radio_stop\s*\(|preview_stop\s*\('
    if (-not $destroy.Success -or
        $destroy.Groups['Body'].Value -match $destroyBusinessPattern) {
        throw "Delayed destroy still performs app business lifecycle: $controllerPath"
    }
}
if ($wallpaperApp -notmatch '(?s)\.name\s*=\s*"wallpaper".*?\.build\s*=\s*wallpaper_controller_build' -or
    $wallpaperApp.Contains(('wallpaper_' + 'manage'))) {
    throw 'Wallpaper app is not the ordinary single page'
}
if ($uiSource -match '\bwallpaper_app_state\s*\(' -or
    $wallpaperController -notmatch '\bwallpaper_controller_visit_active\s*\(') {
    throw 'Wallpaper inactive state can reach page runtime'
}
foreach ($nativeToken in @(
    'wallpaper_surface_build', 'wallpaper_surface_render',
    'wallpaper_surface_set_frame')) {
    if (-not $wallpaperView.Contains($nativeToken)) {
        throw "Wallpaper management does not use native surface API: $nativeToken"
    }
}
if ($wallpaperView -match
        'bsp_display_set_rgb565_pre_submit_callback|compose_rgb565_before_submit|wallpaper_rgb565_blit') {
    throw 'Wallpaper management retains the display pre-submit compositor'
}
if ([regex]::Matches($wallpaperSurface, 'lv_image_create\s*\(').Count -lt 3 -or
    $wallpaperController -notmatch
        '(?s)wallpaper_view_surface\s*\(.*?wallpaper_runtime_attach\s*\(\s*&s_runtime\s*,\s*wallpaper_view_surface\s*\(\s*\)') {
    throw 'Wallpaper is not physically attached to three native LVGL images'
}
if ($lifecycle -notmatch '(?s)will_leave.*?deactivate' -or
    $lifecycle -notmatch '(?s)did_enter.*?activate') {
    throw 'Composite lifecycle observer no longer owns app activation'
}
if ($lifecycle -notmatch
        '(?s)s_global\.will_leave.*?s_resident\.will_leave.*?deactivate' -or
    $uiSource -notmatch
        '(?s)global_settings_page_will_leave.*?ui_global_settings_sheet_close.*?ui_page_lifecycle_install_global') {
    throw 'Page transition does not settle global Settings before local lifecycle'
}
if ($uiSource -match 'lv_lib_pm_set_observer\s*\(') {
    throw 'ui.c installed a competing page-manager observer'
}
if ($appRegistry -match 'lv_lib_pm_set_observer\s*\(') {
    throw 'App registry installed a competing page-manager observer'
}

$sheet = Get-Content -Raw (Join-Path $ui 'common/lv_lib_sheet.c')
$navigationText = $pmSource + $gestureSource + $launcher +
    $startup + $lifecycle + $sheet + $globalSettings + $wallpaperSurface + $modal +
    $wallpaperView + $pomodoroView + $pageTransition
if ($navigationText -match '(?<![0-9])(?:464|466)(?![0-9])') {
    throw 'Navigation/gesture code retains a literal 464/466 metric'
}

Write-Output 'EEBADGE_HOME_NAVIGATION_OK root=launcher stack=app transitions=4 arena=single threshold=12 metrics=runtime management=native'
