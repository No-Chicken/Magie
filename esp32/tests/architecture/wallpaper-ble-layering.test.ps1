Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$transportPath = Join-Path $projectRoot (
    'components/app/providers/ble/wallpaper/wallpaper_ble_transport.c')
$transportHeaderPath = Join-Path $projectRoot (
    'components/app/providers/ble/wallpaper/wallpaper_ble_transport.h')
$ownerPath = Join-Path $projectRoot (
    'components/app/providers/ble/wallpaper/wallpaper_owner_store.c')
$workerPath = Join-Path $projectRoot (
    'components/app/services/wallpaper/wallpaper_io_worker.c')
$workerHeaderPath = Join-Path $projectRoot (
    'components/app/services/wallpaper/wallpaper_io_worker.h')
$radioStartPath = Join-Path $projectRoot (
    'components/app/services/wallpaper/wallpaper_io_radio_start.c')
$runtimePath = Join-Path $projectRoot 'components/app/tasks/task_runtime.c'
$configPath = Join-Path $projectRoot 'sdkconfig.defaults'
$cmakePath = Join-Path $projectRoot 'components/app/CMakeLists.txt'

foreach ($path in @(
        $transportPath, $transportHeaderPath, $ownerPath,
        $workerPath, $workerHeaderPath, $radioStartPath)) {
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
        throw "Missing Wallpaper BLE production file: $path"
    }
}

