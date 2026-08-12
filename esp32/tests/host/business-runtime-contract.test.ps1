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
    'task_runtime_route_ui_command(command, &sinks)',
    'xQueueOverwrite((QueueHandle_t)context, command)',
    's_wallpaper_page_queue, &command, 0) == pdTRUE',
    's_wallpaper_selection_queue, &command, 0) == pdTRUE',
    's_playback_stop_queue, &playback_stop, 0) == pdTRUE',
    's_playback_lifecycle_queue, &playback_intent, 0) == pdTRUE',
    's_radio_stop_queue, &radio_stop, 0) == pdTRUE',
    's_radio_lifecycle_queue, &radio_intent, 0) == pdTRUE',
    'task_runtime_command_order_after(',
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
if ($runtime -match '\(void\)\s*xQueueSend\s*\(') {
    throw 'Business runtime must not silently drop a lifecycle command'
}
$pageReceive = $compact.IndexOf(
    's_wallpaper_page_queue, &command, 0) == pdTRUE')
$selectionReceive = $compact.IndexOf(
    's_wallpaper_selection_queue, &command, 0) == pdTRUE')
if ($pageReceive -lt 0 -or $selectionReceive -lt 0 -or
    $pageReceive -gt $selectionReceive -or
    ([regex]::Matches(
        $runtime, 'task_runtime_command_order_after\s*\(').Count -lt 2)) {
    throw 'Wallpaper lifecycle must preserve page and domain event order'
}

$weatherPaths = @(
    (Join-Path $projectRoot 'components/app/domain/weather/weather_state.c'),
    (Join-Path $projectRoot 'components/app/tasks/task_weather.c'),
    (Join-Path $projectRoot 'components/app/tasks/task_runtime.c')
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

$startup = [regex]::Match(
    $runtime,
    '(?s)esp_err_t\s+task_runtime_start\s*\(\s*' +
        'bool\s+persistence_available\s*\).*?^}',
    [Text.RegularExpressions.RegexOptions]::Multiline)
if (-not $startup.Success) {
    throw 'Could not locate task_runtime_start'
}
$queueCreate = $startup.Value.IndexOf('xQueueCreate(')
$handlerRegister = $startup.Value.IndexOf('app_event_handler_register(')
$runtimeTaskCreate = $startup.Value.IndexOf('xTaskCreate(')
$workerStart = $startup.Value.IndexOf('wallpaper_io_worker_start(')
if ($queueCreate -lt 0 -or $handlerRegister -lt 0 -or
    $runtimeTaskCreate -lt 0 -or $workerStart -lt 0 -or
    $queueCreate -gt $workerStart -or $handlerRegister -gt $workerStart -or
    $runtimeTaskCreate -gt $workerStart) {
    throw (
        'Business runtime must process and queue early UI commands before ' +
        'blocking Wallpaper worker startup')
}
if ($runtime -notmatch 'TaskHandle_t\s+s_runtime_task_handle\s*;' -or
    $runtime -notmatch '(?s)if\s*\(\s*s_runtime_task_handle\s*!=\s*NULL\s*\).*?vTaskDelete\s*\(\s*s_runtime_task_handle\s*\).*?s_runtime_task_handle\s*=\s*NULL\s*;') {
    throw 'Business runtime early-start task must be rollback-safe'
}

Write-Output 'EEBADGE_BUSINESS_RUNTIME_OK period_ms=20 handler=enqueue_only'
