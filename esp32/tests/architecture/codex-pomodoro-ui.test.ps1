Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$pomodoroView = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'components/ui/apps/pomodoro/pomodoro_view.c')
$pomodoroController = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'components/ui/apps/pomodoro/pomodoro_controller.c')
$codexView = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'components/ui/apps/codex_usage/codex_usage_view.c')
$codexController = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'components/ui/apps/codex_usage/codex_usage_controller.c')

foreach ($copy in @(
    'Focus', 'Short Break', 'Long Break', 'Set duration',
    'minutes', 'Start', 'Pause'
)) {
    if (-not $pomodoroView.Contains($copy)) {
        throw "Pomodoro English copy missing: $copy"
    }
}
if ($pomodoroView -notmatch 'LV_EVENT_RELEASED' -or
    $pomodoroView -match 'LV_EVENT_VALUE_CHANGED') {
    throw 'Pomodoro roller must commit only after release'
}
if ($pomodoroController -notmatch 'APP_UI_CMD_POMODORO_SET_DURATION' -or
    $pomodoroController -notmatch 'lv_async_call' -or
    $pomodoroController -match
        '#\s*include\s*[<"].*(?:pomodoro_state|provider)') {
    throw 'Pomodoro Controller crosses the typed-event boundary'
}

foreach ($copy in @(
    'Codex Usage', 'Current window', 'Today tokens',
    'Offline demo ready', 'Refresh demo'
)) {
    if (-not $codexView.Contains($copy)) {
        throw "Codex Usage English copy missing: $copy"
    }
}
if ($codexController -notmatch 'APP_UI_CMD_CODEX_USAGE_NEXT_PAGE' -or
    $codexController -notmatch 'APP_UI_CMD_CODEX_USAGE_REFRESH' -or
    ($codexView + $codexController) -match
        '(?i)#\s*include\s*[<"].*(?:wifi|bluetooth|http|service|provider)') {
    throw 'Codex Usage UI is not an offline typed-event consumer'
}

Write-Output 'EEBADGE_CODEX_POMODORO_OK offline=1 roller_commit=release language=english'