function Get-CFunctionBody {
    param(
        [Parameter(Mandatory = $true)][string]$Text,
        [Parameter(Mandatory = $true)][string]$Name
    )

    $match = [regex]::Match(
        $Text,
        "(?s)\b$([regex]::Escape($Name))\s*\([^;]*?\)\s*\{")
    if (-not $match.Success) {
        throw "Missing callback function: $Name"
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
    throw "Unterminated callback function: $Name"
}

function Assert-BleSecurityContract {
    param(
        [Parameter(Mandatory = $true)][string]$Text
    )

    foreach ($token in @(
        'BLE_GATT_CHR_F_READ_ENC',
        'BLE_GATT_CHR_F_READ_AUTHEN',
        'BLE_GATT_CHR_F_WRITE_ENC',
        'BLE_GATT_CHR_F_WRITE_AUTHEN'
    )) {
        if (-not $Text.Contains($token)) {
            throw "Wallpaper BLE authenticated encryption missing: $token"
        }
    }
}

$config = Get-Content -Raw -LiteralPath $configPath
$requiredConfig = @(
    'CONFIG_BT_ENABLED=y',
    'CONFIG_BT_NIMBLE_ENABLED=y',
    'CONFIG_BT_NIMBLE_ROLE_PERIPHERAL=y',
    'CONFIG_BT_NIMBLE_GATT_SERVER=y',
    'CONFIG_BT_NIMBLE_SECURITY_ENABLE=y',
    'CONFIG_BT_NIMBLE_SM_LEGACY=n',
    'CONFIG_BT_NIMBLE_SM_SC=y',
    'CONFIG_BT_NIMBLE_SM_LVL=3',
    'CONFIG_BT_NIMBLE_SM_SC_ONLY=1',
    'CONFIG_BT_NIMBLE_NVS_PERSIST=y',
    'CONFIG_BT_NIMBLE_MAX_BONDS=1',
    'CONFIG_BT_NIMBLE_MAX_CONNECTIONS=1',
    'CONFIG_BT_NIMBLE_ROLE_CENTRAL=n',
    'CONFIG_BT_NIMBLE_ROLE_OBSERVER=n',
    'CONFIG_BT_NIMBLE_ROLE_BROADCASTER=n',
    'CONFIG_BT_NIMBLE_GATT_CLIENT=n',
    'CONFIG_BT_BLUEDROID_ENABLED=n'
)
foreach ($line in $requiredConfig) {
    if ($config -notmatch "(?m)^$([regex]::Escape($line))\s*$") {
        throw "Missing verified NimBLE configuration: $line"
    }
}

$transport = Get-Content -Raw -LiteralPath $transportPath
$transportHeader = Get-Content -Raw -LiteralPath $transportHeaderPath
$owner = Get-Content -Raw -LiteralPath $ownerPath
$worker = Get-Content -Raw -LiteralPath $workerPath
$workerHeader = Get-Content -Raw -LiteralPath $workerHeaderPath
$radioStart = Get-Content -Raw -LiteralPath $radioStartPath
$runtime = Get-Content -Raw -LiteralPath $runtimePath
$cmake = Get-Content -Raw -LiteralPath $cmakePath
$allBle = $transport + "`n" + $transportHeader
Assert-BleSecurityContract -Text $transport

if (-not $workerHeader.Contains('#include "tasks/task_wallpaper.h"')) {
    throw 'Wallpaper worker header must use the component-root task include'
}

foreach ($uuid in @(
    'A7E50000-7D3B-4F62-8A71-42E0C6B2E001',
    'A7E50001-7D3B-4F62-8A71-42E0C6B2E001',
    'A7E50002-7D3B-4F62-8A71-42E0C6B2E001',
    'A7E50003-7D3B-4F62-8A71-42E0C6B2E001',
    'A7E50004-7D3B-4F62-8A71-42E0C6B2E001'
)) {
    if (-not $allBle.Contains($uuid)) {
        throw "Wallpaper BLE UUID v1 missing: $uuid"
    }
}

foreach ($token in @(
    'BLE_HS_IO_DISPLAY_ONLY',
    'ble_store_config_init',
    'BLE_GATT_CHR_F_READ_ENC',
    'BLE_GATT_CHR_F_READ_AUTHEN',
    'BLE_GATT_CHR_F_WRITE_ENC',
    'BLE_GATT_CHR_F_WRITE_AUTHEN',
    'WALLPAPER_BLE_CALLBACK_MAX_FRAME_BYTES',
    'WALLPAPER_BLE_CALLBACK_QUEUE_DEPTH',
    'WALLPAPER_BLE_EVENT_BUSY',
    'wallpaper_ble_transport_start_advertising',
    'wallpaper_ble_transport_stop_advertising',
    'wallpaper_ble_transport_disconnect',
    'wallpaper_ble_transport_factory_reset'
)) {
    if (-not $allBle.Contains($token)) {
        throw "Wallpaper BLE transport contract missing: $token"
    }
}

foreach ($callbackName in @(
        'wallpaper_ble_gatt_access_callback',
        'wallpaper_ble_gap_event_callback')) {
    $body = Get-CFunctionBody -Text $transport -Name $callbackName
    foreach ($forbidden in @(
        '(?i)\blv_',
        '(?i)\bspiffs\b',
        '(?i)\bnvs_',
        '(?i)\bsha(?:1|256)?\b',
        '(?i)\bwallpaper_(?:repository|transfer_service)_',
        '(?i)\b(?:fopen|fread|fwrite|fclose|fsync|open|read|write)\s*\(',
        '(?i)\b(?:vTaskDelay|xQueueReceive|xSemaphoreTake)\s*\(',
        '(?i)\bportMAX_DELAY\b'
    )) {
        if ($body -match $forbidden) {
            throw "$callbackName contains forbidden callback work: $forbidden"
        }
    }
    if ($body -notmatch '\bxQueueSend\s*\([^,]+,[^,]+,\s*0\s*\)') {
        throw "$callbackName must return through a zero-wait fixed queue"
    }
    if ($body -match '\(void\)\s*xQueueSend\s*\(') {
        throw "$callbackName ignores fixed-queue overflow instead of emitting BUSY"
    }
}

foreach ($token in @(
    'WALLPAPER_IO_WORKER_STACK_BYTES',
    'WALLPAPER_IO_WORKER_PRIORITY',
    'WALLPAPER_IO_WORKER_COMMAND_POLL_MS',
    'at most one command action',
    'task_wallpaper_take_worker_command',
    'task_wallpaper_worker_command_is_current',
    'TASK_WALLPAPER_WORKER_RADIO_START',
    'TASK_WALLPAPER_WORKER_RADIO_STOP',
    'TASK_WALLPAPER_WORKER_CANCEL_TRANSFER',
    'TASK_WALLPAPER_WORKER_LOAD_PAGE',
    'wallpaper_transfer_service_status_published',
    'task_wallpaper_enqueue_worker_result'
)) {
    if (($worker + "`n" + $workerHeader).IndexOf(
            $token, [StringComparison]::OrdinalIgnoreCase) -lt 0) {
        throw "Wallpaper I/O worker contract missing: $token"
    }
}

if ($worker -notmatch (
        '(?s)TASK_WALLPAPER_WORKER_RADIO_START.*?' +
        'task_wallpaper_worker_command_is_current.*?' +
        'wallpaper_io_radio_start_execute') -or
    $radioStart -notmatch (
        '(?s)is_current.*?before_advertising.*?' +
        'is_current.*?start_advertising')) {
    throw 'RADIO_START is not revalidated immediately before side effect'
}
if ($worker -notmatch (
        '(?s)static\s+void\s+radio_start_before_advertising\s*' +
        '\(void\s+\*ctx\)\s*\{[^}]*' +
        'wallpaper_io_playback_session_replace')) {
    throw 'RADIO_START does not stop prior animation after owner validation'
}
if ($worker -notmatch (
        '(?s)TASK_WALLPAPER_WORKER_LOAD_PAGE.*?' +
        'task_wallpaper_worker_command_is_current.*?' +
        'wallpaper_repository_')) {
    throw 'LOAD_PAGE is not revalidated immediately before side effect'
}
if ($worker -notmatch (
        '(?s)TASK_WALLPAPER_WORKER_CANCEL_TRANSFER.*?' +
        'wallpaper_transfer_service_close')) {
    throw 'CLOSE teardown does not cancel the active transfer'
}
if ($worker -notmatch (
        '(?s)TASK_WALLPAPER_WORKER_RADIO_STOP.*?' +
        'wallpaper_ble_transport_stop_advertising.*?' +
        'wallpaper_ble_transport_disconnect')) {
    throw 'CLOSE teardown does not stop advertising and disconnect'
}

if ($runtime -notmatch (
        '\bwallpaper_io_worker_start\s*\(\s*&s_wallpaper\s*,\s*' +
        'persistence_available\s*\)')) {
    throw 'Business runtime does not wire its private Wallpaper task to worker'
}
foreach ($source in @(
    'providers/ble/wallpaper/wallpaper_ble_transport.c',
    'providers/ble/wallpaper/wallpaper_owner_store.c',
    'services/wallpaper/wallpaper_io_worker.c'
)) {
    if (-not $cmake.Contains($source)) {
        throw "App component does not compile Task 6 source: $source"
    }
}
foreach ($dependency in @('bt', 'nvs_flash')) {
    if ($cmake -notmatch "(?s)\b(?:REQUIRES|PRIV_REQUIRES)\b.*\b$dependency\b") {
        throw "App component missing Task 6 dependency: $dependency"
    }
}
foreach ($token in @(
    'ble_store_nvs.c',
    'TARGET_DIRECTORY',
    '-Wno-error=array-bounds'
)) {
    if (-not $cmake.Contains($token)) {
        throw "Pinned one-bond ESP-IDF workaround missing: $token"
    }
}

foreach ($forbidden in @(
        '(?i)\blvgl\b',
        '(?i)\bSPIFFS\b',
        '(?i)\bNimBLE\b',
        '(?i)\bble_gap_',
        '(?i)\bble_gatt'
)) {
    if ($owner -match $forbidden) {
        throw "Owner policy core is not transport/storage-leaf independent: $forbidden"
    }
}

$mutated = $transport.Replace(
    'BLE_GATT_CHR_F_WRITE_AUTHEN',
    'BLE_GATT_CHR_F_WRITE')
if ($mutated -eq $transport) {
    throw 'Security mutation fixture did not alter the transport'
}
$mutationRejected = $false
try {
    Assert-BleSecurityContract -Text $mutated
} catch {
    $mutationRejected = $true
}
if (-not $mutationRejected) {
    throw 'Security mutation was not rejected by the architecture contract'
}

Write-Output (
    'EEBADGE_WALLPAPER_BLE_LAYERING_OK callbacks=bounded ' +
    'security=sc-only owner=persistent lifecycle=wallpaper-only')
