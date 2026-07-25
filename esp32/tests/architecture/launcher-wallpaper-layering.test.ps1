Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$uiRoot = Join-Path $projectRoot 'components/ui'
$launcher = Get-Content -Raw -LiteralPath (
    Join-Path $uiRoot 'pages/page_launcher.c')
$controller = Get-Content -Raw -LiteralPath (
    Join-Path $uiRoot 'apps/wallpaper/wallpaper_controller.c')
$view = Get-Content -Raw -LiteralPath (
    Join-Path $uiRoot 'apps/wallpaper/wallpaper_view.c')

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
