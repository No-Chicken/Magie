Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$view = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'components/ui/apps/weather/weather_view.c')
$controller = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'components/ui/apps/weather/weather_controller.c')
$animation = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'components/ui/animations/weather/weather_animation.c')

foreach ($symbol in @(
    'weather_paper_sun', 'weather_paper_cloud_bright',
    'weather_paper_cloud_overcast', 'weather_paper_cloud_storm',
    'weather_paper_raindrop', 'weather_paper_lightning',
    'weather_paper_snowflake', 'weather_paper_fog_far',
    'weather_paper_error_cloud'
)) {
    if (-not $view.Contains($symbol)) {
        throw "Weather View misses a demo scene asset: $symbol"
    }
}
foreach ($command in @(
    'APP_UI_CMD_OPEN_APP', 'APP_UI_CMD_CLOSE_APP',
    'APP_UI_CMD_WEATHER_NEXT', 'APP_UI_CMD_WEATHER_PREVIOUS'
)) {
    if (-not $controller.Contains($command)) {
        throw "Weather lifecycle/gesture command missing: $command"
    }
}
if ($view -match '#\s*include\s*[<"].*(?:provider|service|weather_state)' -or
    $animation -match '#\s*include\s*[<"].*(?:provider|service|app_events|weather_state)') {
    throw 'Weather View/animation crosses into business logic'
}
if ($view -notmatch 'UI_FONT_58' -or
    $view -notmatch 'weather_paper_cloud_bright') {
    throw 'Weather View is not using the latest large visual baseline'
}

Write-Output 'EEBADGE_WEATHER_UI_OK scenes=8 lifecycle=managed language=english'
