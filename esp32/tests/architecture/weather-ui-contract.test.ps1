Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$view = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'components/ui/apps/weather/weather_view.c')
$viewHeader = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'components/ui/apps/weather/weather_view.h')
$controller = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'components/ui/apps/weather/weather_controller.c')
$uiSource = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'components/ui/ui.c')
$startup = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'components/ui/pages/ui_page_startup.c')
$wallpaperApp = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'components/ui/apps/wallpaper/wallpaper_app.c')
$stateHeader = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'components/app_events/include/eebadge/events/ui_state.h')
$commandHeader = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'components/app_events/include/eebadge/events/ui_command.h')
$animation = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'components/ui/animations/weather/weather_animation.c')
$assetsHeader = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'components/ui/assets/weather/weather_paper_assets.h')
$assetsLock = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'components/ui/assets/assets-lock.json') |
    ConvertFrom-Json

foreach ($symbol in @(
    'weather_paper_sun', 'weather_paper_cloud_bright',
    'weather_paper_cloud_overcast', 'weather_paper_cloud_storm',
    'weather_paper_raindrop', 'weather_paper_lightning',
    'weather_paper_snowflake', 'weather_paper_fog_far',
    'weather_paper_sun_integrated'
)) {
    if (-not $view.Contains($symbol)) {
        throw "Weather View misses a demo scene asset: $symbol"
    }
}
foreach ($command in @(
    'APP_UI_CMD_OPEN_APP', 'APP_UI_CMD_REQUEST_STATE',
    'APP_UI_CMD_CLOSE_APP', 'APP_UI_CMD_HOLD_BEGIN',
    'APP_UI_CMD_HOLD_RELEASE', 'APP_UI_CMD_HOLD_CANCEL'
)) {
    if (-not $controller.Contains($command)) {
        throw "Weather lifecycle/state command missing: $command"
    }
}
foreach ($event in @(
    'LV_EVENT_PRESSED', 'LV_EVENT_RELEASED', 'LV_EVENT_PRESS_LOST',
    'LV_EVENT_INDEV_RESET', 'LV_EVENT_CANCEL'
)) {
    if (-not $view.Contains($event)) {
        throw "Weather stable hold input is missing: $event"
    }
}
foreach ($retiredToken in @(
    'gesture_router_attach',
    'APP_UI_CMD_WEATHER_NEXT',
    'APP_UI_CMD_WEATHER_PREVIOUS',
    'scene_index',
    'scene_count',
    'Offline Demo',
    'Scene'
)) {
    if ($view.Contains($retiredToken) -or
        $viewHeader.Contains($retiredToken) -or
        $controller.Contains($retiredToken) -or
        $stateHeader.Contains($retiredToken) -or
        $commandHeader.Contains($retiredToken)) {
        throw "Weather permanent contract retains carousel/demo token: $retiredToken"
    }
}
if ($viewHeader -match 'gesture' -or
    $viewHeader -notmatch 'void\s*\(\*hold_begin\)\(void \*context\)' -or
    $viewHeader -notmatch 'void\s*\(\*hold_release\)\(void \*context\)' -or
    $viewHeader -notmatch 'void\s*\(\*hold_cancel\)\(void \*context\)' -or
    $viewHeader -notmatch 'weather_view_set_hold_progress') {
    throw 'Weather View callbacks must expose typed hold events and progress'
}
if ($view.Contains('LV_EVENT_LONG_PRESSED') -or
    $controller -match 'lv_lib_pm_goto\s*\(\s*"launcher"\s*\)') {
    throw 'Weather retains the immediate animated long-press exit shortcut'
}
if ($view -match 'lv_timer|elapsed|tick_get|now_ms|hold_started') {
    throw 'Weather View must not own timers or elapsed-time arithmetic'
}
if ($controller -notmatch
    'lv_lib_pm_pop_ex\s*\(\s*LV_LIB_PM_TRANSITION_RIGHT' -or
    $controller -notmatch
    'lv_lib_pm_goto_root_ex\s*\(\s*"launcher"') {
    throw 'Weather confirmed exit must pop right or fall back to Launcher root'
}
if ($uiSource -notmatch
        'lv_lib_pm_set_resident_root\s*\(\s*"launcher"\s*,\s*NULL' -or
    $startup -notmatch 'goto_root_ex\s*\(\s*"launcher"' -or
    $wallpaperApp -notmatch '\.name\s*=\s*"wallpaper"') {
    throw 'Weather does not share the Launcher-root single-Wallpaper shell'
}
if (($controller | Select-String -Pattern 'APP_UI_CMD_HOLD_CANCEL' -AllMatches).
    Matches.Count -lt 2) {
    throw 'Weather Controller must cancel hold from callback and leave'
}
if ($controller -notmatch
    '(?s)if\s*\(\s*content_changed\s*\).*?render\s*\(\s*\).*?else\s*\{.*?weather_view_set_hold_progress') {
    throw 'Weather hold-only state must update progress without rendering'
}
if ($view -notmatch 'lv_obj_set_size\s*\(\s*s_hold_arc\s*,\s*420\s*,\s*420\s*\)' -or
    -not $view.Contains('Hold to exit') -or
    -not $view.Contains('Release to exit')) {
    throw 'Weather hold overlay must use the reviewed 420px arc and English labels'
}
if ($view -notmatch 'build_scene\(parent,\s*state->condition\)') {
    throw 'Weather View does not select artwork from the session condition'
}
if ($view -notmatch 'APP_UI_WEATHER_STATUS_ERROR' -or
    -not $view.Contains('Weather unavailable')) {
    throw 'Weather View does not render the bounded English error state'
}
if ($view -match '#\s*include\s*[<"].*(?:provider|service|weather_state)' -or
    $animation -match '#\s*include\s*[<"].*(?:provider|service|app_events|weather_state)') {
    throw 'Weather View/animation crosses into business logic'
}
if ($view -notmatch 'UI_FONT_58' -or
    $view -notmatch 'weather_paper_cloud_bright') {
    throw 'Weather View is not using the latest large visual baseline'
}
foreach ($scale in @('448U', '416U', '400U', '288U')) {
    if (-not $view.Contains($scale)) {
        throw "Weather showcase misses reviewed large-scene scale: $scale"
    }
}
if ($view -notmatch 'LV_OBJ_FLAG_OVERFLOW_VISIBLE' -or
    -not $assetsHeader.Contains('weather_paper_sun_integrated')) {
    throw 'Weather showcase is missing the unclipped integrated large-scene artwork'
}
if ([string]$assetsLock.sourceCommit -cne
    '8c680fed0d8af7aadf08e38ac7f8d51e468fc04f') {
    throw 'Weather assets are not locked to the latest reviewed showcase commit'
}

Write-Output 'EEBADGE_WEATHER_UI_OK conditions=8 lifecycle=session language=english large_icons=1'
