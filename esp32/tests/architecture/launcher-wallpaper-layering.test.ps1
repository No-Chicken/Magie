Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$uiRoot = Join-Path $projectRoot 'components/ui'

function Read-UiFile {
    param([Parameter(Mandatory = $true)][string]$RelativePath)
    Get-Content -Raw -LiteralPath (Join-Path $uiRoot $RelativePath)
}

foreach ($relativePath in @(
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
)) {
    if (Test-Path -LiteralPath (Join-Path $uiRoot $relativePath)) {
        throw "Retired Wallpaper layering path remains: $relativePath"
    }
}

$launcher = Read-UiFile 'pages/ui_page_launcher.c'
$startup = Read-UiFile 'pages/ui_page_startup.c'
$controller = Read-UiFile 'apps/wallpaper/wallpaper_controller.c'
$runtime = Read-UiFile 'apps/wallpaper/wallpaper_runtime.c'
$runtimeHeader = Read-UiFile 'apps/wallpaper/wallpaper_runtime.h'
$root = Read-UiFile 'apps/wallpaper/wallpaper_root.c'
$surface = Read-UiFile 'apps/wallpaper/wallpaper_surface.c'
$view = Read-UiFile 'apps/wallpaper/wallpaper_view.c'
$wallpaperApp = Read-UiFile 'apps/wallpaper/wallpaper_app.c'
$globalSettings = Read-UiFile 'pages/ui_global_settings_sheet.c'
$settingsPanel = Read-UiFile 'pages/ui_settings_panel.c'
$rebindModal = Read-UiFile 'pages/ui_wallpaper_rebind_modal.c'
$assetRegistry = Read-UiFile 'assets/wallpaper/wallpaper_asset_registry.c'
$uiSource = Read-UiFile 'ui.c'
$uiCmake = Read-UiFile 'CMakeLists.txt'
$uiKconfigPath = Join-Path $uiRoot 'Kconfig'
$uiKconfig = if (Test-Path -LiteralPath $uiKconfigPath) {
    Get-Content -Raw -LiteralPath $uiKconfigPath
} else {
    ''
}

if ($launcher -notmatch '\bapp_registry_(?:count|at)\b' -or
    $launcher -match 'wallpaper_(?:controller|runtime|view)|task_|domain/') {
    throw 'Launcher must use only public App descriptors'
}
if ($launcher -notmatch '\blv_indev_wait_release\s*\(' -or
    $launcher -notmatch
        'lv_lib_pm_goto_root_ex\s*\(\s*"wallpaper"') {
    throw 'Launcher input does not suppress click and return to Wallpaper root'
}
if ($launcher -notmatch 'LV_OBJ_FLAG_GESTURE_BUBBLE' -or
    $launcher -notmatch
        'lv_obj_set_style_clip_corner\s*\(\s*s_surface\s*,\s*true') {
    throw 'Launcher round-screen input boundary regressed'
}

if ($wallpaperApp -notmatch '\.name\s*=\s*"wallpaper_manage"') {
    throw 'Launcher Wallpaper descriptor is not the management presentation'
}
if ($root -notmatch '\.name\s*=\s*"wallpaper"' -or
    $root -notmatch
        '(?s)wallpaper_runtime_attach\s*\(.*?WALLPAPER_PRESENTATION_BROWSE') {
    throw 'Wallpaper browse presentation is not the resident native root'
}
if ([regex]::Matches($surface, 'lv_image_create\s*\(').Count -lt 3 -or
    $view -notmatch 'wallpaper_surface_build\s*\(' -or
    $view -notmatch 'wallpaper_surface_render\s*\(' -or
    $view -notmatch 'wallpaper_surface_set_frame\s*\(') {
    throw 'Browse and management do not share the native three-image surface'
}

