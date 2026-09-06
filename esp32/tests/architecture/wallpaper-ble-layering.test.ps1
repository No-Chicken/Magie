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
$repositoryPath = Join-Path $projectRoot (
    'components/app/providers/storage/wallpaper/wallpaper_repository.c')
$repositoryHeaderPath = Join-Path $projectRoot (
    'components/app/providers/storage/wallpaper/wallpaper_repository.h')
$radioStartPath = Join-Path $projectRoot (
    'components/app/services/wallpaper/wallpaper_io_radio_start.c')
$runtimePath = Join-Path $projectRoot 'components/app/tasks/task_runtime.c'
$routerPath = Join-Path $projectRoot (
    'components/app/tasks/task_runtime_command_router.c')
$eventsPath = Join-Path $projectRoot 'components/app_bridge/app_bridge.c'
$configPath = Join-Path $projectRoot 'sdkconfig.defaults'
$cmakePath = Join-Path $projectRoot 'components/app/CMakeLists.txt'

foreach ($path in @(
        $transportPath, $transportHeaderPath, $ownerPath,
        $workerPath, $workerHeaderPath, $repositoryPath,
        $repositoryHeaderPath, $radioStartPath)) {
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
    'CONFIG_BT_NIMBLE_MAX_BONDS=2',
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
$repository = Get-Content -Raw -LiteralPath $repositoryPath
$repositoryHeader = Get-Content -Raw -LiteralPath $repositoryHeaderPath
$radioStart = Get-Content -Raw -LiteralPath $radioStartPath
$runtime = Get-Content -Raw -LiteralPath $runtimePath
$router = Get-Content -Raw -LiteralPath $routerPath
$events = Get-Content -Raw -LiteralPath $eventsPath
$cmake = Get-Content -Raw -LiteralPath $cmakePath
$allBle = $transport + "`n" + $transportHeader
Assert-BleSecurityContract -Text $transport

$runtimeHandler = Get-CFunctionBody -Text $runtime -Name 'command_event_handler'
if ($runtimeHandler -match '\(void\)\s*xQueueSend\s*\(') {
    throw 'Runtime must handle command backpressure explicitly'
}
if($events -notmatch 'APP_WALLPAPER_NAVIGATION_QUEUE_CAPACITY' -or
   $runtime -notmatch 'app_wallpaper_navigation_take\s*\('){throw 'durable lane missing'}
if(($runtime+"`n"+$router) -match 's_wallpaper_selection_queue|selection_overwrite'){
 throw 'selection overwrite lane retained'
}
$take=$runtime.IndexOf('app_wallpaper_navigation_take')
$normalMatch=[regex]::Match($runtime,'xQueueReceive\s*\(\s*s_command_queue')
$pageMatch=[regex]::Match($runtime,'xQueueReceive\s*\(\s*s_wallpaper_page_queue')
if(-not $normalMatch.Success -or -not $pageMatch.Success){throw 'runtime drains missing'}
$normal=$normalMatch.Index;$page=$pageMatch.Index
if($take -lt 0 -or
   $take -gt $normal -or $take -gt $page){throw 'durable lane drain order regressed'}

$retiredCommitResult = 'TASK_WALLPAPER_RESULT_' + 'COMMIT_COMPLETE'
if($worker.Contains($retiredCommitResult)) {
    throw 'Wallpaper worker retained the legacy commit-complete result'
}
$committedStatus = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_catalog_committed_status_complete')
$publishTransfer = Get-CFunctionBody -Text $worker -Name (
    'publish_transfer_state')
if($committedStatus -notmatch (
       '(?s)WALLPAPER_STATE_COMMITTED.*?item_id\s*==\s*0U.*?' +
       'WALLPAPER_IO_CATALOG_INVALIDATED_COMMIT.*?' +
       'wallpaper_io_catalog_commit_delivery_complete') -or
   $publishTransfer -notmatch (
       '(?s)wallpaper_io_catalog_committed_status_complete.*?' +
       'wallpaper_repository_catalog_revision.*?' +
       'emit_catalog_invalidation_result') -or
   $worker -notmatch 'TASK_WALLPAPER_RESULT_CATALOG_INVALIDATED' -or
   $worker -notmatch 'TASK_WALLPAPER_CATALOG_INVALIDATED_COMMIT') {
    throw 'Committed upload must publish repository-revision catalog invalidation'
}

if (-not $workerHeader.Contains('#include "tasks/task_wallpaper.h"')) {
    throw 'Wallpaper worker header must use the component-root task include'
}

foreach ($uuid in @(
    'A7E50000-7D3B-4F62-8A71-42E0C6B2E001',
    'A7E50001-7D3B-4F62-8A71-42E0C6B2E001',
    'A7E50002-7D3B-4F62-8A71-42E0C6B2E001',
    'A7E50003-7D3B-4F62-8A71-42E0C6B2E001',
    'A7E50004-7D3B-4F62-8A71-42E0C6B2E001',
    'A7E50005-7D3B-4F62-8A71-42E0C6B2E001',
    'A7E50006-7D3B-4F62-8A71-42E0C6B2E001',
    'A7E50007-7D3B-4F62-8A71-42E0C6B2E001'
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
        '(?i)\bwallpaper_owner_',
        '(?i)\bwallpaper_rebind_(?:journal|service)_',
        '(?i)\besp_partition_',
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
    'task_wallpaper_radio_epoch_is_current',
    'TASK_WALLPAPER_WORKER_RADIO_START',
    'TASK_WALLPAPER_WORKER_RADIO_STOP',
    'TASK_WALLPAPER_WORKER_CANCEL_TRANSFER',
    'TASK_WALLPAPER_WORKER_LOAD_CAROUSEL',
    'wallpaper_io_worker_projection_build_result',
    'wallpaper_transfer_service_status_published',
    'task_wallpaper_enqueue_worker_result'
)) {
    if (($worker + "`n" + $workerHeader).IndexOf(
            $token, [StringComparison]::OrdinalIgnoreCase) -lt 0) {
        throw "Wallpaper I/O worker contract missing: $token"
    }
}

foreach ($field in @(
        'legacy_migration_value',
        'legacy_migration_readback')) {
    if ($worker -notmatch (
            "uint8_t\s+$field\s*\[\s*" +
            'WALLPAPER_MANIFEST_SERIALIZED_BYTES\s*\]')) {
        throw "Wallpaper migration scratch is not Worker-owned: $field"
    }
}
$migrationBody = Get-CFunctionBody `
    -Text $worker -Name 'migrate_legacy_wallpaper_nvs'
if ($migrationBody -match (
        'uint8_t\s+(?:value|readback)\s*\[')) {
    throw 'Wallpaper migration scratch remains on the task stack'
}
foreach ($field in @(
        'worker->legacy_migration_value',
        'worker->legacy_migration_readback')) {
    if (-not $migrationBody.Contains($field)) {
        throw "Wallpaper migration does not use Worker scratch: $field"
    }
}

$publishWorkspace = @(
    @{
        Name = 'manifest_publish_encode'
        Type = 'uint8_t'
        Extent = 'WALLPAPER_MANIFEST_SERIALIZED_BYTES'
    },
    @{
        Name = 'manifest_publish_readback'
        Type = 'uint8_t'
        Extent = 'WALLPAPER_MANIFEST_SERIALIZED_BYTES'
    },
    @{
        Name = 'manifest_publish_decoded'
        Type = 'wallpaper_manifest_t'
        Extent = $null
    }
)
foreach ($member in $publishWorkspace) {
    $declaration = if ($null -eq $member.Extent) {
        "$($member.Type)\s+$($member.Name)\s*;"
    } else {
        "$($member.Type)\s+$($member.Name)\s*\[\s*" +
            "$($member.Extent)\s*\]\s*;"
    }
    if ([regex]::Matches($repositoryHeader, $declaration).Count -ne 1) {
        throw "Wallpaper manifest publish workspace has wrong type/size: $($member.Name)"
    }
}
$publishManifestBody = Get-CFunctionBody `
    -Text $repository -Name 'publish_manifest'
foreach ($member in $publishWorkspace) {
    if (-not $publishManifestBody.Contains(
            "repository->$($member.Name)")) {
        throw "Manifest publication does not use repository workspace: $($member.Name)"
    }
}
if ($publishManifestBody -match (
        'uint8_t\s+[A-Za-z_][A-Za-z0-9_]*\s*\[\s*' +
        'WALLPAPER_MANIFEST_SERIALIZED_BYTES\s*\]') -or
    $publishManifestBody -match
        'wallpaper_manifest_t\s+[A-Za-z_][A-Za-z0-9_]*\s*;') {
    throw 'Manifest publication scratch remains on the Worker call stack'
}

$commandBody = Get-CFunctionBody -Text $worker -Name 'handle_worker_command'
$rebindStartBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_rebind_worker_radio_start_current')
$rebindStartTransactionBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_rebind_handle_radio_start')
$startAdapterBody = Get-CFunctionBody -Text $worker -Name (
    'rebind_worker_start_advertising')
if ($commandBody -notmatch (
        '(?s)TASK_WALLPAPER_WORKER_RADIO_START.*?' +
        'task_wallpaper_radio_epoch_is_current.*?' +
        'wallpaper_io_rebind_handle_radio_start')) {
    throw 'RADIO_START must check its atomic epoch before entering the tested rebind core'
}
$radioStartBranchStart = $commandBody.IndexOf(
    'TASK_WALLPAPER_WORKER_RADIO_START')
$radioStartBranchEnd = $commandBody.IndexOf(
    'TASK_WALLPAPER_WORKER_LOAD_CAROUSEL', $radioStartBranchStart)
$radioStartBranch = if ($radioStartBranchStart -ge 0 -and
    $radioStartBranchEnd -gt $radioStartBranchStart) {
    $commandBody.Substring(
        $radioStartBranchStart,
        $radioStartBranchEnd - $radioStartBranchStart)
} else {
    ''
}
$radioStartCurrentIndex = $radioStartBranch.IndexOf(
    'task_wallpaper_radio_epoch_is_current')
$radioStartTransactionIndex = $radioStartBranch.IndexOf(
    'wallpaper_io_rebind_handle_radio_start')
$radioStartMutationIndex = $radioStartBranch.IndexOf(
    'wallpaper_io_playback_session_replace')
if ($radioStartCurrentIndex -lt 0 -or
    $radioStartTransactionIndex -le $radioStartCurrentIndex -or
    $radioStartMutationIndex -ge 0) {
    throw 'RADIO_START mutates outer playback/session before core ownership acceptance'
}
$transactionCoreIndex = $rebindStartTransactionBody.IndexOf(
    'wallpaper_io_rebind_worker_radio_start_current')
$transactionPlaybackIndex = $rebindStartTransactionBody.IndexOf(
    'wallpaper_io_playback_session_replace')
$transactionEpochIndex = $rebindStartTransactionBody.IndexOf(
    '*outer_session_epoch = session_epoch', $transactionPlaybackIndex)
$transactionTransferIndex = $rebindStartTransactionBody.IndexOf(
    'wallpaper_transfer_service_open')
if ($rebindStartTransactionBody -notmatch (
        '(?s)is_current\s*==\s*NULL.*?' +
        '!wallpaper_io_rebind_worker_radio_start_current.*?' +
        'return\s+false') -or
    $transactionCoreIndex -lt 0 -or
    $transactionPlaybackIndex -le $transactionCoreIndex -or
    $transactionEpochIndex -le $transactionPlaybackIndex -or
    $transactionTransferIndex -le $transactionEpochIndex) {
    throw 'RADIO_START transaction does not commit outer state only after core acceptance'
}
if ($rebindStartTransactionBody -notmatch (
        '(?s)wallpaper_io_rebind_worker_radio_start_current.*?' +
        'if\s*\(\s*!is_current\(current_ctx\)\s*\).*?' +
        'wallpaper_io_playback_session_replace.*?' +
        'if\s*\(\s*!is_current\(current_ctx\)\s*\).*?' +
        '\*outer_session_epoch\s*=\s*session_epoch.*?' +
        'if\s*\(\s*!is_current\(current_ctx\)\s*\).*?' +
        'wallpaper_transfer_service_open.*?' +
        'if\s*\(\s*!is_current\(current_ctx\)\s*\).*?' +
        '\(void\)publish_idle')) {
    throw 'RADIO_START does not revalidate before every outer mutation'
}
if ($rebindStartTransactionBody -notmatch (
        '(?s)stale_after_advertising:.*?' +
        'previous_playback_active.*?previous_wallpaper_open.*?' +
        'previous_protocol_version.*?previous_outer_session_epoch.*?' +
        'wallpaper_io_rebind_worker_radio_stop')) {
    throw 'RADIO_START stale compensation does not restore outer state and stop transport'
}
if ([regex]::Matches(
        $rebindStartBody, 'is_current\(current_ctx\)').Count -lt 3 -or
    $rebindStartBody -notmatch (
        '(?s)is_current\(current_ctx\).*?' +
        'before_advertising\(current_ctx\).*?' +
        'is_current\(current_ctx\).*?' +
        'ports\.start_advertising')) {
    throw 'RADIO_START lacks the final close-between-check-and-advertise seam'
}
$workerTaskBody = Get-CFunctionBody -Text $worker -Name 'worker_task'
$shutdownReadyBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_worker_shutdown_can_exit')
$handleTransportBody = Get-CFunctionBody -Text $worker -Name (
    'handle_transport_event')
if ($shutdownReadyBody -notmatch (
        '(?s)rebind_teardown_complete.*?!staging_live.*?' +
        'transport_idle') -or
    $workerTaskBody -notmatch (
        '(?s)transport_idle\s*=\s*' +
        'wallpaper_ble_transport_poll.*?' +
        'wallpaper_io_worker_shutdown_can_exit\s*\(.*?' +
        'transport_idle\s*\)')) {
    throw 'Worker shutdown can exit before generation-independent BLE cleanup is idle'
}
if ($radioStartBranch -notmatch (
        '(?s)!started.*?teardown_requested.*?' +
        'wallpaper_io_rebind_worker_teardown_complete.*?' +
        'radio_stop_pending.*?radio_start_compensation_pending') -or
    $workerTaskBody -notmatch (
        '(?s)rebind_worker\.active_session_epoch.*?' +
        'wallpaper_ble_transport_take_event.*?' +
        'wallpaper_io_rebind_worker_poll.*?' +
        'radio_start_compensation_pending.*?' +
        'if\s*\(\s*!start_compensation\s*\).*?' +
        'active_session_epoch\s*=\s*0U') -or
    $handleTransportBody -notmatch (
        'event->session_epoch\s*!=\s*' +
        'worker->rebind_worker\.active_session_epoch')) {
    throw 'Stale RADIO_START compensation cannot outlive a restored outer epoch'
}
if ($rebindStartBody -notmatch (
        '(?s)!is_current\(current_ctx\).*?' +
        'if\s*\(\s*!is_current\(current_ctx\)\s*\).*?' +
        'start_advertising\s*\(.*?false\s*,\s*0U\s*,' +
        '\s*session_epoch\s*\).*?' +
        'result\s*==\s*WALLPAPER_BLE_ADVERTISING_FAILED') -or
    $rebindStartBody.Contains('WALLPAPER_BLE_ADVERTISING_DEFERRED')) {
    throw 'Rebind core must start with pairing disabled and accept DEFERRED'
}
if ($startAdapterBody -notmatch
        '\bwallpaper_ble_transport_start_advertising\s*\(') {
    throw 'Rebind advertising adapter does not reach the BLE transport'
}
$playbackSessionReplaceBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_playback_session_replace')
$playbackRadioStopBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_playback_radio_stop')
foreach ($preservePlaybackBody in @(
        $playbackSessionReplaceBody, $playbackRadioStopBody)) {
    if ($preservePlaybackBody -notmatch
        '(?s)^\{\s*\(void\)transfer;\s*\}$') {
        throw 'Radio lifecycle mutates the independent playback domain'
    }
}
if ($worker -notmatch (
        '(?s)TASK_WALLPAPER_WORKER_LOAD_CAROUSEL.*?' +
        'publish_carousel') -or
    $worker -match '\btask_wallpaper_worker_command_is_current\s*\(') {
    throw 'LOAD_CAROUSEL must publish an immutable result for Task-owned admission'
}
if ($worker -notmatch (
        '(?s)TASK_WALLPAPER_WORKER_CANCEL_TRANSFER.*?' +
        'wallpaper_transfer_service_close')) {
    throw 'CLOSE teardown does not cancel the active transfer'
}
$rebindStopBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_rebind_worker_radio_stop')
$requestDisconnectBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_rebind_request_disconnect')
$finishStopBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_rebind_finish_transport_stop')
$stopAdapterBody = Get-CFunctionBody -Text $worker -Name (
    'rebind_worker_stop_advertising')
$beginStopAdapterBody = Get-CFunctionBody -Text $worker -Name (
    'rebind_worker_begin_stop')
$disconnectAdapterBody = Get-CFunctionBody -Text $worker -Name (
    'rebind_worker_disconnect_candidate')
$ackAdapterBody = Get-CFunctionBody -Text $worker -Name (
    'rebind_worker_acknowledge_disconnect')
$stopAckAdapterBody = Get-CFunctionBody -Text $worker -Name (
    'rebind_worker_acknowledge_disconnect_for_stop')
$stopStatusAdapterBody = Get-CFunctionBody -Text $worker -Name (
    'rebind_worker_disconnect_stop_status')
$transportEventBody = Get-CFunctionBody -Text $worker -Name (
    'handle_transport_event')
$convertEventBody = Get-CFunctionBody -Text $worker -Name (
    'handle_rebind_transport_event')
$coreEventBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_rebind_worker_handle_event')
$consumeResultBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_rebind_consume_result')
$ackRecoveryCoreBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_rebind_acknowledge_recovery')
$failedStartCleanupBlock = [regex]::Match(
    $finishStopBody,
    '(?s)if\s*\(\s*worker->failed_start_cleanup_pending\s*\)\s*\{(.*?)\}')
if (-not $failedStartCleanupBlock.Success -or
    $failedStartCleanupBlock.Groups[1].Value -notmatch
        'failed_start_cleanup_pending\s*=\s*false' -or
    $failedStartCleanupBlock.Groups[1].Value -match
        '(?:active_session_epoch\s*=\s*0U|' +
        'teardown_requested\s*=\s*false)') {
    throw 'Failed START cleanup releases teardown epoch before outer finalization'
}
if ($commandBody -notmatch (
        '(?s)TASK_WALLPAPER_WORKER_RADIO_STOP.*?' +
        'wallpaper_io_rebind_worker_radio_stop')) {
    throw 'RADIO_STOP must enter the tested rebind teardown core'
}
if ($rebindStopBody -notmatch (
        '(?s)ports\.begin_stop.*?' +
        'wallpaper_rebind_service_close.*?' +
        'wallpaper_io_rebind_request_disconnect.*?' +
        'wallpaper_io_rebind_finish_transport_stop') -or
    $requestDisconnectBody -notmatch (
        '(?s)ports\.disconnect_candidate.*?' +
        'disconnect_retry_marker')) {
    throw 'Rebind teardown must begin stop before service close and exact disconnect'
}
if ($finishStopBody -notmatch (
        '(?s)teardown_requested.*?transport_stop_quiescent.*?' +
        '!worker->recovery_blocked.*?transport_session_owned.*?' +
        'ports\.stop_advertising.*?advertising_requested\s*=\s*false.*?' +
        'transport_session_owned\s*=\s*false')) {
    throw 'Advertising must remain held until global transport quiescence and exact recovery drain'
}
if ($beginStopAdapterBody -notmatch
        '\bwallpaper_ble_transport_begin_stop\s*\(' -or
    $stopAdapterBody -notmatch
        '\bwallpaper_ble_transport_stop_advertising\s*\(' -or
    $disconnectAdapterBody -notmatch
        '\bwallpaper_ble_transport_disconnect_candidate\s*\(' -or
    $ackAdapterBody -notmatch
        '\bwallpaper_ble_transport_acknowledge_disconnect_recovery\s*\(' -or
    $stopAckAdapterBody -notmatch
        '\bwallpaper_ble_transport_acknowledge_disconnect_for_stop\s*\(' -or
    $stopStatusAdapterBody -notmatch
        '\bwallpaper_ble_transport_disconnect_stop_status\s*\(' -or
    $ackRecoveryCoreBody -notmatch (
        '(?s)teardown_requested.*?' +
        'acknowledge_disconnect_for_stop.*?' +
        'acknowledge_disconnect')) {
    throw 'Rebind teardown adapters must stop and recover the exact candidate'
}
if ($commandBody -match '\bwallpaper_ble_transport_disconnect\s*\(' -or
    $rebindStopBody -match '\bwallpaper_ble_transport_disconnect\s*\(') {
    throw 'RADIO_STOP must not bypass exact teardown with generic disconnect'
}
if ($transportEventBody -notmatch (
        '(?s)wallpaper_ble_transport_event_is_current.*?' +
        'handle_rebind_transport_event') -or
    $convertEventBody -notmatch
        '\bwallpaper_io_rebind_worker_handle_event\s*\(' -or
    $coreEventBody -notmatch (
        '(?s)WALLPAPER_IO_REBIND_EVENT_DISCONNECTED.*?' +
        'wallpaper_rebind_service_disconnect.*?' +
        'wallpaper_io_rebind_consume_result.*?' +
        'disconnect_requested\s*=\s*false.*?' +
        'wallpaper_io_rebind_finish_transport_stop') -or
    $consumeResultBody -notmatch
        '\bwallpaper_io_rebind_acknowledge_recovery\s*\(' -or
    $ackRecoveryCoreBody -notmatch (
        '(?s)recovery_blocked\s*=\s*true.*?' +
        'ports\.acknowledge_disconnect\s*\(.*?' +
        'acknowledged_recovery_candidate\s*=\s*\*candidate.*?' +
        'acknowledged_recovery_pending\s*=\s*true')) {
    throw 'Disconnect recovery must drain through currentness, service, and exact ack'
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
        throw "Pinned vendored ESP-IDF warning workaround missing: $token"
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
    'security=request-driven-sc-only bonds=2 connections=1 ' +
    'owner=one-logical lifecycle=wallpaper-only')
