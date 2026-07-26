Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$transportPath = Join-Path $projectRoot (
    'components/app/providers/ble/wallpaper/wallpaper_ble_transport.c')
$transportHeaderPath = Join-Path $projectRoot (
    'components/app/providers/ble/wallpaper/wallpaper_ble_transport.h')
$workerPath = Join-Path $projectRoot (
    'components/app/services/wallpaper/wallpaper_io_worker.c')
$runtimePath = Join-Path $projectRoot 'components/app/tasks/task_runtime.c'

function Get-CFunctionBody {
    param(
        [Parameter(Mandatory = $true)][string]$Text,
        [Parameter(Mandatory = $true)][string]$Name
    )

    $match = [regex]::Match(
        $Text,
        "(?s)\b$([regex]::Escape($Name))\s*\([^;]*?\)\s*\{")
    if (-not $match.Success) {
        throw "Missing function: $Name"
    }
    $open = $match.Index + $match.Length - 1
    $depth = 0
    for ($index = $open; $index -lt $Text.Length; ++$index) {
        if ($Text[$index] -eq '{') {
            ++$depth
        } elseif ($Text[$index] -eq '}') {
            --$depth
            if ($depth -eq 0) {
                return $Text.Substring($open, $index - $open + 1)
            }
        }
    }
    throw "Unterminated function: $Name"
}

$transport = Get-Content -Raw -LiteralPath $transportPath
$transportHeader = Get-Content -Raw -LiteralPath $transportHeaderPath
$worker = Get-Content -Raw -LiteralPath $workerPath
$runtime = Get-Content -Raw -LiteralPath $runtimePath
$failures = [Collections.Generic.List[string]]::new()

if ($transportHeader -notmatch '(?s)typedef\s+struct\s*\{.*uint64_t\s+session_epoch\s*;.*uint32_t\s+transport_generation\s*;.*\}\s*wallpaper_ble_event_t') {
    $failures.Add(
        'BLE callback values lack uint64 session epoch and transport generation')
}
foreach ($token in @(
    '_Atomic uint64_t active_session_epoch',
    '_Atomic uint32_t transport_generation',
    '_Atomic uint32_t connection_generation',
    '_Atomic uint32_t overflow_generation'
)) {
    if (-not $transportHeader.Contains($token)) {
        $failures.Add("Transport generation fence missing: $token")
    }
}
if ($transport -notmatch (
        '(?s)record_callback_overflow\s*\(.*?' +
        'overflow_generation.*?overflow_busy') -or
    $transport -notmatch (
        'record_callback_overflow\s*\(\s*transport\s*,\s*' +
        'event_value\.transport_generation\s*\)')) {
    $failures.Add('Coalesced BUSY overflow is not stamped by callback generation')
}
$takeEventBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_take_event')
if ($takeEventBody -notmatch (
        '(?s)overflow_generation.*?==\s*generation')) {
    $failures.Add('Worker accepts BUSY overflow from an obsolete generation')
}

$startBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_start_advertising')
$stopBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_stop_advertising')
if ($startBody -notmatch '\bxQueueReset\s*\(') {
    $failures.Add('OPEN does not drain stale BLE callback values')
}
if ($stopBody -notmatch '\bxQueueReset\s*\(') {
    $failures.Add('CLOSE does not drain stale BLE callback values')
}
if ($transport -notmatch '(?s)ble_gap_adv_start\s*\(.*?\(void\s*\*\)\s*\(uintptr_t\).*?transport_generation') {
    $failures.Add('GAP callback context does not capture the advertising generation')
}
if ($transport -notmatch '(?s)wallpaper_ble_gap_event_callback.*?transport_generation.*?connection_generation') {
    $failures.Add('GAP connection state is not fenced by its captured generation')
}

$transportEventBody = Get-CFunctionBody -Text $worker -Name (
    'handle_transport_event')
if ($transportEventBody -notmatch (
        'event->session_epoch\s*!=\s*worker->active_session_epoch')) {
    $failures.Add('Worker accepts BLE values from a different session epoch')
}
if ($transportEventBody -notmatch (
        'event->transport_generation\s*!=\s*' +
        'wallpaper_ble_transport_generation\s*\(')) {
    $failures.Add('Worker accepts BLE values from an obsolete transport generation')
}

$factoryResetBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_worker_factory_reset')
if ($factoryResetBody -match (
        'wallpaper_(?:ble_transport|repository|owner_store|transfer_service)_' +
        '(?:factory_reset|close)\s*\(')) {
    $failures.Add('Factory-reset caller directly mutates live worker-owned state')
}
if ($factoryResetBody -notmatch '\bxQueueSend\s*\(' -or
    $factoryResetBody -notmatch '\bxSemaphoreTake\s*\(') {
    $failures.Add('Factory reset is not a serialized worker request/response')
}
$workerTaskBody = Get-CFunctionBody -Text $worker -Name 'worker_task'
if ($workerTaskBody -notmatch (
        '(?s)xQueueReceive\s*\(\s*worker->reset_queue.*?' +
        'perform_factory_reset\s*\(')) {
    $failures.Add('Dedicated worker does not execute serialized reset requests')
}

if ($transportHeader -notmatch (
        'status_value\s*\[\s*WALLPAPER_STATUS_FRAME_BYTES\s*\]')) {
    $failures.Add('Status cache is not pinned to the exact 32-byte v1 frame')
}
$publishStatusBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_publish_status')
if ($publishStatusBody -notmatch (
        'length\s*!=\s*WALLPAPER_STATUS_FRAME_BYTES')) {
    $failures.Add('Status publication accepts non-v1 lengths')
}
if ($worker -notmatch (
        '(?s)publish_idle_status\s*\(.*?WALLPAPER_STATE_IDLE.*?' +
        'WALLPAPER_STATUS_FRAME_BYTES')) {
    $failures.Add('Worker lacks an exact 32-byte IDLE Status initializer')
}
if ($startBody -notmatch 'status_length\s*=\s*WALLPAPER_STATUS_FRAME_BYTES') {
    $failures.Add('OPEN does not restore an exact readable Status length')
}

$runtimeStartBody = Get-CFunctionBody -Text $runtime -Name (
    'task_runtime_start')
if ($runtimeStartBody -notmatch (
        '(?s)xTaskCreate\s*\(.*?!=\s*pdPASS.*?' +
        'rollback_runtime_start\s*\(')) {
    $failures.Add(
        'xTaskCreate rollback leaves the UI command handler registered')
}
if ($runtimeStartBody -match (
        '\(void\)\s*esp_event_handler_unregister\s*\(')) {
    $failures.Add('Runtime rollback ignores handler-unregister failure')
}
foreach ($token in @(
    's_command_handler_registered',
    'rollback_runtime_start'
)) {
    if (-not $runtime.Contains($token)) {
        $failures.Add("Repeated-init rollback state missing: $token")
    }
}

if ($failures.Count -gt 0) {
    throw "Task 6 review regressions ($($failures.Count)):`n$($failures -join "`n")"
}

Write-Output (
    'EEBADGE_WALLPAPER_BLE_REVIEW_OK generations=session+transport ' +
    'reset=serialized status=32-byte-idle rollback=unregistered')
