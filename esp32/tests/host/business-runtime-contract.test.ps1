Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$runtimePath = Join-Path $projectRoot 'components/app/tasks/task_runtime.c'
if (-not (Test-Path -LiteralPath $runtimePath -PathType Leaf)) {
    throw "Missing business runtime task: $runtimePath"
}

$runtime = Get-Content -Raw -LiteralPath $runtimePath
$compact = $runtime -replace '\s+', ' '
foreach ($token in @(
    '#define TASK_RUNTIME_PERIOD_MS 20U',
    'xQueueSend(s_command_queue, command, 0)',
    'task_weather_tick(&s_weather, now_ms)',
    'task_pomodoro_tick(&s_pomodoro, now_ms)',
    'task_codex_usage_tick(&s_codex_usage, now_ms)',
    'task_wallpaper_tick(&s_wallpaper, now_ms)',
    'app_ui_post(&message)',
    'vTaskDelay(pdMS_TO_TICKS(TASK_RUNTIME_PERIOD_MS))'
)) {
    if (-not $compact.Contains(($token -replace '\s+', ' '))) {
        throw "Business runtime is missing non-blocking behavior: $token"
    }
}

$weatherPaths = @(
    (Join-Path $projectRoot 'components/app/domain/weather/weather_state.h'),
    (Join-Path $projectRoot 'components/app/domain/weather/weather_state.c'),
    (Join-Path $projectRoot 'components/app/tasks/task_weather.c'),
    (Join-Path $projectRoot 'components/app_events/include/eebadge/events/ui_command.h')
)
$weather = ($weatherPaths | ForEach-Object {
    Get-Content -Raw -LiteralPath $_
}) -join "`n"
foreach ($token in @(
    'WEATHER_ROTATE_INTERVAL_MS',
    'APP_UI_CMD_WEATHER_NEXT',
    'APP_UI_CMD_WEATHER_PREVIOUS',
    'weather_state_next',
    'weather_state_previous'
)) {
    if ($weather.Contains($token)) {
        throw "Weather business runtime retains carousel behavior: $token"
    }
}
foreach ($token in @(
    'weather_random_provider_fetch(&task->random, &snapshot)',
    'if (weather_state_is_open(&task->state))',
    'weather_state_open(&task->state, fetched ? &snapshot : NULL)'
)) {
    if (-not $weather.Contains($token)) {
        throw "Weather business runtime misses one-fetch open-session behavior: $token"
    }
}

$handler = [regex]::Match(
    $runtime,
    '(?s)static void command_event_handler\(.*?^}',
    [Text.RegularExpressions.RegexOptions]::Multiline)
if (-not $handler.Success) {
    throw 'Could not locate command_event_handler'
}
if ($handler.Value -match 'task_(?:weather|pomodoro|codex_usage|wallpaper)_') {
    throw 'esp_event handler performs business work instead of zero-wait enqueue'
}

Write-Output 'EEBADGE_BUSINESS_RUNTIME_OK period_ms=20 handler=enqueue_only'
