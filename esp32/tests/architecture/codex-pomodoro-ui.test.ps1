Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$pomodoroView = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'components/ui/apps/pomodoro/pomodoro_view.c')
$pomodoroViewHeader = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'components/ui/apps/pomodoro/pomodoro_view.h')
$pomodoroController = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'components/ui/apps/pomodoro/pomodoro_controller.c')
$codexView = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'components/ui/apps/codex_usage/codex_usage_view.c')
$codexController = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'components/ui/apps/codex_usage/codex_usage_controller.c')

foreach ($copy in @(
    'Pomodoro', 'Ready to focus', 'Focusing', 'Short break', 'Long break',
    'Session', 'Focus task', 'Set duration', 'Swipe digits to adjust',
    'Cancel', 'Confirm'
)) {
    if (-not $pomodoroView.Contains($copy)) {
        throw "Pomodoro English copy missing: $copy"
    }
}

$pomodoroContract = $pomodoroViewHeader + "`n" + $pomodoroView +
    "`n" + $pomodoroController
foreach ($assertion in @(
    @{ Name = 'runtime round-safe surface'; Pattern = 'ui_metrics_round_safe_size\s*\(\s*\)' },
    @{ Name = 'background color'; Pattern = '0x080D18' },
    @{ Name = 'track color'; Pattern = '0x24354F' },
    @{ Name = 'card color'; Pattern = '0x17243A' },
    @{ Name = 'focus accent'; Pattern = '0xFF6B4A' },
    @{ Name = 'break accent'; Pattern = '0x66E3FF' },
    @{ Name = '258 x 258 main arc'; Pattern = 'lv_obj_set_size\s*\([^;]*,\s*258\s*,\s*258\s*\)' },
    @{ Name = 'main arc y=92'; Pattern = 'LV_ALIGN_TOP_MID\s*,\s*0\s*,\s*92\s*\)' },
    @{ Name = '16 px arc width'; Pattern = 'lv_obj_set_style_arc_width\s*\([^;]*,\s*16\s*,' },
    @{ Name = 'main arc rotation 270'; Pattern = 'lv_arc_set_rotation\s*\([^;]*,\s*270\s*\)' },
    @{ Name = 'title widget'; Pattern = '(?i)\btitle(?:_label)?\b' },
    @{ Name = 'status widget'; Pattern = '(?i)\bstatus(?:_label)?\b' },
    @{ Name = 'timer widget'; Pattern = '(?i)\btimer(?:_label)?\b' },
    @{ Name = 'ordinal widget'; Pattern = '(?i)\bordinal(?:_label)?\b' },
    @{ Name = 'task widget'; Pattern = '(?i)\btask(?:_label)?\b' },
    @{ Name = 'primary widget'; Pattern = '(?i)\bprimary(?:_button|_label)?\b' },
    @{ Name = 'reset widget'; Pattern = '(?i)\breset(?:_button|_label)?\b' },
    @{ Name = 'four session dots'; Pattern = '(?i)(?:session_)?dots?\s*\[\s*4\s*\]' },
    @{ Name = 'four independent rollers'; Pattern = '(?i)(?:digit_)?rollers?\s*\[\s*4\s*\]' },
    @{ Name = 'settings overlay'; Pattern = '(?i)\bsettings_overlay\b' },
    @{ Name = 'persistent hidden settings overlay'; Pattern = 'LV_OBJ_FLAG_CLICKABLE\s*\|\s*LV_OBJ_FLAG_HIDDEN' },
    @{ Name = 'infinite rollers'; Pattern = 'LV_ROLLER_MODE_INFINITE' },
    @{ Name = 'roller momentum'; Pattern = 'LV_OBJ_FLAG_SCROLL_MOMENTUM' },
    @{ Name = 'roller elasticity'; Pattern = 'LV_OBJ_FLAG_SCROLL_ELASTIC' },
    @{ Name = 'centered roller snap'; Pattern = 'LV_SCROLL_SNAP_CENTER' },
    @{ Name = 'zero-duration confirmation guard'; Pattern = 'LV_STATE_DISABLED' }
)) {
    if ($pomodoroContract -notmatch $assertion.Pattern) {
        throw "Pomodoro Simulator contract missing: $($assertion.Name)"
    }
}
if ($pomodoroView -match '\blv_obj_clean\s*\(' -or
    $pomodoroView -match '\blv_async_call\s*\(') {
    throw 'Pomodoro View state rendering must update stable objects in place'
}
foreach ($terminalEvent in @('LV_EVENT_RELEASED', 'LV_EVENT_PRESS_LOST')) {
    $registration =
        'lv_obj_add_event_cb\s*\(\s*view->rollers\s*\[\s*index\s*\]\s*,' +
        '\s*settings_roller_terminal_cb\s*,\s*' + $terminalEvent
    if ($pomodoroView -notmatch $registration) {
        throw "Pomodoro roller validation missing: $terminalEvent"
    }
}
if ($pomodoroView -match
    'lv_obj_add_event_cb\s*\([^;]*LV_EVENT_VALUE_CHANGED') {
    throw 'Pomodoro roller VALUE_CHANGED must not register a commit handler'
}
$terminalHandler = [regex]::Match(
    $pomodoroView,
    '(?ms)^static void settings_roller_terminal_cb\s*\([^)]*\)\s*\{' +
    '(?<Body>.*?)^\}')
