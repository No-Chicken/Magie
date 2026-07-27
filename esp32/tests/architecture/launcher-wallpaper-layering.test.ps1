Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$uiRoot = Join-Path $projectRoot 'components/ui'
$bspRoot = Join-Path $projectRoot 'components/bsp_eebadge'
$launcher = Get-Content -Raw -LiteralPath (
    Join-Path $uiRoot 'pages/page_launcher.c')
$controller = Get-Content -Raw -LiteralPath (
    Join-Path $uiRoot 'apps/wallpaper/wallpaper_controller.c')
$view = Get-Content -Raw -LiteralPath (
    Join-Path $uiRoot 'apps/wallpaper/wallpaper_view.c')
$viewHeader = Get-Content -Raw -LiteralPath (
    Join-Path $uiRoot 'apps/wallpaper/wallpaper_view.h')
$bspHeaderPath = Join-Path $bspRoot 'include/bsp_wallpaper_image.h'
$bspSourcePath = Join-Path $bspRoot 'bsp_wallpaper_image.c'
$bspCmake = Get-Content -Raw -LiteralPath (
    Join-Path $bspRoot 'CMakeLists.txt')
$bspHeader = if (Test-Path -LiteralPath $bspHeaderPath) {
    Get-Content -Raw -LiteralPath $bspHeaderPath
} else {
    ''
}
$bspSource = if (Test-Path -LiteralPath $bspSourcePath) {
    Get-Content -Raw -LiteralPath $bspSourcePath
} else {
    ''
}