foreach ($shape in @(
    'wallpaper_cache_entry_t\s+entries\s*\[\s*WALLPAPER_RUNTIME_CACHE_SLOTS\s*\]\s*;',
    'uint32_t\s+desired_item_ids\s*\[\s*WALLPAPER_RUNTIME_CACHE_SLOTS\s*\]\s*;',
    'uint8_t\s+desired_count\s*;',
    'uint8_t\s+warm_cursor\s*;',
    'uint32_t\s+generation\s*;',
    'bool\s+warming\s*;',
    'bool\s+warm_scheduled\s*;',
    'bool\s+any_failed\s*;'
)) {
    if ($runtimeHeader -notmatch $shape) {
        throw "Shared Wallpaper runtime cache contract missing: $shape"
    }
}
if ($runtimeHeader -notmatch
        '(?m)^#define\s+WALLPAPER_RUNTIME_CACHE_SLOTS\s+3U\s*$' -or
    $runtime -notmatch 'bsp_wallpaper_image_load_rgb565\s*\(' -or
    $runtime -notmatch 'bsp_wallpaper_image_release\s*\(' -or
    $runtime -notmatch
        'lv_timer_create\s*\(\s*warm_timer_cb\s*,\s*WALLPAPER_RUNTIME_WARM_DELAY_MS') {
    throw 'Shared runtime does not own the bounded paced BSP image lifetime'
}
if ($controller -match
        'bsp_wallpaper_image_(?:load_rgb565|release)\s*\(' -or
    $controller -match 'wallpaper_image_cache_t\s+s_cache' -or
    $controller -notmatch '\bapp_ui_command_post\b') {
    throw 'Management Controller bypasses the shared runtime/typed-event boundary'
}

$productionWallpaper = $controller + "`n" + $runtime + "`n" + $root +
    "`n" + $surface + "`n" + $view
foreach ($retiredToken in @(
    'bsp_display_set_rgb565_pre_submit_callback',
    'compose_rgb565_before_submit',
    'wallpaper_rgb565_blit',
    'wallpaper_rgb565_copy_rect_under_nonzero'
)) {
    if ($productionWallpaper.Contains($retiredToken)) {
        throw "Retired Wallpaper compositor remains: $retiredToken"
    }
}

if ($startup -notmatch
        'lv_lib_pm_goto_root_ex\s*\(\s*"wallpaper"\s*,\s*LV_LIB_PM_TRANSITION_NONE' -or
    ($startup + $uiKconfig) -match
        'WALLPAPER_AUTOSTART|EEBADGE_WALLPAPER_AUTOSTART_DIAGNOSTICS') {
    throw 'Startup must enter Wallpaper directly without diagnostic autostart'
}
if ($uiSource -notmatch
        'lv_lib_pm_set_resident_root\s*\(\s*"wallpaper"' -or
    $uiSource -match 'ui_page_(?:home|settings)' -or
    $uiSource -notmatch
        'ui_global_settings_sheet_init\s*\(\s*ui_global_settings_bridge_callbacks') {
    throw 'UI registration retains a legacy Home/Settings owner'
}
foreach ($source in @(
    'apps/wallpaper/wallpaper_runtime.c',
    'apps/wallpaper/wallpaper_root.c',
    'apps/wallpaper/wallpaper_surface.c',
    'pages/ui_settings_panel.c',
    'pages/ui_global_settings_sheet.c'
)) {
    if (-not $uiCmake.Contains($source)) {
        throw "Unified UI source is not registered: $source"
    }
}
if ($uiCmake -match
        'ui_page_home|ui_page_settings|wallpaper_rgb565_blit') {
    throw 'UI component still registers a retired implementation'
}
if ($globalSettings -notmatch 'ui_settings_panel_create\s*\(' -or
    $settingsPanel -notmatch 'svc_settings_brightness_get\s*\(' -or
    $rebindModal -notmatch
        'ui_global_settings_sheet_set_modal_blocked\s*\(\s*true\s*\)') {
    throw 'Global Settings panel or modal ownership is incomplete'
}
if ([regex]::Matches(
        $assetRegistry, '\{"builtin/[^"\r\n]+",\s*&').Count -ne 4) {
    throw 'Wallpaper asset registry must contain four stable built-ins'
}

Write-Output (
    'EEBADGE_LAUNCHER_WALLPAPER_OK root=wallpaper management=wallpaper_manage ' +
    'runtime=typed-3-slot surface=lv_image settings=global legacy=absent')