if (-not $terminalHandler.Success) {
    throw 'Pomodoro roller terminal validation handler missing'
}
$terminalBody = $terminalHandler.Groups['Body'].Value
if ($terminalBody -notmatch '\bupdate_settings_validity\s*\(' -or
    $terminalBody -match '(?:callbacks\s*\.\s*duration|selected_settings_seconds)') {
    throw 'Pomodoro roller terminal handler must only refresh validation'
}
if ($pomodoroController -notmatch 'APP_UI_CMD_POMODORO_SET_DURATION' -or
    $pomodoroController -match
        '#\s*include\s*[<"].*(?:pomodoro_state|provider)') {
    throw 'Pomodoro Controller crosses the typed-event boundary'
}

$pomodoroOwnerCount = [regex]::Matches(
    $pomodoroController, '\bstatic\s+pomodoro_view_t\s+\w+\s*;').Count
$pomodoroCreateCount = [regex]::Matches(
    $pomodoroController, '\bpomodoro_view_create\s*\(').Count
if ($pomodoroOwnerCount -ne 1 -or $pomodoroCreateCount -ne 1 -or
    $pomodoroController -notmatch '\bpomodoro_view_update\s*\(\s*&s_view' -or
    $pomodoroController -notmatch 'APP_UI_CMD_HOLD_CANCEL' -or
    $pomodoroController -notmatch 'APP_UI_CMD_POMODORO_PAUSE' -or
    $pomodoroController -notmatch 'APP_UI_CMD_POMODORO_SET_DURATION' -or
    $pomodoroController -notmatch
        'lv_lib_pm_pop_ex\s*\(\s*LV_LIB_PM_TRANSITION_RIGHT') {
    throw 'Pomodoro Controller must own and update one persistent typed View'
}
if ($pomodoroController -match
    '\bpomodoro_view_set_hold_progress\s*\(') {
    throw 'Pomodoro Controller must not apply hold progress twice'
}

$leaveHandler = [regex]::Match(
    $pomodoroController,
    '(?ms)^void pomodoro_controller_leave\s*\([^)]*\)\s*\{' +
    '(?<Body>.*?)^\}')
$destroyHandler = [regex]::Match(
    $pomodoroController,
    '(?ms)^void pomodoro_controller_destroy\s*\([^)]*\)\s*\{' +
    '(?<Body>.*?)^\}')
if (-not $leaveHandler.Success -or
    $leaveHandler.Groups['Body'].Value -notmatch
        'APP_UI_CMD_HOLD_CANCEL' -or
    -not $destroyHandler.Success -or
    $destroyHandler.Groups['Body'].Value -match
        'APP_UI_CMD_HOLD_CANCEL' -or
    $destroyHandler.Groups['Body'].Value -notmatch
        '\bdestroy_owned_face\s*\(\s*\)') {
    throw 'Pomodoro lifecycle must cancel on leave and destroy only its View'
}

$ownedFaceDestroy = [regex]::Match(
    $pomodoroController,
    '(?ms)^static void destroy_owned_face\s*\([^)]*\)\s*\{' +
    '(?<Body>.*?)(?=^static void post)')
if (-not $ownedFaceDestroy.Success -or
    $ownedFaceDestroy.Groups['Body'].Value -notmatch
        '\bif\s*\(\s*s_view_created\s*\)' -or
    $ownedFaceDestroy.Groups['Body'].Value -notmatch
        '\bpomodoro_view_destroy\s*\(\s*&s_view\s*\)' -or
    $ownedFaceDestroy.Groups['Body'].Value -notmatch
        '\blv_obj_delete\s*\(\s*s_face\s*\)') {
    throw 'Pomodoro owned View and face teardown must be idempotent'
}

$buildHandler = [regex]::Match(
    $pomodoroController,
    '(?ms)^void pomodoro_controller_build\s*\([^)]*\)\s*\{' +
    '(?<Body>.*?)(?=^void pomodoro_controller_destroy)')
if (-not $buildHandler.Success -or
    $buildHandler.Groups['Body'].Value -notmatch
        's_face\s*=\s*lv_obj_create\s*\(\s*screen\s*\)\s*;' -or
    $buildHandler.Groups['Body'].Value -notmatch
        'if\s*\(\s*s_face\s*==\s*NULL\s*\)\s*\{\s*return\s*;' -or
    $buildHandler.Groups['Body'].Value -notmatch
        'if\s*\(\s*!s_view_created\s*\)\s*\{\s*' +
        'destroy_owned_face\s*\(\s*\)') {
    throw 'Pomodoro Controller must cleanly handle face/View create failure'
}

$forbiddenPomodoro = @(
    '\blv_obj_clean\s*\(',
    '\blv_async_call\s*\(',
    '\brender_async\b',
    '\brender_with_callbacks\b',
    '\bpomodoro_view_render\s*\(',
    '\bpomodoro_view_stop\s*\(',
    '\bs_legacy_view\b',
    '\bs_legacy_hold_target\b',
    '\bpomodoro_view_set_hold_progress_legacy\b',
    '\bPOMODORO_HOLD_PROGRESS_SELECT\b'
)
foreach ($pattern in $forbiddenPomodoro) {
    if (($pomodoroController + "`n" + $pomodoroContract) -match $pattern) {
        throw "Pomodoro persistent View retains legacy surface: $pattern"
    }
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

Write-Output 'EEBADGE_CODEX_POMODORO_OK offline=1 roller_validation=release+press_lost language=english'