if ($launcher -notmatch '\bapp_registry_(?:count|at)\b' -or
    $launcher -match 'wallpaper_(?:controller|view)|task_|domain/') {
    throw 'Launcher must use only public App descriptors'
}
if ($launcher -notmatch '\blv_indev_wait_release\s*\(') {
    throw 'Launcher swipe must suppress the trailing click before changing cards'
}
if ($launcher -notmatch 'LV_OBJ_FLAG_GESTURE_BUBBLE' -or
    $launcher -notmatch 'lv_obj_set_style_clip_corner\s*\(\s*s_surface\s*,\s*true') {
    throw 'Launcher surface must preserve the reviewed round-screen input boundary'
}
if ($controller -notmatch '\bapp_ui_command_post\b' -or
    $controller -match '#\s*include\s*[<"]wallpaper_state|wallpaper_repository|providers/') {
    throw 'Wallpaper controller must communicate only through typed events'
}
if ($view -match 'app_events|app_ui_command|wallpaper_state|wallpaper_repository') {
    throw 'Wallpaper View crosses into Controller or business state'
}
$uiWallpaper = $controller + "`n" + $view + "`n" + $viewHeader
if ($uiWallpaper -match (
        '(?i)#\s*include\s*[<"][^>"]*' +
        '(?:storage|repository|transfer|protocol|nimble|nvs|spiffs|' +
        'providers?|services?)[^>"]*[>"]')) {
    throw 'Wallpaper UI includes a provider, service, protocol, or storage leaf'
}
if ($controller -notmatch '#\s*include\s*[<"]bsp_wallpaper_image\.h[>"]' -or
    $controller -notmatch '\bbsp_wallpaper_image_load_rgb565\s*\(' -or
    $controller -notmatch '\bbsp_wallpaper_image_release\s*\(') {
    throw 'Wallpaper Controller does not own the BSP image lifetime'
}
if ($view -match '\bbsp_wallpaper_image_(?:load_rgb565|release)\s*\(' -or
    $view -match '\bblob_key\b') {
    throw 'Wallpaper View performs Flash I/O or interprets repository keys'
}
foreach ($contract in @(
    'void\s*\*\s*pixels\s*;',
    'size_t\s+bytes\s*;',
    'lv_image_dsc_t\s+descriptor\s*;',
    'esp_err_t\s+bsp_wallpaper_image_load_rgb565\s*\(',
    'void\s+bsp_wallpaper_image_release\s*\('
)) {
    if ($bspHeader -notmatch $contract) {
        throw "BSP Wallpaper image contract missing: $contract"
    }
}
foreach ($token in @(
    'BSP_WALLPAPER_RGB565_BYTES',
    '434312',
    'heap_caps_malloc',
    'MALLOC_CAP_SPIRAM',
    'MALLOC_CAP_8BIT',
    'eebadge_directory_context_init',
    'eebadge_directory_blob_store',
    'eebadge_blob_list',
    'eebadge_blob_read',
    'LV_COLOR_FORMAT_RGB565',
    'memset(image, 0, sizeof(*image))'
)) {
    if (-not ($bspHeader + $bspSource).Contains($token)) {
        throw "BSP Wallpaper validation/ownership missing: $token"
    }
}
if ($bspSource -notmatch (
        '(?s)"wp_".*?"\.bin".*?' +
        'BSP_WALLPAPER_BLOB_KEY_BYTES.*?' +
        "blob_key\[index\]\s*<\s*'0'.*?" +
        "blob_key\[index\]\s*>\s*'9'") -or
    $bspSource -notmatch (
        '(?s)reported_size\s*!=\s*BSP_WALLPAPER_RGB565_BYTES.*?' +
        'return\s+ESP_FAIL')) {
    throw 'BSP Wallpaper accepts a noncanonical key or non-exact blob'
}
if ($bspCmake -notmatch 'bsp_wallpaper_image\.c' -or
    $bspCmake -notmatch '(?s)PRIV_REQUIRES.*?eebadge_storage') {
    throw 'BSP Wallpaper image source is not bound to the storage leaf'
}
if ($controller -notmatch (
        'select\s*\(\s*uint32_t\s+item_id') -or
    $controller -notmatch (
        '(?s)items\[item_index\]\.item_id\s*==\s*item_id')) {
    throw 'Wallpaper selection is not resolved by stable item ID'
}
if ($controller -notmatch '\bcustom_capacity\b' -or
    $controller -match (
        '(?s)custom_capacity.{0,32}(?:==|<|<=|>|>=)\s*3U')) {
    throw 'Wallpaper gallery hard-codes the current custom capacity'
}
if ($controller -match '\bs_hidden_builtin_count\b' -or
    $controller -match '\bupdate_hidden_builtins\b') {
    throw 'Wallpaper gallery page projection depends on prior Controller state'
}
foreach ($copy in @(
    '"Pairing"', '"Advertising"', '"Ready"', '"Transferring"',
    '"Storage full"', '"Wallpaper unavailable"', '"Add from EEPaki"'
)) {
    if (-not $uiWallpaper.Contains($copy)) {
        throw "Wallpaper bounded English UI state missing: $copy"
    }
}
if ($controller -notmatch (
        '(?s)transfer_total_bytes\s*==\s*0U.*?' +
        '\(uint64_t\).*?transfer_received_bytes.*?/\s*' +
        '(?:state->)?transfer_total_bytes')) {
    throw 'Wallpaper transfer progress lacks zero/overflow guards'
}
foreach ($event in @(
    'LV_EVENT_PRESSED',
    'LV_EVENT_RELEASED',
    'LV_EVENT_PRESS_LOST',
    'LV_EVENT_INDEV_RESET',
    'LV_EVENT_CANCEL'
)) {
    if (-not $view.Contains($event)) {
        throw "Wallpaper accepted hold lifecycle regressed: $event"
    }
}
if ($controller -notmatch '\bpm_goto_direct\s*\(\s*"launcher"\s*\)') {
    throw 'Wallpaper direct hold-complete exit regressed'
}

function Assert-InDisc {
    param([double]$X, [double]$Y, [double]$Radius = 0)
    $distance = [Math]::Sqrt(
        [Math]::Pow($X - 233.0, 2) + [Math]::Pow($Y - 233.0, 2))
    if ($distance + $Radius -gt 233.0) {
        throw "Geometry escapes the physical disc: x=$X y=$Y radius=$Radius"
    }
}

Assert-InDisc -X 233 -Y 215 -Radius 105
foreach ($point in @(
    @(87,106), @(223,106), @(243,106), @(379,106),
    @(87,394), @(223,394), @(243,394), @(379,394)
)) {
    Assert-InDisc -X $point[0] -Y $point[1]
}

Write-Output 'EEBADGE_LAUNCHER_WALLPAPER_OK layering=1 disc_geometry=1'
