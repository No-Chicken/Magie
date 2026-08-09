Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$transportPath = Join-Path $projectRoot (
    'components/app/providers/ble/wallpaper/wallpaper_ble_transport.c')
$transportHeaderPath = Join-Path $projectRoot (
    'components/app/providers/ble/wallpaper/wallpaper_ble_transport.h')
$fenceHeaderPath = Join-Path $projectRoot (
    'components/app/providers/ble/wallpaper/wallpaper_ble_fence.h')
$notifyGuardHeaderPath = Join-Path $projectRoot (
    'components/app/providers/ble/wallpaper/wallpaper_ble_notify_guard.h')
$disconnectRecoveryPath = Join-Path $projectRoot (
    'components/app/providers/ble/wallpaper/wallpaper_ble_disconnect_recovery.c')
$disconnectRecoveryHeaderPath = Join-Path $projectRoot (
    'components/app/providers/ble/wallpaper/wallpaper_ble_disconnect_recovery.h')
$transportReadinessPath = Join-Path $projectRoot (
    'components/app/providers/ble/wallpaper/wallpaper_ble_transport_readiness.c')
$transportReadinessHeaderPath = Join-Path $projectRoot (
    'components/app/providers/ble/wallpaper/wallpaper_ble_transport_readiness.h')
$rebindServicePath = Join-Path $projectRoot (
    'components/app/services/wallpaper/wallpaper_rebind_service.c')
$rebindServiceHeaderPath = Join-Path $projectRoot (
    'components/app/services/wallpaper/wallpaper_rebind_service.h')
$workerPath = Join-Path $projectRoot (
    'components/app/services/wallpaper/wallpaper_io_worker.c')
$workerHeaderPath = Join-Path $projectRoot (
    'components/app/services/wallpaper/wallpaper_io_worker.h')
$taskPath = Join-Path $projectRoot 'components/app/tasks/task_wallpaper.c'
$taskHeaderPath = Join-Path $projectRoot 'components/app/tasks/task_wallpaper.h'
$uiCommandPath = Join-Path $projectRoot (
    'components/app_events/include/eebadge/events/ui_command.h')
$uiStatePath = Join-Path $projectRoot (
    'components/app_events/include/eebadge/events/ui_state.h')
$runtimePath = Join-Path $projectRoot 'components/app/tasks/task_runtime.c'
$sdkDefaultsPath = Join-Path $projectRoot 'sdkconfig.defaults'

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
$fenceHeader = Get-Content -Raw -LiteralPath $fenceHeaderPath
$notifyGuardHeader = Get-Content -Raw -LiteralPath $notifyGuardHeaderPath
$disconnectRecovery = Get-Content -Raw -LiteralPath $disconnectRecoveryPath
$disconnectRecoveryHeader = Get-Content -Raw -LiteralPath (
    $disconnectRecoveryHeaderPath)
$transportReadiness = Get-Content -Raw -LiteralPath $transportReadinessPath
$transportReadinessHeader = Get-Content -Raw -LiteralPath (
    $transportReadinessHeaderPath)
$rebindService = Get-Content -Raw -LiteralPath $rebindServicePath
$rebindServiceHeader = Get-Content -Raw -LiteralPath $rebindServiceHeaderPath
$worker = Get-Content -Raw -LiteralPath $workerPath
$workerHeader = Get-Content -Raw -LiteralPath $workerHeaderPath
$task = Get-Content -Raw -LiteralPath $taskPath
$taskHeader = Get-Content -Raw -LiteralPath $taskHeaderPath
$uiCommand = Get-Content -Raw -LiteralPath $uiCommandPath
$uiState = Get-Content -Raw -LiteralPath $uiStatePath
$runtime = Get-Content -Raw -LiteralPath $runtimePath
$sdkDefaults = Get-Content -Raw -LiteralPath $sdkDefaultsPath
$failures = [Collections.Generic.List[string]]::new()

if ($sdkDefaults -notmatch (
        '(?m)^CONFIG_BT_NIMBLE_HOST_TASK_STACK_SIZE=(?:[6-9]\d{3}|[1-9]\d{4,})\r?$')) {
    $failures.Add(
        'NimBLE host stack does not retain at least 6KB for secure notify traffic')
}

if ($transportHeader -notmatch '(?s)typedef\s+struct\s*\{.*uint64_t\s+session_epoch\s*;.*uint32_t\s+transport_generation\s*;.*\}\s*wallpaper_ble_event_t') {
    $failures.Add(
        'BLE callback values lack uint64 session epoch and transport generation')
}
if ($transportHeader -notmatch 'uint64_t\s+connection_incarnation\s*;') {
    $failures.Add('BLE callback values lack a unique connection incarnation')
}
if ($transportHeader -notmatch (
        '(?s)wallpaper_ble_callback_context_t.*?' +
        'uint64_t\s+connection_incarnation\s*;')) {
    $failures.Add(
        'NimBLE callback context does not retain an immutable incarnation')
}
if ($transport -notmatch (
        '(?s)ble_gap_set_event_cb\s*\(.*?' +
        'wallpaper_ble_gap_event_callback.*?connection_context')) {
    $failures.Add(
        'Accepted connections do not install an incarnation-bound callback')
}
if ($transport -notmatch (
        '(?s)wallpaper_ble_gap_event_callback.*?' +
        'callback_context->connection_incarnation.*?' +
        'wallpaper_ble_fence_is_current')) {
    $failures.Add(
        'GAP callbacks can relabel an old handle with the current incarnation')
}
if ($transport -notmatch (
        '(?s)wallpaper_ble_transport_stop_advertising.*?' +
        'ble_gap_adv_stop.*?release_advertising_callback_contexts')) {
    $failures.Add(
        'Repeated OPEN/CLOSE can exhaust advertising callback contexts')
}
if ($transport -notmatch (
        '(?s)ble_gap_set_event_cb.*?!=\s*0.*?' +
        'BLE_HS_ENOTCONN.*?release_callback_context')) {
    $failures.Add(
        'ble_gap_set_event_cb failure can leak or prematurely free callback context')
}
$disconnectBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_disconnect')
if ($disconnectBody -notmatch (
        '(?s)snapshot_connection_callback_context.*?' +
        'BLE_HS_ENOTCONN.*?release_connection_callback_context')) {
    $failures.Add(
        'ENOTCONN does not reclaim the exact incarnation callback context')
}
foreach ($token in @(
    'wallpaper_ble_fence_connect',
    'wallpaper_ble_fence_is_current',
    'wallpaper_ble_fence_is_authorized'
)) {
    if (-not $transport.Contains($token)) {
        $failures.Add("Transport does not use production connection fence: $token")
    }
}
if ($transport -notmatch '(?s)authorize_connection.*?connection_incarnation.*?peer') {
    $failures.Add('Authorization is not bound to incarnation and peer identity')
}
foreach ($token in @(
    '_Atomic uint64_t active_session_epoch',
    '_Atomic uint64_t connection_incarnation',
    '_Atomic uint64_t connection_incarnation_counter',
    '_Atomic uint32_t transport_generation',
    '_Atomic uint64_t overflow_state'
)) {
    if (-not $fenceHeader.Contains($token)) {
        $failures.Add("Transport generation fence missing: $token")
    }
}
if (($transportHeader + $fenceHeader) -match (
        '_Atomic\s+(?:bool\s+overflow_busy|uint32_t\s+overflow_generation)')) {
    $failures.Add('Overflow state remains split across multiple atomics')
}
if ($fenceHeader -notmatch '_Atomic\s+uint64_t\s+overflow_state') {
    $failures.Add('Packed CAS overflow state is missing')
}
if ($transport -notmatch (
        '(?s)record_callback_overflow\s*\(.*?' +
        'wallpaper_ble_fence_record_overflow') -or
    $transport -notmatch (
        'record_callback_overflow\s*\(\s*transport\s*,\s*' +
        'event_value\.transport_generation\s*\)')) {
    $failures.Add('Coalesced BUSY overflow is not stamped by callback generation')
}
$takeEventBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_take_event')
if ($takeEventBody -notmatch (
        '(?s)wallpaper_ble_fence_take_overflow\s*\(.*?generation')) {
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
if ($transport -notmatch (
        '(?s)acquire_callback_context\s*\(.*?' +
        'transport_generation.*?ble_gap_adv_start\s*\(.*?' +
        'advertising_context')) {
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

foreach ($token in @(
    'eebadge_directory_blob_stream_open',
    'eebadge_directory_blob_stream_append',
    'eebadge_directory_blob_stream_sync',
    'eebadge_directory_blob_stream_read',
    'eebadge_directory_blob_stream_close'
)) {
    if (-not $worker.Contains($token)) {
        $failures.Add("Wallpaper upload does not use persistent sequential I/O: $token")
    }
}
$storageBeginBody = Get-CFunctionBody -Text $worker -Name 'storage_begin'
if ($storageBeginBody -match 'total_length\s*\*\s*2U') {
    $failures.Add(
        'Atomic staging adoption still reserves space for a second full image')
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
$workerStartBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_worker_start_locked')
$workerInitializeBody = Get-CFunctionBody -Text $worker -Name (
    'initialize_worker_io')
$initializationCallCount = [regex]::Matches(
    $worker, '\binitialize_worker_io\s*\(').Count
if ($initializationCallCount -ne 2) {
    $failures.Add(
        'initialize_worker_io must have exactly one production call site')
}
foreach ($forbiddenStartupCall in @(
    'nvs_flash_init',
    'eebadge_spiffs_mount',
    'eebadge_nvs_open',
    'wallpaper_owner_store_open',
    'wallpaper_repository_open',
    'wallpaper_transfer_service_init',
    'wallpaper_ble_transport_init'
)) {
    $callPattern =
        "\b$([regex]::Escape($forbiddenStartupCall))\s*\("
    if ([regex]::Matches($worker, $callPattern).Count -ne 1 -or
        $workerInitializeBody -notmatch $callPattern) {
        $failures.Add(
            "Worker-owned initialization call escaped its unique owner: " +
            $forbiddenStartupCall)
    }
    if ($workerStartBody -match (
            $callPattern)) {
        $failures.Add(
            "Caller task still performs worker-owned initialization: " +
            $forbiddenStartupCall)
    }
}
if ($workerTaskBody -notmatch (
        '(?s)worker->initialization_error\s*=\s*' +
        'initialize_worker_io\s*\(\s*worker\s*\).*?' +
        'xSemaphoreGive\s*\(\s*worker->initialization_done\s*\)')) {
    $failures.Add(
        'Wallpaper I/O task does not retain and signal its initialization result')
}
if ($workerStartBody -notmatch (
        '(?s)xTaskCreate\s*\(\s*worker_task.*?' +
        'xSemaphoreTake\s*\(\s*worker->initialization_done')) {
    $failures.Add(
        'Worker startup does not create the 12KB owner before awaiting initialization')
}
if ($workerStartBody -notmatch (
        '(?s)xSemaphoreTake\s*\(\s*worker->initialization_done.*?' +
        'initialization_error\s*!=\s*ESP_OK.*?' +
        'xSemaphoreTake\s*\(\s*worker->worker_exited.*?' +
        'cleanup_start_failure\s*\(\s*worker\s*\).*?' +
        'return\s+initialization_error\s*;')) {
    $failures.Add(
        'Initialization failure is not propagated after confirmed worker exit and cleanup')
}
if ($workerStartBody -notmatch (
        '(?s)initialization_wait.*?!=\s*pdTRUE.*?abort\s*\(\s*\).*?' +
        'worker_exit_wait.*?!=\s*pdTRUE.*?abort\s*\(\s*\)')) {
    $failures.Add(
        'Impossible semaphore wait failures do not fail closed before live-worker cleanup')
}
$cleanupStartBody = Get-CFunctionBody -Text $worker -Name (
    'cleanup_start_failure')
if ($cleanupStartBody -notmatch (
        '(?s)vSemaphoreDelete\s*\(\s*worker->initialization_done\s*\).*?' +
        'memset\s*\(\s*worker\s*,\s*0\s*,\s*sizeof\(\*worker\)\s*\)')) {
    $failures.Add(
        'Failed initialization does not release its handshake and reset retry state')
}
$startOwnerGateIndex = $workerStartBody.IndexOf(
    'task_wallpaper_io_owner')
$startWorkerResetIndex = $workerStartBody.IndexOf(
    'memset(worker, 0, sizeof(*worker))')
if ($startOwnerGateIndex -lt 0 -or
    $startWorkerResetIndex -le $startOwnerGateIndex -or
    $workerStartBody -notmatch (
        '(?s)task_wallpaper_io_owner\s*\(\s*business\s*\).*?' +
        'TASK_WALLPAPER_IO_OWNER_IDLE.*?' +
        'TASK_WALLPAPER_IO_OWNER_LIFECYCLE.*?' +
        'return\s+ESP_ERR_INVALID_STATE\s*;')) {
    $failures.Add(
        'Worker restart does not accept only IDLE or stopped LIFECYCLE ownership')
}
$startMarkedIndex = $workerStartBody.LastIndexOf(
    'worker->started = true')
$startStoppedFlagIndex = $workerStartBody.IndexOf(
    'release_stopped_lifecycle')
$startLifecycleReleaseIndex = $workerStartBody.LastIndexOf(
    'task_wallpaper_release_lifecycle')
$startSuccessReturnIndex = $workerStartBody.LastIndexOf(
    'return ESP_OK;')
$startLifecycleReleaseCount = [regex]::Matches(
    $workerStartBody,
    '\btask_wallpaper_release_lifecycle\s*\(').Count
if ($startLifecycleReleaseCount -ne 1 -or
    $startStoppedFlagIndex -le $startOwnerGateIndex -or
    $startWorkerResetIndex -le $startStoppedFlagIndex -or
    $startLifecycleReleaseIndex -le $startMarkedIndex -or
    $startSuccessReturnIndex -le $startLifecycleReleaseIndex -or
    $workerStartBody -notmatch (
        '(?s)const\s+bool\s+release_stopped_lifecycle\s*=\s*' +
        'owner\s*==\s*TASK_WALLPAPER_IO_OWNER_LIFECYCLE\s*;.*?' +
        'worker->started\s*=\s*true\s*;.*?' +
        'if\s*\(\s*release_stopped_lifecycle\s*\)\s*\{.*?' +
        'task_wallpaper_release_lifecycle\s*\(\s*business\s*\)')) {
    $failures.Add(
        'Stopped LIFECYCLE is not released only after successful worker start')
}
if ($cleanupStartBody.Contains(
        'task_wallpaper_release_lifecycle')) {
    $failures.Add(
        'Worker start failure incorrectly releases stopped LIFECYCLE ownership')
}
foreach ($line in @(
        'CONFIG_BT_NIMBLE_MAX_BONDS=2',
        'CONFIG_BT_NIMBLE_MAX_CONNECTIONS=1')) {
    if ($sdkDefaults -notmatch "(?m)^$([regex]::Escape($line))\r?$") {
        $failures.Add("NimBLE rebind capacity missing: $line")
    }
}

foreach ($token in @(
        'k_capabilities_uuid',
        'capabilities_value_handle',
        'capabilities_value[WALLPAPER_CAPABILITIES_BYTES]',
        'wallpaper_protocol_encode_capabilities(',
        'WALLPAPER_CAPABILITIES_BYTES'
    )) {
    if (-not ($transport + "`n" + $transportHeader).Contains($token)) {
        $failures.Add("Wallpaper v2 capability contract missing: $token")
    }
}
$gattAccessBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_gatt_access_callback')
if (-not $gattAccessBody.Contains('characteristic == 5U') -or
    -not $gattAccessBody.Contains(
        'append_capabilities_value(transport, context->om)')) {
    $failures.Add(
        'Capabilities characteristic is not served by the protected GATT callback')
}

if ($transportHeader -notmatch (
        '(?s)WALLPAPER_BLE_EVENT_REBIND_FRAME\s*,\s*' +
        'WALLPAPER_BLE_EVENT_BUSY')) {
    $failures.Add('Rebind frame event is not immediately before coalesced BUSY')
}
if ($transportHeader -notmatch (
        '(?s)WALLPAPER_BLE_EVENT_CONNECTED\s*=\s*0\s*,\s*' +
        'WALLPAPER_BLE_EVENT_IDENTITY_RESOLVED\s*,\s*' +
        'WALLPAPER_BLE_EVENT_SECURED')) {
    $failures.Add('Identity resolution is not a first-class stamped BLE event')
}
foreach ($stampField in @(
        'uint16_t connection_handle',
        'uint64_t session_epoch',
        'uint64_t connection_incarnation',
        'uint32_t transport_generation',
        'wallpaper_owner_identity_t peer')) {
    if (-not $transportHeader.Contains($stampField)) {
        $failures.Add("Rebind event stamp field missing: $stampField")
    }
}
foreach ($token in @(
        'wallpaper_ble_candidate_passkey_t',
        'wallpaper_rebind_candidate_t candidate',
        'uint8_t nonce[WALLPAPER_REBIND_NONCE_BYTES]',
        'uint32_t passkey',
        'uint64_t deadline_ms',
        'bool repeat_pairing_ready',
        'bool armed',
        'portMUX_TYPE candidate_lock',
        'StaticSemaphore_t bond_store_mutex_storage',
        'SemaphoreHandle_t bond_store_mutex',
        'bool rebind_notify_subscribed',
        'uint16_t rebind_value_handle')) {
    if (-not $transportHeader.Contains($token)) {
        $failures.Add("Lock-protected Rebind transport state missing: $token")
    }
}
foreach ($api in @(
        'wallpaper_ble_transport_set_candidate_passkey',
        'wallpaper_ble_transport_migrate_candidate_identity',
        'wallpaper_ble_transport_mark_repeat_pairing_ready',
        'wallpaper_ble_transport_initiate_security',
        'wallpaper_ble_transport_clear_candidate_passkey',
        'wallpaper_ble_transport_publish_rebind_status',
        'wallpaper_ble_transport_snapshot_bond',
        'wallpaper_ble_transport_restore_bond',
        'wallpaper_ble_transport_delete_bond',
        'wallpaper_ble_transport_bond_exists',
        'wallpaper_ble_transport_reconcile_owner_bonds')) {
    if (-not $transportHeader.Contains($api) -or
        -not $transport.Contains($api)) {
        $failures.Add("Worker-context Rebind adapter API missing: $api")
    }
}

$rebindGateIndex = $gattAccessBody.IndexOf('characteristic == 6U')
$encryptedGateIndex = $gattAccessBody.IndexOf(
    '!event_value.security.encrypted')
if ($rebindGateIndex -lt 0 -or
    $encryptedGateIndex -le $rebindGateIndex -or
    $gattAccessBody -notmatch (
        '(?s)characteristic\s*==\s*6U.*?' +
        'BLE_GATT_ACCESS_OP_WRITE_CHR.*?' +
        'length\s*!=\s*WALLPAPER_REBIND_REQUEST_BYTES.*?' +
        'WALLPAPER_BLE_EVENT_REBIND_FRAME.*?' +
        'ble_hs_mbuf_to_flat\s*\(.*?' +
        'WALLPAPER_REBIND_REQUEST_BYTES.*?' +
        'xQueueSend\s*\([^,]+,[^,]+,\s*0\s*\)')) {
    $failures.Add(
        'Exact 28-byte unauthenticated Rebind callback path is not before Owner gate')
}
foreach ($forbidden in @(
        '(?i)\bnvs_',
        '(?i)\besp_partition_',
        '(?i)\blv_',
        '(?i)\bwallpaper_owner_',
        '(?i)\bwallpaper_rebind_(?:journal|service)_',
        '(?i)\bble_store_')) {
    if ($gattAccessBody -match $forbidden) {
        $failures.Add("Rebind GATT callback contains side effect: $forbidden")
    }
}

$gapBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_gap_event_callback')
$connectIndex = $gapBody.IndexOf('BLE_GAP_EVENT_CONNECT')
$identityResolvedIndex = $gapBody.IndexOf(
    'BLE_GAP_EVENT_IDENTITY_RESOLVED')
$encChangeIndex = $gapBody.IndexOf('BLE_GAP_EVENT_ENC_CHANGE')
if ($connectIndex -lt 0 -or $identityResolvedIndex -le $connectIndex -or
    $encChangeIndex -le $identityResolvedIndex) {
    $failures.Add(
        'GAP callback lacks ordered CONNECT, IDENTITY_RESOLVED, ENC_CHANGE branches')
} else {
    $connectBranch = $gapBody.Substring(
        $connectIndex, $identityResolvedIndex - $connectIndex)
    if ($connectBranch.Contains('ble_gap_security_initiate')) {
        $failures.Add('CONNECT still initiates SMP before the worker requests it')
    }
    if ($connectBranch -notmatch (
            '(?s)ble_gap_conn_find\s*\(.*?' +
            'peer_from_descriptor\s*\(.*?&event_value\.peer.*?' +
            'xQueueSend\s*\(')) {
        $failures.Add(
            'CONNECTED event does not carry the exact peer for Owner bootstrap')
    }
    $identityResolvedBranch = $gapBody.Substring(
        $identityResolvedIndex, $encChangeIndex - $identityResolvedIndex)
    foreach ($token in @(
            'WALLPAPER_BLE_EVENT_IDENTITY_RESOLVED',
            'event->identity_resolved.conn_handle',
            'stamp_bound_gap_event(',
            'event_value.peer.length = 7U',
            'event->identity_resolved.peer_id_addr.type',
            'event->identity_resolved.peer_id_addr.val',
            'xQueueSend(transport->event_queue, &event_value, 0)',
            'record_callback_overflow(')) {
        if (-not $identityResolvedBranch.Contains($token)) {
            $failures.Add(
                "Identity-resolved callback event is not bounded and stamped: $token")
        }
    }
    foreach ($forbidden in @(
            '(?i)\bble_store_',
            '(?i)\bnvs_',
            '(?i)\bwallpaper_owner_',
            '(?i)\bwallpaper_rebind_(?:journal|service)_',
            '(?i)candidate_passkey')) {
        if ($identityResolvedBranch -match $forbidden) {
            $failures.Add(
                "Identity-resolved callback mutates durable/worker state: $forbidden")
        }
    }
    $disconnectIndex = $gapBody.IndexOf('BLE_GAP_EVENT_DISCONNECT')
    $encChangeBranch = $gapBody.Substring(
        $encChangeIndex, $disconnectIndex - $encChangeIndex)
    if ($encChangeBranch.Contains(
            'if (event->enc_change.status == 0)')) {
        $failures.Add(
            'Failed ENC_CHANGE drops the exact candidate peer until timeout')
    }
    foreach ($token in @(
            'ble_gap_conn_find(',
            'peer_from_descriptor(',
            'event->enc_change.status != 0',
            'memset(&event_value.security, 0',
            'xQueueSend(')) {
        if (-not $encChangeBranch.Contains($token)) {
            $failures.Add(
                "ENC_CHANGE does not carry exact peer with fail-closed security: $token")
        }
    }
}
$setCandidateBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_set_candidate_passkey')
foreach ($token in @(
        'ble_gap_conn_find(',
        'peer_from_descriptor(',
        'candidate_matches_current_fence(',
        'portENTER_CRITICAL(&transport->candidate_lock)',
        'transport->candidate_passkey.candidate = *candidate',
        'transport->candidate_passkey.nonce',
        'transport->candidate_passkey.passkey = passkey',
        'transport->candidate_passkey.deadline_ms = deadline_ms',
        'transport->candidate_passkey.repeat_pairing_ready = false',
        'transport->candidate_passkey.armed = true',
        'portEXIT_CRITICAL(&transport->candidate_lock)')) {
    if (-not $setCandidateBody.Contains($token)) {
        $failures.Add("Candidate publication is not one locked record: $token")
    }
}
$candidateLockIndex = $setCandidateBody.IndexOf(
    'portENTER_CRITICAL(&transport->candidate_lock)')
$candidateUnlockIndex = $setCandidateBody.IndexOf(
    'portEXIT_CRITICAL(&transport->candidate_lock)')
$candidateWriteIndex = $setCandidateBody.IndexOf(
    'transport->candidate_passkey.candidate = *candidate')
$candidateRevalidateIndex = $setCandidateBody.IndexOf(
    'candidate_matches_current_fence(', $candidateLockIndex + 1)
$candidateDescriptorIndex = $setCandidateBody.IndexOf('ble_gap_conn_find(')
if ($candidateDescriptorIndex -lt 0 -or
    $candidateDescriptorIndex -gt $candidateLockIndex -or
    $candidateRevalidateIndex -lt $candidateLockIndex -or
    $candidateRevalidateIndex -gt $candidateWriteIndex -or
    $candidateWriteIndex -gt $candidateUnlockIndex) {
    $failures.Add(
        'Candidate publication can re-arm after a concurrent disconnect')
}
if ($candidateLockIndex -ge 0 -and $candidateUnlockIndex -gt
    $candidateLockIndex) {
    $candidateCriticalSection = $setCandidateBody.Substring(
        $candidateLockIndex,
        $candidateUnlockIndex - $candidateLockIndex)
    if ($candidateCriticalSection.Contains('ble_gap_conn_find(')) {
        $failures.Add(
            'Candidate publication calls NimBLE while holding candidate_lock')
    }
}
$candidateFenceName = 'candidate_matches_current_fence'
if (-not $transport.Contains($candidateFenceName)) {
    $failures.Add('Candidate locked fence revalidation helper is missing')
} else {
    $candidateFenceBody = Get-CFunctionBody -Text $transport -Name (
        $candidateFenceName)
    foreach ($token in @(
            'connection_handle',
            'connection_generation',
            'active_session_epoch',
            'transport_generation',
            'wallpaper_ble_fence_is_current',
            'peer_identity_equal')) {
        if (-not $candidateFenceBody.Contains($token)) {
            $failures.Add(
                "Candidate locked fence revalidation missing: $token")
        }
    }
}
$invalidateConnectionName = 'invalidate_connection_candidate'
if (-not $transport.Contains($invalidateConnectionName)) {
    $failures.Add(
        'Disconnect does not serialize candidate invalidation with publication')
} else {
    $invalidateConnectionBody = Get-CFunctionBody -Text $transport -Name (
        $invalidateConnectionName)
    if ($invalidateConnectionBody -notmatch (
            '(?s)portENTER_CRITICAL\s*\(\s*&transport->candidate_lock\s*\).*?' +
            'connection_handle.*?candidate_passkey.*?' +
            'portEXIT_CRITICAL\s*\(\s*&transport->candidate_lock\s*\)')) {
        $failures.Add(
            'Disconnect candidate invalidation is not one locked transition')
    }
}
$migrateCandidateName = 'wallpaper_ble_transport_migrate_candidate_identity'
if ($transport.Contains($migrateCandidateName)) {
    $migrateCandidateBody = Get-CFunctionBody -Text $transport -Name (
        $migrateCandidateName)
    foreach ($token in @(
            'candidate_matches_current_connection',
            'portENTER_CRITICAL(&transport->candidate_lock)',
            'transport->candidate_passkey.armed',
            'rebind_candidates_equal(',
            'transport->candidate_passkey.candidate = *resolved_candidate',
            'portEXIT_CRITICAL(&transport->candidate_lock)')) {
        if (-not $migrateCandidateBody.Contains($token)) {
            $failures.Add(
                "Candidate identity migration is not exact and locked: $token")
        }
    }
}
$markRepeatReadyBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_mark_repeat_pairing_ready')
foreach ($token in @(
        'candidate_matches_current_connection',
        'portENTER_CRITICAL(&transport->candidate_lock)',
        'transport->candidate_passkey.armed',
        'rebind_candidates_equal(',
        'transport->candidate_passkey.repeat_pairing_ready = true',
        'portEXIT_CRITICAL(&transport->candidate_lock)')) {
    if (-not $markRepeatReadyBody.Contains($token)) {
        $failures.Add(
            "Repeat-pairing readiness is not an exact worker signal: $token")
    }
}
$clearCandidateBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_clear_candidate_passkey')
if ($clearCandidateBody -notmatch (
        '(?s)portENTER_CRITICAL\s*\(\s*&transport->candidate_lock\s*\).*?' +
        'memset\s*\(\s*&transport->candidate_passkey\s*,\s*0\s*,.*?' +
        'portEXIT_CRITICAL\s*\(\s*&transport->candidate_lock\s*\)')) {
    $failures.Add('Candidate clear does not invalidate every field atomically')
}
$initiateSecurityBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_initiate_security')
if ($initiateSecurityBody -notmatch (
        '(?s)candidate_matches_current_connection.*?' +
        'connection_is_authorized.*?' +
        'ble_gap_security_initiate\s*\(\s*candidate->connection_handle\s*\)')) {
    $failures.Add(
        'Worker security request is not bound to the exact authorized Owner stamp')
}
$passkeyIndex = $gapBody.IndexOf('BLE_GAP_EVENT_PASSKEY_ACTION')
$repeatIndex = $gapBody.IndexOf('BLE_GAP_EVENT_REPEAT_PAIRING')
if ($passkeyIndex -lt 0 -or $repeatIndex -le $passkeyIndex) {
    $failures.Add('GAP callback lacks bounded passkey and repeat-pairing branches')
} else {
    $passkeyBranch = $gapBody.Substring(
        $passkeyIndex, $repeatIndex - $passkeyIndex)
    foreach ($token in @(
            'esp_timer_get_time()',
            'snapshot_candidate_passkey(',
            'now_ms',
            'BLE_SM_IOACT_DISP',
            'ble_sm_inject_io')) {
        if (-not $passkeyBranch.Contains($token)) {
            $failures.Add("Passkey injection validation missing: $token")
        }
    }
    $repeatBranch = $gapBody.Substring($repeatIndex)
    foreach ($token in @(
            'snapshot_candidate_passkey(',
            'repeat_pairing_ready',
            'BLE_GAP_REPEAT_PAIRING_RETRY',
            'BLE_GAP_REPEAT_PAIRING_IGNORE')) {
        if (-not $repeatBranch.Contains($token)) {
            $failures.Add("Repeat-pairing readiness gate missing: $token")
        }
    }
    if ($repeatBranch -match '\bble_store_|\bdelete_bond') {
        $failures.Add('Repeat-pairing callback deletes a bond instead of consulting readiness')
    }
}

if ($transport -notmatch (
        '(?s)BLE_GAP_EVENT_SUBSCRIBE.*?rebind_value_handle.*?' +
        'rebind_notify_subscribed')) {
    $failures.Add('Rebind Notify lacks its own exact subscription flag')
}
$publishRebindBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_publish_rebind_status')
foreach ($token in @(
        'WALLPAPER_REBIND_STATUS_BYTES',
        'expected_candidate',
        'candidate_matches_current_connection',
        'rebind_candidates_equal(',
        'snapshot_rebind_notification',
        'wallpaper_ble_fence_is_current',
        'ble_gatts_notify_custom')) {
    if (-not $publishRebindBody.Contains($token)) {
        $failures.Add("Rebind status publication validation missing: $token")
    }
}
if ($transportHeader -notmatch (
        '(?s)wallpaper_ble_transport_publish_rebind_status\s*\(.*?' +
        'const\s+wallpaper_rebind_candidate_t\s*\*\s*expected_candidate.*?' +
        'WALLPAPER_REBIND_STATUS_BYTES')) {
    $failures.Add(
        'Rebind status publication is not bound to an expected candidate stamp')
}
$disconnectCandidateName =
    'wallpaper_ble_transport_disconnect_candidate'
if (-not $transportHeader.Contains($disconnectCandidateName)) {
    $failures.Add('Exact worker disconnect-candidate API is missing')
} else {
    $disconnectCandidateBody = Get-CFunctionBody -Text $transport -Name (
        $disconnectCandidateName)
    foreach ($token in @(
            'expected_candidate',
            'invalidate_expected_connection_candidate',
            'expected_candidate->connection_handle',
            'ble_gap_terminate')) {
        if (-not $disconnectCandidateBody.Contains($token)) {
            $failures.Add(
                "Worker disconnect can target a newer incarnation: $token")
        }
    }
    if ($disconnectCandidateBody.IndexOf(
            'invalidate_expected_connection_candidate') -gt
        $disconnectCandidateBody.IndexOf('ble_gap_terminate')) {
        $failures.Add(
            'Worker disconnect validates the candidate after termination')
    }
}

foreach ($conversion in @(
        'security_record_from_store',
        'security_record_to_store',
        'security_records_equal')) {
    if (-not $transport.Contains($conversion)) {
        $failures.Add("Portable NimBLE security conversion missing: $conversion")
    }
}
foreach ($field in @(
        'peer_address_type', 'peer_address', 'bond_count', 'key_size',
        'ediv', 'rand_num', 'ltk', 'irk', 'csrk', 'sign_counter',
        'ltk_present', 'irk_present', 'csrk_present', 'authenticated',
        'secure_connections')) {
    if ($transport -notmatch ("(?s)security_record_from_store.*?" +
            [regex]::Escape($field)) -or
        $transport -notmatch ("(?s)security_record_to_store.*?" +
            [regex]::Escape($field))) {
        $failures.Add("Security conversion is not field-by-field: $field")
    }
}
foreach ($adapter in @(
        'wallpaper_ble_transport_snapshot_bond',
        'wallpaper_ble_transport_restore_bond',
        'wallpaper_ble_transport_delete_bond',
        'wallpaper_ble_transport_bond_exists')) {
    $adapterBody = Get-CFunctionBody -Text $transport -Name $adapter
    $storeCall = [regex]::Match(
        $adapterBody, '\bble_store_[a-z0-9_]+\s*\(')
    if (-not $storeCall.Success) {
        $failures.Add("Worker bond adapter bypasses public store API: $adapter")
    }
    if ($adapterBody -match '\bble_hs_(?:lock|unlock)\s*\(') {
        $failures.Add(
            "Worker bond adapter nests the public store API host lock: $adapter")
    }
    if (-not $adapterBody.Contains('bond_store_lock(transport)') -or
        -not $adapterBody.Contains('bond_store_unlock(transport)')) {
        $failures.Add(
            "Worker bond adapter lacks application serialization: $adapter")
    }
}
if ($transport -match '(?m)^void\s+ble_hs_(?:lock|unlock)\s*\(void\)\s*;') {
    $failures.Add('Transport redeclares private host locks instead of using public store APIs')
}
$snapshotBondBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_snapshot_bond')
if ($snapshotBondBody -notmatch (
        '(?s)owner_identity_to_ble_addr.*?' +
        'ble_store_read_our_sec.*?ble_store_read_peer_sec')) {
    $failures.Add('Bond snapshot does not read both security record directions')
}
$restoreBondBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_restore_bond')
if ($restoreBondBody -notmatch (
        '(?s)ble_store_write_our_sec.*?ble_store_write_peer_sec.*?' +
        'ble_store_read_our_sec.*?ble_store_read_peer_sec.*?' +
        'security_records_equal')) {
    $failures.Add('Bond restore does not write and verify both canonical records')
}
$reconcileBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_reconcile_owner_bonds')
if ($reconcileBody -match '\bble_hs_(?:lock|unlock)\s*\(') {
    $failures.Add('Bond reconciliation nests the public store API host lock')
}
if (-not $reconcileBody.Contains('bond_store_lock(transport)') -or
    -not $reconcileBody.Contains('bond_store_unlock(transport)')) {
    $failures.Add('Bond reconciliation lacks application serialization')
}
foreach ($token in @(
        'BLE_STORE_OBJ_TYPE_OUR_SEC',
        'BLE_STORE_OBJ_TYPE_PEER_SEC',
        'collect_security_records',
        'delete_non_owner_records',
        'owner_present')) {
    if (-not $reconcileBody.Contains($token)) {
        $failures.Add("Physical bond reconciliation missing: $token")
    }
}
$collectRecordsBody = Get-CFunctionBody -Text $transport -Name (
    'collect_security_records')
if (-not $collectRecordsBody.Contains('ble_store_iterate')) {
    $failures.Add('Physical bond reconciliation does not enumerate security records')
}
$deleteRecordsBody = Get-CFunctionBody -Text $transport -Name (
    'delete_non_owner_records')
if (-not $deleteRecordsBody.Contains('ble_store_util_delete_peer')) {
    $failures.Add('Physical bond reconciliation does not delete non-Owner peers')
}
$factoryResetTransportBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_factory_reset')
if ($factoryResetTransportBody -match '\bble_hs_(?:lock|unlock)\s*\(' -or
    -not $factoryResetTransportBody.Contains('ble_store_clear')) {
    $failures.Add('Factory reset does not rely on the public store API host lock')
}
if (-not $factoryResetTransportBody.Contains('bond_store_lock(transport)') -or
    -not $factoryResetTransportBody.Contains('bond_store_unlock(transport)')) {
    $failures.Add('Factory reset lacks application store serialization')
}
$bondStoreLockName = 'bond_store_lock'
$bondStoreUnlockName = 'bond_store_unlock'
if (-not $transport.Contains($bondStoreLockName) -or
    -not $transport.Contains($bondStoreUnlockName)) {
    $failures.Add('Dedicated worker bond-store mutex helpers are missing')
} else {
    $bondStoreLockBody = Get-CFunctionBody -Text $transport -Name (
        $bondStoreLockName)
    $bondStoreUnlockBody = Get-CFunctionBody -Text $transport -Name (
        $bondStoreUnlockName)
    if ($bondStoreLockBody -notmatch (
            'xSemaphoreTake\s*\(\s*transport->bond_store_mutex\s*,\s*' +
            'portMAX_DELAY\s*\)')) {
        $failures.Add('Worker bond-store mutex does not serialize complete adapters')
    }
    if (-not $bondStoreUnlockBody.Contains(
            'xSemaphoreGive(transport->bond_store_mutex)')) {
        $failures.Add('Worker bond-store mutex is not released')
    }
}
$transportInitBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_init')
if (-not $transportInitBody.Contains('xSemaphoreCreateMutexStatic(')) {
    $failures.Add('Transport does not initialize its fixed bond-store mutex')
}
$transportDeinitBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_deinit')
if (-not $transportDeinitBody.Contains(
        'vSemaphoreDelete(transport->bond_store_mutex)')) {
    $failures.Add('Transport does not release its bond-store mutex')
}
if (-not $transportInitBody.Contains(
        'wallpaper_protocol_encode_capabilities(') -or
    $transportInitBody -notmatch '!=\s*WALLPAPER_CAPABILITIES_BYTES') {
    $failures.Add('Capabilities value is not codec-initialized fail-closed')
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
foreach ($token in @(
    'notify_in_flight',
    'restart_pending',
    'authorized_stamp',
    'status_notify_subscribed'
)) {
    if (-not ($transportHeader + $notifyGuardHeader).Contains($token)) {
        $failures.Add("Notify lifetime fence missing: $token")
    }
}
foreach ($token in @(
    'wallpaper_ble_notify_guard_acquire',
    'snapshot_authorized_notification',
    'wallpaper_ble_fence_is_authorized',
    'ble_gap_conn_find',
    'security.encrypted',
    'security.authenticated',
    'security.bonded',
    'security.secure_connections',
    'wallpaper_ble_notify_guard_release',
    'ble_gatts_notify_custom'
)) {
    if (-not $publishStatusBody.Contains($token)) {
        $failures.Add("Status notify validation missing: $token")
    }
}
if ($transport -notmatch (
        '(?s)BLE_GAP_EVENT_SUBSCRIBE.*?status_value_handle.*?' +
        'status_notify_subscribed')) {
    $failures.Add('Status notify does not require an exact subscription')
}
$disconnectCallback = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_gap_event_callback')
if ($disconnectCallback -notmatch (
        '(?s)BLE_GAP_EVENT_DISCONNECT.*?' +
        'wallpaper_ble_notify_guard_disconnect_begin.*?' +
        'clear_authorization.*?' +
        'wallpaper_ble_fence_disconnect.*?' +
        'wallpaper_ble_notify_guard_disconnect_finish')) {
    $failures.Add(
        'Disconnect can restart advertising before notify validation drains')
}
$disconnectBranchIndex = $disconnectCallback.IndexOf(
    'BLE_GAP_EVENT_DISCONNECT')
$subscribeBranchIndex = $disconnectCallback.IndexOf(
    'BLE_GAP_EVENT_SUBSCRIBE')
if ($disconnectBranchIndex -lt 0 -or
    $subscribeBranchIndex -le $disconnectBranchIndex) {
    $failures.Add('Disconnect callback branch boundaries are missing')
} else {
    $disconnectBranch = $disconnectCallback.Substring(
        $disconnectBranchIndex,
        $subscribeBranchIndex - $disconnectBranchIndex)
    foreach ($token in @(
            'hold_disconnect_recovery(',
            'invalidate_connection_candidate(',
            'WALLPAPER_BLE_EVENT_DISCONNECTED',
            'wallpaper_ble_notify_guard_disconnect_finish',
            'finish_disconnect_notification_recovery(')) {
        if (-not $disconnectBranch.Contains($token)) {
            $failures.Add(
                "Disconnect callback lacks worker recovery hold: $token")
        }
    }
    if ($disconnectBranch -notmatch (
            '(?s)xQueueSend\s*\(\s*transport->event_queue\s*,\s*' +
            '&event_value\s*,\s*0\s*\)')) {
        $failures.Add(
            'Disconnect callback does not enqueue exact event with zero ticks')
    }
    foreach ($forbidden in @(
            'resume_advertising_after_notification(',
            'start_advertising_now(')) {
        if ($disconnectBranch.Contains($forbidden)) {
            $failures.Add(
                "Disconnect callback automatically resumes advertising: $forbidden")
        }
    }
}
$disconnectAckName =
    'wallpaper_ble_transport_acknowledge_disconnect_recovery'
if (-not $transportHeader.Contains($disconnectAckName)) {
    $failures.Add('Worker disconnect-recovery acknowledgement API is missing')
} else {
    $disconnectAckBody = Get-CFunctionBody -Text $transport -Name (
        $disconnectAckName)
    foreach ($token in @(
            'disconnect_recovery_lock',
            'wallpaper_ble_disconnect_recovery_acknowledge(',
            'disconnect_recovery_candidate',
            'last_acknowledged_disconnect',
            'rebind_candidates_equal(',
            'complete_acknowledged_disconnect_recovery(')) {
        if (-not $disconnectAckBody.Contains($token)) {
            $failures.Add(
                "Disconnect recovery acknowledgement is not exact/idempotent: $token")
        }
    }
    if ($disconnectAckBody.Contains(
            'wallpaper_ble_transport_stop_advertising(')) {
        $failures.Add(
            'Disconnect recovery acknowledgement ends the session or clears its queue')
    }
}
$completeRecoveryName =
    'complete_acknowledged_disconnect_recovery'
if (-not $transport.Contains($completeRecoveryName)) {
    $failures.Add(
        'Ack-before-disconnect-finish cannot complete the advertising handshake')
} else {
    $completeRecoveryBody = Get-CFunctionBody -Text $transport -Name (
        $completeRecoveryName)
    foreach ($token in @(
            'wallpaper_ble_disconnect_recovery_complete(',
            'attempt_disconnect_recovery_completion',
            'wallpaper_ble_transport_readiness_recovery_release(',
            'dispatch_advertising_start(')) {
        if (-not $completeRecoveryBody.Contains($token)) {
            $failures.Add(
                "Disconnect recovery single-owner dispatch missing: $token")
        }
    }
}
$attemptRecoveryName = 'attempt_disconnect_recovery_completion'
if (-not $transport.Contains($attemptRecoveryName)) {
    $failures.Add('Disconnect recovery completion attempt seam is missing')
} else {
    $attemptRecoveryBody = Get-CFunctionBody -Text $transport -Name (
        $attemptRecoveryName)
    foreach ($token in @(
            'disconnect_recovery_lock',
            'wallpaper_ble_notify_guard_open(',
            'wallpaper_ble_notify_guard_close(')) {
        if (-not $attemptRecoveryBody.Contains($token)) {
            $failures.Add(
                "Disconnect recovery owned attempt missing: $token")
        }
    }
    if ($attemptRecoveryBody -match (
            '(?s)portENTER_CRITICAL\s*\([^)]*\).*?' +
            '\b(?:ble_|nimble_)[a-z0-9_]+\s*\(.*?' +
            'portEXIT_CRITICAL\s*\(')) {
        $failures.Add(
            'Disconnect completion calls NimBLE while holding its state lock')
    }
}
foreach ($token in @(
        'wallpaper_ble_disconnect_recovery_t disconnect_recovery',
        'wallpaper_ble_disconnect_recovery_init(')) {
    if (-not ($transportHeader + $transport).Contains($token)) {
        $failures.Add(
            "Transport does not use the single-owner recovery gate: $token")
    }
}
foreach ($forbidden in @(
        'bool disconnect_recovery_held',
        'bool disconnect_recovery_acknowledged',
        '_Atomic bool host_ready',
        '_Atomic bool advertising_requested')) {
    if ($transportHeader.Contains($forbidden)) {
        $failures.Add(
            "Transport retains racy recovery completion state: $forbidden")
    }
}
foreach ($token in @(
        '_Atomic uint64_t state',
        'wallpaper_ble_disconnect_recovery_complete',
        'wallpaper_ble_disconnect_recovery_try_claim',
        'wallpaper_ble_disconnect_recovery_retry',
        'wallpaper_ble_disconnect_recovery_release')) {
    if (-not ($disconnectRecoveryHeader + $disconnectRecovery).Contains(
            $token)) {
        $failures.Add(
            "Fixed recovery state machine is incomplete: $token")
    }
}
foreach ($forbidden in @(
        'advertising_state',
        'host_ready',
        'wallpaper_ble_disconnect_recovery_dispatch_advertising')) {
    if (($disconnectRecoveryHeader + $disconnectRecovery).Contains(
            $forbidden)) {
        $failures.Add(
            "Disconnect recovery retains advertising readiness authority: $forbidden")
    }
}
foreach ($token in @(
        'WALLPAPER_BLE_ADVERTISING_FAILED = 0',
        'WALLPAPER_BLE_ADVERTISING_DEFERRED = 1',
        'WALLPAPER_BLE_ADVERTISING_ACTIVE = 2',
        'WALLPAPER_BLE_RECOVERY_HOLD_EXACT = 1',
        'WALLPAPER_BLE_RECOVERY_HOLD_FAIL_CLOSED = 2',
        '_Atomic uint64_t state',
        '_Atomic uint32_t host_epoch',
        'READINESS_HOST_READY',
        'READINESS_REQUESTED',
        'READINESS_START_CLAIMED',
        'READINESS_ACTIVE',
        'READINESS_START_PENDING',
        'READINESS_RETRY_USED',
        'READINESS_RECOVERY_HELD',
        'wallpaper_ble_transport_readiness_request',
        'wallpaper_ble_transport_readiness_open',
        'wallpaper_ble_transport_readiness_dispatch',
        'wallpaper_ble_transport_readiness_host_sync',
        'wallpaper_ble_transport_readiness_cancel',
        'wallpaper_ble_transport_readiness_recovery_hold',
        'wallpaper_ble_transport_readiness_recovery_release')) {
    if (-not ($transportReadinessHeader + $transportReadiness).Contains(
            $token)) {
        $failures.Add(
            "Unified advertising readiness arbiter is incomplete: $token")
    }
}
if ($transportReadiness -match (
        '\b(?:pthread_|malloc|calloc|realloc|free|ble_gap_|ble_hs_|nimble_)')) {
    $failures.Add(
        'Production readiness arbiter depends on heap, pthread, or NimBLE')
}
if (-not ($transportHeader + $transport).Contains(
        'advertising_readiness')) {
    $failures.Add('Transport does not own the unified readiness arbiter')
}
$hostSyncBody = Get-CFunctionBody -Text $transport -Name (
    'host_sync_callback')
foreach ($token in @(
        'wallpaper_ble_transport_readiness_host_sync(',
        'attempt_advertising_start',
        'abort_advertising_start',
        'before_advertising_active_commit')) {
    if (-not $hostSyncBody.Contains($token)) {
        $failures.Add(
            "Host sync does not join the recovery-release start handshake: $token")
    }
}
if (($transportReadinessHeader + $transportReadiness) -match
        'wallpaper_ble_advertising_blocked_fn|advertising_start_blocked') {
    $failures.Add(
        'Readiness still samples an external recovery predicate')
}
$readinessSyncBody = Get-CFunctionBody -Text $transportReadiness -Name (
    'wallpaper_ble_transport_readiness_host_sync')
if ($readinessSyncBody -notmatch (
        '(?s)READINESS_HOST_READY.*' +
        'wallpaper_ble_transport_readiness_dispatch\s*\(')) {
    $failures.Add(
        'Readiness sync does not publish READY before dispatch')
}
$hostResetBody = Get-CFunctionBody -Text $transport -Name (
    'host_reset_callback')
if (-not $hostResetBody.Contains(
        'wallpaper_ble_transport_readiness_host_reset(')) {
    $failures.Add('Host reset does not invalidate advertising start ownership')
}
foreach ($token in @(
        'wallpaper_ble_notify_guard_open(',
        'wallpaper_ble_transport_readiness_open(',
        'rollback_advertising_open(')) {
    if (-not $startBody.Contains($token)) {
        $failures.Add(
            "Advertising OPEN bypasses the readiness/start arbiter: $token")
    }
}
if (-not $stopBody.Contains(
        'wallpaper_ble_transport_readiness_cancel(')) {
    $failures.Add('Advertising CLOSE does not cancel pending start ownership')
}
foreach ($callbackName in @(
        'attempt_advertising_start',
        'abort_advertising_start',
        'before_advertising_active_commit')) {
    if (-not $transport.Contains($callbackName)) {
        $failures.Add(
            "Advertising readiness callback is missing: $callbackName")
        continue
    }
    $callbackBody = Get-CFunctionBody -Text $transport -Name (
        $callbackName)
    if ($callbackBody -match 'portENTER_CRITICAL\s*\(') {
        $failures.Add(
            "Advertising readiness callback enters an application lock: $callbackName")
    }
}
$holdRecoveryBody = Get-CFunctionBody -Text $transport -Name (
    'hold_disconnect_recovery')
foreach ($token in @(
        'disconnect_recovery_lock',
        'wallpaper_ble_transport_readiness_recovery_hold(',
        'advertising_was_active',
        'readiness_hold',
        'WALLPAPER_BLE_RECOVERY_HOLD_FAIL_CLOSED',
        'abort_advertising_start(')) {
    if (-not $holdRecoveryBody.Contains($token)) {
        $failures.Add(
            "Disconnect hold is not atomic with ACTIVE publication: $token")
    }
}
if ($holdRecoveryBody -match
        '\(void\)wallpaper_ble_transport_readiness_recovery_hold') {
    $failures.Add(
        'Disconnect hold ignores readiness hold failure/rollover')
}
if ($holdRecoveryBody -match (
        '(?s)portENTER_CRITICAL\s*\([^)]*\).*?' +
        'abort_advertising_start\s*\(.*?' +
        'portEXIT_CRITICAL\s*\(')) {
    $failures.Add(
        'Disconnect hold stops NimBLE advertising while holding its state lock')
}
if ($disconnectRecovery -notmatch 'atomic_compare_exchange') {
    $failures.Add('Recovery state machine lacks a linearized CAS owner claim')
}
if ($transportReadiness -notmatch 'atomic_compare_exchange') {
    $failures.Add('Readiness arbiter lacks a linearized CAS start owner')
}
foreach ($token in @(
        'wallpaper_ble_advertising_result_t',
        'wallpaper_ble_transport_advertising_status(')) {
    if (-not $transportHeader.Contains($token)) {
        $failures.Add(
            "Task 6 cannot observe accepted/deferred advertising state: $token")
    }
}
$finishRecoveryName = 'finish_disconnect_notification_recovery'
if (-not $transport.Contains($finishRecoveryName)) {
    $failures.Add('Notify drain cannot publish its recovery completion edge')
} else {
    $finishRecoveryBody = Get-CFunctionBody -Text $transport -Name (
        $finishRecoveryName)
    foreach ($token in @(
            'wallpaper_ble_disconnect_recovery_notification_finished(',
            'complete_acknowledged_disconnect_recovery(')) {
        if (-not $finishRecoveryBody.Contains($token)) {
            $failures.Add(
                "Notify drain recovery edge is incomplete: $token")
        }
    }
}
$publishRebindBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_publish_rebind_status')
$publishStatusBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_publish_status')
foreach ($body in @($publishRebindBody, $publishStatusBody)) {
    if (-not $body.Contains('finish_disconnect_notification_recovery(')) {
        $failures.Add(
            'Final notify release bypasses the recovery completion gate')
    }
}
$startAdvertisingBody = $startBody
if (-not $startAdvertisingBody.Contains(
        'wallpaper_ble_transport_readiness_recovery_is_held(')) {
    $failures.Add(
        'Advertising start bypasses a retained disconnect recovery hold')
}
foreach ($token in @(
        'wallpaper_rebind_candidate_t candidate',
        'bool candidate_ready',
        'bool disconnect_recovery_ready')) {
    if (-not $rebindServiceHeader.Contains($token)) {
        $failures.Add(
            "Service result cannot bind recovery to an exact disconnect: $token")
    }
}
$serviceDisconnectBody = Get-CFunctionBody -Text $rebindService -Name (
    'wallpaper_rebind_service_disconnect')
foreach ($token in @(
        'wallpaper_rebind_journal_open(',
        '!journal_present',
        'attach_candidate(',
        'result.disconnect_recovery_ready = true',
        'rollback_identity_collision(service, false)',
        'rollback_active(')) {
    if (-not $serviceDisconnectBody.Contains($token)) {
        $failures.Add(
            "Service disconnect recovery is not cleanup-gated and exact: $token")
    }
}
if ($stopBody -notmatch 'wallpaper_ble_notify_guard_close') {
    $failures.Add('CLOSE does not suppress a pending notify restart')
}
$deinitBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_deinit')
if ($transportHeader -notmatch (
        'esp_err_t\s+wallpaper_ble_transport_deinit\s*\(')) {
    $failures.Add('Transport deinit cannot report an active-notify failure')
}
if ($deinitBody -match '\bwhile\s*\(' -or
    $deinitBody -match '\bportMAX_DELAY\b') {
    $failures.Add('Transport deinit still contains an unbounded wait')
}
if ($deinitBody -notmatch (
        '(?s)wallpaper_ble_notify_guard_in_flight.*?' +
        'return\s+ESP_ERR_INVALID_STATE.*?nimble_port_deinit')) {
    $failures.Add('Deinit does not fail finitely before destroying active notify state')
}
$publishTransferBody = Get-CFunctionBody -Text $worker -Name (
    'publish_transfer_result')
if ($publishTransferBody -notmatch (
        '(?s)published\s*&&\s*result->status_ready.*?' +
        'wallpaper_transfer_service_status_published')) {
    $failures.Add('Grant acknowledgement advances without a true notification')
}
$publishTransferStateBody = Get-CFunctionBody -Text $worker -Name (
    'publish_transfer_state')
$transferTotalBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_transfer_total_bytes')
if ($publishTransferStateBody -notmatch (
        '(?s)transfer_active\s*=\s*' +
        'status->state\s*==\s*WALLPAPER_STATE_RECEIVING\s*\|\|\s*' +
        'status->state\s*==\s*WALLPAPER_STATE_VERIFYING.*?' +
        'received_bytes\s*=\s*transfer_active\s*\?\s*' +
        'status->next_offset\s*:\s*0U.*?' +
        'total_bytes\s*=\s*wallpaper_io_transfer_total_bytes\s*\(') -or
    $transferTotalBody -notmatch (
        '(?s)!transfer->staging_live.*?' +
        'status->state\s*!=\s*WALLPAPER_STATE_RECEIVING.*?' +
        'status->state\s*!=\s*WALLPAPER_STATE_VERIFYING.*?' +
        'return\s+transfer->metadata.total_length')) {
    $failures.Add(
        'Transfer progress is not terminal-zero and staging-length aware')
}
if ($worker -notmatch (
        '(?s)publish_idle_status\s*\(.*?WALLPAPER_STATE_IDLE.*?' +
        'WALLPAPER_STATUS_FRAME_BYTES')) {
    $failures.Add('Worker lacks an exact 32-byte IDLE Status initializer')
}
if ($worker -notmatch (
        '(?s)publish_idle_status\s*\(.*?WALLPAPER_OP_READY.*?' +
        'wallpaper_protocol_encode_status')) {
    $failures.Add('Initial Status bypasses production READY codec encoding')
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
foreach ($token in @(
    'spiffs_mounted',
    'nvs_open',
    'transport_initialized',
    'WALLPAPER_IO_RESET_TIMEOUT_MS',
    'lifecycle_lock',
    'xTaskGetCurrentTaskHandle'
)) {
    if (-not $worker.Contains($token)) {
        $failures.Add("Worker lifecycle safety missing: $token")
    }
}
if ($factoryResetBody -match 'portMAX_DELAY') {
    $failures.Add('Factory reset still waits without a finite timeout')
}

$deleteCommandTokens = @(
    'APP_UI_CMD_WALLPAPER_DELETE_REVEAL',
    'APP_UI_CMD_WALLPAPER_DELETE_ARM',
    'APP_UI_CMD_WALLPAPER_DELETE_CLOSE',
    'APP_UI_CMD_WALLPAPER_DELETE'
)
foreach ($token in $deleteCommandTokens) {
    if (-not $uiCommand.Contains($token)) {
        $failures.Add("Wallpaper delete command ABI missing: $token")
    }
}
foreach ($contract in @(
    @{ Text = $uiCommand; Pattern = '(?m)^#define APP_UI_COMMAND_VERSION 6U\r?$';
       Failure = 'Animated wallpaper command ABI version was not advanced to 6' },
    @{ Text = $uiState; Pattern = '(?m)^#define APP_UI_MSG_VERSION 9U\r?$';
       Failure = 'Animated wallpaper state ABI version was not advanced to 9' },
    @{ Text = $uiState; Pattern = 'APP_UI_WALLPAPER_ERROR_DELETE_FAILED\s*=\s*0x8001';
       Failure = 'Wallpaper delete failure UI-only ABI value is missing' },
    @{ Text = $uiState; Pattern = 'APP_UI_WALLPAPER_ERROR_ANIMATION_UNAVAILABLE\s*=\s*0x8002';
       Failure = 'Wallpaper animation-unavailable UI-only ABI value is missing' },
    @{ Text = $uiState; Pattern = (
           '(?s)APP_UI_WALLPAPER_ERROR_INTERNAL\s*=\s*0x000e\s*,\s*' +
           '//\s*0x000f\.\.0x0011 are reserved for v2 wire-error mapping\.\s*' +
           'APP_UI_WALLPAPER_ERROR_DELETE_FAILED\s*=\s*0x8001\s*,\s*' +
           'APP_UI_WALLPAPER_ERROR_ANIMATION_UNAVAILABLE\s*=\s*0x8002');
       Failure = 'Task 3 wire-error range 0x000f..0x0011 is not reserved' },
    @{ Text = $taskHeader; Pattern = 'TASK_WALLPAPER_WORKER_DELETE_ITEM';
       Failure = 'Wallpaper worker delete command type is missing' },
    @{ Text = $taskHeader; Pattern = (
           '(?s)typedef\s+enum\s*\{\s*' +
           'TASK_WALLPAPER_DELETE_RESULT_OK\s*=\s*0\s*,\s*' +
           'TASK_WALLPAPER_DELETE_RESULT_NOT_FOUND\s*,\s*' +
           'TASK_WALLPAPER_DELETE_RESULT_STORAGE_IO\s*,?\s*' +
           '\}\s*task_wallpaper_delete_result_code_t\s*;.*?' +
           '(?s)typedef\s+struct\s*\{\s*uint32_t\s+item_id\s*;\s*' +
           'task_wallpaper_delete_result_code_t\s+result\s*;\s*' +
           '\}\s*task_wallpaper_delete_result_t\s*;');
       Failure = 'Wallpaper typed delete result is missing' }
)) {
    if ($contract.Text -notmatch $contract.Pattern) {
        $failures.Add($contract.Failure)
    }
}

$deleteWorkerBody = Get-CFunctionBody -Text $worker -Name (
    'handle_worker_command')
$mapDeleteResultBody = Get-CFunctionBody -Text $worker -Name (
    'map_delete_result')
if ($mapDeleteResultBody -notmatch (
        '(?s)switch\s*\(\s*result\s*\).*?' +
        'case\s+WALLPAPER_REPOSITORY_DELETE_OK\s*:\s*' +
        'return\s+TASK_WALLPAPER_DELETE_RESULT_OK\s*;.*?' +
        'case\s+WALLPAPER_REPOSITORY_DELETE_NOT_FOUND\s*:\s*' +
        'return\s+TASK_WALLPAPER_DELETE_RESULT_NOT_FOUND\s*;.*?' +
        'case\s+WALLPAPER_REPOSITORY_DELETE_STORAGE_IO\s*:\s*' +
        'return\s+TASK_WALLPAPER_DELETE_RESULT_STORAGE_IO\s*;.*?' +
        'default\s*:\s*' +
        'return\s+TASK_WALLPAPER_DELETE_RESULT_STORAGE_IO\s*;')) {
    $failures.Add(
        'Repository delete results are not totally mapped fail-closed')
}
$activeDeleteGuardIndex = $deleteWorkerBody.IndexOf(
    'worker->transfer.staging_live')
$deleteRepositoryIndex = $deleteWorkerBody.IndexOf(
    'wallpaper_repository_delete')
$deleteCountIndex = $deleteWorkerBody.IndexOf(
    'wallpaper_transfer_service_set_repository_count')
$deleteResultIndex = $deleteWorkerBody.IndexOf(
    'TASK_WALLPAPER_RESULT_DELETE_ITEM', $deleteRepositoryIndex)
$deleteRefreshIndex = $deleteWorkerBody.IndexOf(
    'publish_repository_page', $deleteResultIndex)
if ($activeDeleteGuardIndex -lt 0 -or
    $activeDeleteGuardIndex -ge $deleteRepositoryIndex -or
    $deleteWorkerBody -notmatch (
        '(?s)worker->transfer\.staging_live.*?' +
        'TASK_WALLPAPER_RESULT_DELETE_ITEM.*?' +
        '\.result\s*=\s*map_delete_result\s*\(\s*' +
        'WALLPAPER_REPOSITORY_DELETE_STORAGE_IO\s*\).*?' +
        'publish_business_result.*?return\s+false\s*;.*?' +
        'wallpaper_repository_delete')) {
    $failures.Add(
        'Authoritative active-transfer guard does not fail before deletion')
}
if ($deleteRepositoryIndex -lt 0 -or
    $deleteCountIndex -le $deleteRepositoryIndex -or
    $deleteResultIndex -le $deleteCountIndex -or
    $deleteRefreshIndex -le $deleteResultIndex) {
    $failures.Add(
        'Delete order is not repository -> count -> typed result -> refresh')
}
if ($deleteWorkerBody -notmatch (
        '(?s)if\s*\(\s*delete_result\s*==\s*' +
        'WALLPAPER_REPOSITORY_DELETE_OK\s*\)\s*\{.*?' +
        'wallpaper_transfer_service_set_repository_count.*?' +
        'TASK_WALLPAPER_RESULT_DELETE_ITEM.*?' +
        'if\s*\(\s*delete_result\s*==\s*' +
        'WALLPAPER_REPOSITORY_DELETE_OK\s*&&\s*' +
        'delete_result_published\s*\)\s*\{.*?' +
        'publish_repository_page\s*\(\s*worker\s*,\s*0U')) {
    $failures.Add(
        'Delete count/window publication is not success-only at offset 0')
}
if ($deleteWorkerBody -match (
        '\(void\)\s*publish_business_result\s*\(') -or
    $deleteWorkerBody -notmatch (
        '(?s)delete_result_published\s*=\s*' +
        'publish_business_result.*?' +
        'delete_result\s*==\s*WALLPAPER_REPOSITORY_DELETE_OK\s*&&\s*' +
        'delete_result_published.*?publish_repository_page')) {
    $failures.Add(
        'Delete result/page delivery is not checked after slot reservation')
}
if ($deleteWorkerBody -match (
        '\(void\)\s*wallpaper_transfer_service_set_repository_count') -or
    $deleteWorkerBody -notmatch (
        '(?s)repository_count_synced\s*=\s*' +
        'wallpaper_transfer_service_set_repository_count.*?' +
        'if\s*\(\s*!repository_count_synced\s*\).*?ESP_LOGE.*?' +
        '\.result\s*=\s*delete_result_code\s*,.*?' +
        'publish_repository_page')) {
    $failures.Add(
        'Post-delete repository-count invariant result is ignored')
}
if ([regex]::Matches(
        $worker, '\bwallpaper_repository_delete\s*\(').Count -ne 1) {
    $failures.Add(
        'Repository deletion is not owned exclusively by one worker path')
}
if ($task -match '\bwallpaper_repository_delete\s*\(') {
    $failures.Add(
        'Business task directly mutates the wallpaper repository')
}

$takeWorkerCommandBody = Get-CFunctionBody -Text $task -Name (
    'task_wallpaper_take_worker_command')
$deleteSlotReservationIndex = $takeWorkerCommandBody.IndexOf(
    'delete_result_slots_available')
$workerCommandTailAdvanceIndex = $takeWorkerCommandBody.IndexOf(
    '&task->worker_command_queue.tail, tail + 1U')
if ($task -notmatch (
        '(?m)^#define TASK_WALLPAPER_DELETE_RESULT_SLOTS 2U\r?$') -or
    $deleteSlotReservationIndex -lt 0 -or
    $workerCommandTailAdvanceIndex -le $deleteSlotReservationIndex -or
    $takeWorkerCommandBody -notmatch (
        '(?s)TASK_WALLPAPER_WORKER_DELETE_ITEM.*?' +
        'delete_result_slots_available.*?' +
        '&task->worker_command_queue\.tail,\s*tail\s*\+\s*1U')) {
    $failures.Add(
        'Delete two-slot reservation does not precede command tail advance')
}

foreach ($token in @(
    'wallpaper_delete_allowed',
    'APP_UI_CMD_WALLPAPER_DELETE',
    'TASK_WALLPAPER_WORKER_DELETE_ITEM',
    'APP_UI_WALLPAPER_DELETE_PENDING'
)) {
    if (-not $task.Contains($token)) {
        $failures.Add("Task delete concurrency gate missing: $token")
    }
}
$enqueueDeleteBody = Get-CFunctionBody -Text $task -Name 'enqueue_delete'
$enqueueDeleteIndex = $enqueueDeleteBody.IndexOf(
    'enqueue_worker_command_unchecked')
$pendingDeleteIndex = $enqueueDeleteBody.IndexOf(
    'APP_UI_WALLPAPER_DELETE_PENDING')
if ($enqueueDeleteIndex -lt 0 -or
    $pendingDeleteIndex -le $enqueueDeleteIndex) {
    $failures.Add(
        'Delete enters pending before the worker command is enqueued')
}
$frozenItemIndex = $enqueueDeleteBody.IndexOf(
    'task->pending_delete_item_id = item_id')
$frozenIndexIndex = $enqueueDeleteBody.IndexOf(
    'task->state.delete_visible_index')
$acquireDeleteIndex = $enqueueDeleteBody.IndexOf(
    'TASK_WALLPAPER_IO_OWNER_DELETE')
if ($taskHeader -notmatch (
        '(?s)typedef\s+enum\s*\{.*?' +
        'TASK_WALLPAPER_IO_OWNER_IDLE\s*=\s*0\s*,.*?' +
        'TASK_WALLPAPER_IO_OWNER_TRANSFER\s*,.*?' +
        'TASK_WALLPAPER_IO_OWNER_DELETE\s*,.*?' +
        'TASK_WALLPAPER_IO_OWNER_LIFECYCLE.*?' +
        '\}\s*task_wallpaper_io_owner_t\s*;') -or
    $taskHeader -notmatch (
        '_Atomic\s*\(\s*task_wallpaper_io_owner_t\s*\)\s+' +
        'io_owner\s*;') -or
    $taskHeader -match
        '_Atomic\s+bool\s+delete_operation_active\s*;' -or
    $frozenItemIndex -lt 0 -or
    $frozenIndexIndex -le $frozenItemIndex -or
    $acquireDeleteIndex -lt 0 -or
    $frozenItemIndex -le $acquireDeleteIndex -or
    $enqueueDeleteIndex -le $frozenIndexIndex) {
    $failures.Add(
        'Delete CAS ownership does not precede identity/index freeze and enqueue')
}
$ownerAccessor = Get-CFunctionBody -Text $task -Name (
    'task_wallpaper_io_owner')
if ($ownerAccessor -notmatch (
        '(?s)atomic_load_explicit\s*\(\s*' +
        '&task->io_owner\s*,\s*memory_order_acquire\s*\)')) {
    $failures.Add('Worker-readable I/O owner lacks an acquire load')
}
$tryAcquireOwner = Get-CFunctionBody -Text $task -Name (
    'try_acquire_io_owner')
if ($tryAcquireOwner -notmatch (
        '(?s)TASK_WALLPAPER_IO_OWNER_IDLE.*?' +
        'atomic_compare_exchange_strong_explicit\s*\(\s*' +
        '&task->io_owner.*?memory_order_acq_rel.*?' +
        'memory_order_acquire')) {
    $failures.Add(
        'I/O ownership acquisition is not linearized by IDLE compare-and-swap')
}
$releaseOwner = Get-CFunctionBody -Text $task -Name 'release_io_owner'
if ($releaseOwner -notmatch (
        '(?s)atomic_compare_exchange_strong_explicit\s*\(\s*' +
        '&task->io_owner.*?TASK_WALLPAPER_IO_OWNER_IDLE.*?' +
        'memory_order_release')) {
    $failures.Add(
        'I/O ownership release is not a release-ordered owner compare-and-swap')
}
$transferAcquire = Get-CFunctionBody -Text $task -Name (
    'task_wallpaper_try_acquire_transfer')
if ($transferAcquire -notmatch (
        '(?s)try_acquire_io_owner.*?' +
        'TASK_WALLPAPER_IO_OWNER_TRANSFER')) {
    $failures.Add('Worker transfer acquisition does not use shared owner CAS')
}
$lifecycleAcquireName = 'task_wallpaper_try_acquire_lifecycle'
if ($taskHeader -notmatch (
        '(?s)bool\s+' + $lifecycleAcquireName + '\s*\(\s*' +
        'task_wallpaper_t\s*\*\s*task\s*,\s*' +
        'task_wallpaper_io_owner_t\s*\*\s*previous_owner\s*\)\s*;') -or
    $task -notmatch ('\b' + $lifecycleAcquireName + '\s*\(')) {
    $failures.Add(
        'Task API lacks distinct lifecycle ownership acquisition')
} else {
    $lifecycleAcquireBody = Get-CFunctionBody -Text $task -Name (
        $lifecycleAcquireName)
    foreach ($token in @(
        'for (;;)',
        'task_wallpaper_io_owner',
        'TASK_WALLPAPER_IO_OWNER_IDLE',
        'TASK_WALLPAPER_IO_OWNER_TRANSFER',
        'TASK_WALLPAPER_IO_OWNER_DELETE',
        'TASK_WALLPAPER_IO_OWNER_LIFECYCLE',
        'atomic_compare_exchange_strong_explicit',
        '*previous_owner = owner',
        'memory_order_acq_rel',
        'memory_order_acquire'
    )) {
        if (-not $lifecycleAcquireBody.Contains($token)) {
            $failures.Add(
                "Lifecycle ownership acquisition missing: $token")
        }
    }
    if ($lifecycleAcquireBody -notmatch (
            '(?s)TASK_WALLPAPER_IO_OWNER_DELETE.*?' +
            'TASK_WALLPAPER_IO_OWNER_LIFECYCLE.*?' +
            'return\s+false\s*;')) {
        $failures.Add(
            'Lifecycle acquisition does not fail closed for DELETE/LIFECYCLE')
    }
}
$lifecycleReleaseName = 'task_wallpaper_release_lifecycle'
if ($taskHeader -notmatch (
        'bool\s+' + $lifecycleReleaseName +
        '\s*\(\s*task_wallpaper_t\s*\*\s*task\s*\)\s*;') -or
    $task -notmatch ('\b' + $lifecycleReleaseName + '\s*\(')) {
    $failures.Add('Task API lacks owner-checked lifecycle release')
} else {
    $lifecycleReleaseBody = Get-CFunctionBody -Text $task -Name (
        $lifecycleReleaseName)
    if ($lifecycleReleaseBody -notmatch (
            '(?s)release_io_owner.*?' +
            'TASK_WALLPAPER_IO_OWNER_LIFECYCLE')) {
        $failures.Add(
            'Lifecycle release is not owner-checked LIFECYCLE-to-IDLE')
    }
}
$lifecycleRollbackName = 'task_wallpaper_rollback_lifecycle'
if ($taskHeader -notmatch (
        '(?s)bool\s+' + $lifecycleRollbackName + '\s*\(\s*' +
        'task_wallpaper_t\s*\*\s*task\s*,\s*' +
        'task_wallpaper_io_owner_t\s+previous_owner\s*\)\s*;') -or
    $task -notmatch ('\b' + $lifecycleRollbackName + '\s*\(')) {
    $failures.Add('Task API lacks lifecycle acquisition rollback')
} else {
    $lifecycleRollbackBody = Get-CFunctionBody -Text $task -Name (
        $lifecycleRollbackName)
    if ($lifecycleRollbackBody -notmatch (
            '(?s)TASK_WALLPAPER_IO_OWNER_IDLE.*?' +
            'TASK_WALLPAPER_IO_OWNER_TRANSFER.*?' +
            'TASK_WALLPAPER_IO_OWNER_LIFECYCLE.*?' +
            'atomic_compare_exchange_strong_explicit.*?' +
            'previous_owner.*?memory_order_release')) {
        $failures.Add(
            'Lifecycle rollback does not restore the atomically replaced owner')
    }
}
$closedLifecycleName = 'task_wallpaper_try_acquire_closed_lifecycle'
if ($taskHeader -notmatch (
        '(?s)bool\s+' + $closedLifecycleName + '\s*\(\s*' +
        'task_wallpaper_t\s*\*\s*task\s*,\s*' +
        'task_wallpaper_io_owner_t\s*\*\s*previous_owner\s*\)\s*;') -or
    $task -notmatch ('\b' + $closedLifecycleName + '\s*\(')) {
    $failures.Add(
        'Task API lacks session-closed lifecycle admission')
} else {
    $closedLifecycleBody = Get-CFunctionBody -Text $task -Name (
        $closedLifecycleName)
    $closedLifecycleAcquireIndex = $closedLifecycleBody.IndexOf(
        'task_wallpaper_try_acquire_lifecycle')
    $closedLifecycleSessionIndex = $closedLifecycleBody.IndexOf(
        '&task->session_open')
    $closedLifecycleRollbackIndex = $closedLifecycleBody.IndexOf(
        'task_wallpaper_rollback_lifecycle')
    if ($closedLifecycleAcquireIndex -lt 0 -or
        $closedLifecycleSessionIndex -le $closedLifecycleAcquireIndex -or
        $closedLifecycleRollbackIndex -le $closedLifecycleSessionIndex -or
        $closedLifecycleBody -notmatch (
            '(?s)atomic_load_explicit\s*\(\s*&task->session_open\s*,\s*' +
            'memory_order_acquire\s*\).*?' +
            'task_wallpaper_rollback_lifecycle\s*\(\s*' +
            'task\s*,\s*\*previous_owner\s*\).*?return\s+false\s*;')) {
        $failures.Add(
            'Closed lifecycle admission does not CAS before session check and exact rollback')
    }
}
$openSessionBody = Get-CFunctionBody -Text $task -Name 'open_session'
$openOwnerIndex = $openSessionBody.IndexOf(
    'try_acquire_io_owner')
$openStateMutationIndex = $openSessionBody.IndexOf(
    'wallpaper_state_open_app')
$openLastEnqueueIndex = $openSessionBody.LastIndexOf(
    'enqueue_worker_command_unchecked')
$openOwnerReleaseIndex = $openSessionBody.IndexOf(
    'release_io_owner')
$openFinalReturnIndex = $openSessionBody.LastIndexOf(
    'return opened;')
$openOwnerReleaseCount = [regex]::Matches(
    $openSessionBody, '\brelease_io_owner\s*\(').Count
$openReturnCount = [regex]::Matches(
    $openSessionBody, '\breturn\b').Count
if ($openOwnerIndex -lt 0 -or
    $openStateMutationIndex -le $openOwnerIndex -or
    $openLastEnqueueIndex -le $openStateMutationIndex -or
    $openOwnerReleaseIndex -le $openLastEnqueueIndex -or
    $openFinalReturnIndex -le $openOwnerReleaseIndex -or
    $openOwnerReleaseCount -ne 1 -or
    $openReturnCount -ne 2 -or
    $openSessionBody -notmatch (
        '(?s)if\s*\(\s*!try_acquire_io_owner\s*\(\s*task\s*,\s*' +
        'TASK_WALLPAPER_IO_OWNER_LIFECYCLE\s*\)\s*\)\s*\{\s*' +
        'return\s+false\s*;\s*\}')) {
    $failures.Add(
        'OPEN does not hold an IDLE-to-LIFECYCLE CAS through its final enqueue')
}
$closeSessionBody = Get-CFunctionBody -Text $task -Name 'close_session'
if ($closeSessionBody.Contains('release_io_owner')) {
    $failures.Add(
        'Session close clears ownership before the worker closes transfer I/O')
}

$controlBody = Get-CFunctionBody -Text $worker -Name (
    'handle_control_frame')
$dataBody = Get-CFunctionBody -Text $worker -Name (
    'handle_data_frame')
$controlGateIndex = $controlBody.IndexOf(
    'acquire_or_hold_transfer_owner')
$controlBeginIndex = $controlBody.IndexOf(
    'wallpaper_transfer_service_begin')
$controlCommitIndex = $controlBody.IndexOf(
    'wallpaper_transfer_service_commit')
$dataGateIndex = $dataBody.IndexOf(
    'acquire_or_hold_transfer_owner')
$dataServiceIndex = $dataBody.IndexOf(
    'wallpaper_transfer_service_data')
if ($controlGateIndex -lt 0 -or
    $controlBeginIndex -le $controlGateIndex -or
    $controlCommitIndex -le $controlGateIndex -or
    $controlBody -notmatch (
        '(?s)WALLPAPER_OP_BEGIN.*?WALLPAPER_OP_COMMIT.*?' +
        'acquire_or_hold_transfer_owner.*?' +
        'publish_delete_busy.*?return\s*;')) {
    $failures.Add(
        'Worker BEGIN/COMMIT calls are not guarded by shared TRANSFER ownership')
}
if ($dataGateIndex -lt 0 -or
    $dataServiceIndex -le $dataGateIndex -or
    $dataBody -notmatch (
        '(?s)acquire_or_hold_transfer_owner.*?' +
        'publish_delete_busy.*?return\s*;.*?' +
        'wallpaper_transfer_service_data')) {
    $failures.Add(
        'Worker DATA call is not guarded by shared TRANSFER ownership')
}
if ($worker -notmatch '\bacquire_or_hold_transfer_owner\s*\(') {
    $failures.Add('Worker lacks shared TRANSFER ownership acquisition helper')
} else {
    $transferOwnerAcquire = Get-CFunctionBody -Text $worker -Name (
        'acquire_or_hold_transfer_owner')
    if ($transferOwnerAcquire -notmatch (
            '(?s)task_wallpaper_io_owner.*?' +
            'TASK_WALLPAPER_IO_OWNER_TRANSFER.*?' +
            'TASK_WALLPAPER_IO_OWNER_IDLE.*?' +
            'task_wallpaper_try_acquire_transfer')) {
        $failures.Add(
            'Worker transfer helper does not reject non-transfer lifecycle ownership')
    }
}
if ($worker -notmatch '\brelease_transfer_owner_if_no_staging\s*\(') {
    $failures.Add('Worker lacks staging-lifetime ownership release helper')
} else {
    $releaseIfNoStaging = Get-CFunctionBody -Text $worker -Name (
        'release_transfer_owner_if_no_staging')
    if ($releaseIfNoStaging -notmatch (
            '(?s)!\s*worker->transfer\.staging_live.*?' +
            'task_wallpaper_release_transfer')) {
        $failures.Add(
            'Worker does not release TRANSFER owner only after staging ends')
    }
}
if ($controlBody -notmatch (
        '(?s)wallpaper_transfer_service_begin.*?' +
        'release_transfer_owner_if_no_staging.*?' +
        'wallpaper_transfer_service_query\s*\(.*?frame\.version.*?\).*?' +
        'release_transfer_owner_if_no_staging.*?' +
        'wallpaper_transfer_service_commit.*?' +
        'release_transfer_owner_if_no_staging.*?' +
        'wallpaper_transfer_service_abort.*?' +
        'release_transfer_owner_if_no_staging')) {
    $failures.Add(
        'Control service paths do not reconcile owner after every staging transition')
}
if ($dataBody -notmatch (
        '(?s)wallpaper_transfer_service_data.*?' +
        'release_transfer_owner_if_no_staging')) {
    $failures.Add(
        'Data service path does not release owner after terminal invalidation')
}
$handleTransportBody = Get-CFunctionBody -Text $worker -Name (
    'handle_transport_event')
if ($handleTransportBody -notmatch (
        '(?s)wallpaper_transfer_service_disconnect.*?' +
        'release_transfer_owner_if_no_staging')) {
    $failures.Add(
        'Disconnect path does not preserve/reconcile staging ownership')
}
if ($workerTaskBody -notmatch (
        '(?s)wallpaper_transfer_service_poll.*?' +
        'release_transfer_owner_if_no_staging')) {
    $failures.Add(
        'Transfer timeout poll does not release terminal staging ownership')
}
if ($worker -notmatch '\bclose_transfer_and_release\s*\(') {
    $failures.Add('Worker lacks close-and-release ownership helper')
} else {
    $closeTransferBody = Get-CFunctionBody -Text $worker -Name (
        'close_transfer_and_release')
    if ($closeTransferBody -notmatch (
            '(?s)wallpaper_transfer_service_close.*?' +
            'release_transfer_owner_if_no_staging')) {
        $failures.Add(
            'Transfer close does not reconcile shared ownership')
    }
}
$handleWorkerCommandBody = Get-CFunctionBody -Text $worker -Name (
    'handle_worker_command')
if ($handleWorkerCommandBody -notmatch (
        '(?s)TASK_WALLPAPER_WORKER_DELETE_ITEM.*?' +
        'task_wallpaper_io_owner.*?' +
        'TASK_WALLPAPER_IO_OWNER_DELETE.*?' +
        'worker->transfer\.staging_live.*?' +
        'wallpaper_repository_delete')) {
    $failures.Add(
        'Repository delete is not guarded by DELETE owner and dead staging')
}
if ($handleWorkerCommandBody -notmatch (
        '(?s)TASK_WALLPAPER_WORKER_CANCEL_TRANSFER.*?' +
        'wallpaper_transfer_service_close.*?' +
        'release_transfer_owner_if_no_staging.*?' +
        'TASK_WALLPAPER_WORKER_RADIO_STOP.*?' +
        'close_transfer_and_release')) {
    $failures.Add(
        'Cancel/radio-stop paths do not close staging and release owner')
}
$performFactoryResetBody = Get-CFunctionBody -Text $worker -Name (
    'perform_factory_reset')
$resetAcquireIndex = $performFactoryResetBody.IndexOf(
    'task_wallpaper_try_acquire_closed_lifecycle')
$resetCloseIndex = $performFactoryResetBody.IndexOf(
    'wallpaper_transfer_service_close')
$resetEpochIndex = $performFactoryResetBody.IndexOf(
    'worker->active_session_epoch = 0U')
$resetTransportIndex = $performFactoryResetBody.IndexOf(
    'wallpaper_ble_transport_factory_reset')
$resetRepositoryIndex = $performFactoryResetBody.IndexOf(
    'wallpaper_repository_factory_reset')
$resetOwnerStoreIndex = $performFactoryResetBody.IndexOf(
    'wallpaper_owner_store_factory_reset')
$resetServiceIndex = $performFactoryResetBody.IndexOf(
    'wallpaper_transfer_service_factory_reset')
$resetPublishIndex = $performFactoryResetBody.IndexOf(
    'publish_idle_status')
$resetReleaseIndex = $performFactoryResetBody.IndexOf(
    'task_wallpaper_release_lifecycle')
foreach ($resetSideEffect in @(
    @{ Name = 'transfer close'; Index = $resetCloseIndex },
    @{ Name = 'session epoch reset'; Index = $resetEpochIndex },
    @{ Name = 'transport reset'; Index = $resetTransportIndex },
    @{ Name = 'repository reset'; Index = $resetRepositoryIndex },
    @{ Name = 'owner reset'; Index = $resetOwnerStoreIndex },
    @{ Name = 'transfer-service reset'; Index = $resetServiceIndex },
    @{ Name = 'idle-status publish'; Index = $resetPublishIndex }
)) {
    if ($resetAcquireIndex -lt 0 -or
        $resetSideEffect.Index -le $resetAcquireIndex) {
        $failures.Add(
            "Factory reset reservation does not precede $($resetSideEffect.Name)")
    }
}
if ($performFactoryResetBody.Contains('close_transfer_and_release')) {
    $failures.Add(
        'Factory reset releases TRANSFER ownership before reset completes')
}
if ($performFactoryResetBody -notmatch (
        '(?s)if\s*\(\s*!task_wallpaper_try_acquire_closed_lifecycle' +
        '\s*\(\s*worker->business\s*,\s*&previous_owner\s*\)' +
        '\s*\)\s*\{\s*return\s+false\s*;\s*\}')) {
    $failures.Add(
        'Factory reset does not reject open sessions/DELETE before side effects')
}
$resetReleaseCount = [regex]::Matches(
    $performFactoryResetBody,
    '\btask_wallpaper_release_lifecycle\s*\(').Count
$resetReturnCount = [regex]::Matches(
    $performFactoryResetBody, '\breturn\b').Count
$resetFinalReturnIndex = $performFactoryResetBody.LastIndexOf(
    'return reset_succeeded;')
if ($resetReleaseCount -ne 1 -or
    $resetReleaseIndex -le $resetPublishIndex -or
    $resetReleaseIndex -le $resetServiceIndex -or
    $resetFinalReturnIndex -le $resetReleaseIndex -or
    $resetReturnCount -ne 2) {
    $failures.Add(
        'Factory reset does not hold reservation through every reset/failure exit')
}
if (-not $cleanupStartBody.Contains('close_transfer_and_release')) {
    $failures.Add(
        'Worker start-failure cleanup can retain TRANSFER ownership')
}
$workerExitCloseIndex = $workerTaskBody.LastIndexOf(
    'close_transfer_and_release')
$workerExitEpochIndex = $workerTaskBody.LastIndexOf(
    'worker->active_session_epoch = 0U')
if ($workerExitCloseIndex -lt 0 -or
    $workerExitEpochIndex -le $workerExitCloseIndex) {
    $failures.Add(
        'Cooperative worker exit does not close transfer before teardown')
}
if ($workerTaskBody.Contains(
        'task_wallpaper_release_lifecycle')) {
    $failures.Add(
        'Stopped worker releases LIFECYCLE before a successful restart')
}
foreach ($allowedControlCall in @(
    'wallpaper_transfer_service_query',
    'wallpaper_transfer_service_abort'
)) {
    if (-not $controlBody.Contains($allowedControlCall)) {
        $failures.Add(
            "Delete gate incorrectly removed protocol control path: $allowedControlCall")
    }
}
if ($worker -notmatch (
        '(?s)publish_delete_busy\s*\([^)]*\)\s*\{.*?' +
        'WALLPAPER_ERROR_BUSY.*?' +
        'publish_wire_status.*?' +
        'publish_transfer_state')) {
    $failures.Add(
        'Delete transfer rejection does not publish BUSY to wire and business state')
}
foreach ($token in @(
    'APP_UI_WALLPAPER_BLE_STATUS_TRANSFERRING',
    'transfer_total_bytes'
)) {
    if (-not $task.Contains($token)) {
        $failures.Add("Transfer/delete exclusion gate missing: $token")
    }
}
if ($task -notmatch (
        '(?s)TASK_WALLPAPER_RESULT_DELETE_ITEM.*?' +
        'APP_UI_WALLPAPER_ERROR_DELETE_FAILED.*?' +
        'TASK_WALLPAPER_WORKER_LOAD_PAGE')) {
    $failures.Add(
        'Failed or stale deletion does not request repository reconciliation')
}

if ($workerHeader -notmatch (
        'esp_err_t\s+wallpaper_io_worker_stop\s*\(\s*void\s*\)')) {
    $failures.Add('Worker stop cannot propagate a finite shutdown failure')
}
$workerStopBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_worker_stop_locked')
foreach ($token in @(
    'wallpaper_io_shutdown_guard_request_stop',
    'worker_exited',
    'WALLPAPER_IO_STOP_TIMEOUT_MS',
    'wallpaper_ble_transport_deinit'
)) {
    if (-not $workerStopBody.Contains($token)) {
        $failures.Add("Cooperative worker stop missing: $token")
    }
}
foreach ($forbidden in @(
    'xTaskNotifyGive',
    's_worker_task_identity',
    'worker->task_handle'
)) {
    if ($workerStopBody.Contains($forbidden)) {
        $failures.Add(
            "Stop can notify a stale worker task handle: $forbidden")
    }
}
if ($workerStopBody -match (
        'vTaskDelete\s*\(\s*worker->task_handle\s*\)')) {
    $failures.Add('Stop still externally deletes the sole status publisher')
}
if ($workerStopBody.Contains(
        'task_wallpaper_release_lifecycle')) {
    $failures.Add(
        'Stop cleanup releases LIFECYCLE while no worker can service new I/O')
}
$requestIndex = $workerStopBody.IndexOf(
    'wallpaper_io_shutdown_guard_request_stop')
$stopAlreadyRequestedIndex = $workerStopBody.IndexOf(
    'wallpaper_io_shutdown_guard_stop_requested')
$stopAcquireIndex = $workerStopBody.IndexOf(
    'task_wallpaper_try_acquire_closed_lifecycle')
$waitIndex = $workerStopBody.IndexOf('xSemaphoreTake(worker->worker_exited')
$deinitIndex = $workerStopBody.IndexOf('wallpaper_ble_transport_deinit')
if ($stopAlreadyRequestedIndex -lt 0 -or
    $stopAcquireIndex -le $stopAlreadyRequestedIndex -or
    $requestIndex -le $stopAcquireIndex -or
    $waitIndex -le $requestIndex -or
    $deinitIndex -le $waitIndex) {
    $failures.Add(
        'Shutdown order is not retry-check -> reserve -> stop-request -> worker-exited -> transport-deinit')
}
if ($workerStopBody -notmatch (
        '(?s)if\s*\(\s*!wallpaper_io_shutdown_guard_stop_requested' +
        '\s*\(\s*&worker->shutdown_guard\s*\)\s*\)\s*\{.*?' +
        'task_wallpaper_try_acquire_closed_lifecycle.*?' +
        'wallpaper_io_shutdown_guard_request_stop.*?\}')) {
    $failures.Add(
        'Stop retry can reacquire lifecycle after the exiting worker releases it')
}
if ($workerStopBody -notmatch (
        '(?s)if\s*\(\s*!task_wallpaper_try_acquire_closed_lifecycle' +
        '\s*\(\s*worker->business\s*,\s*&previous_owner\s*\)' +
        '\s*\)\s*\{\s*return\s+ESP_ERR_INVALID_STATE\s*;\s*\}')) {
    $failures.Add(
        'Worker stop does not reject open sessions/DELETE before requesting stop')
}
if ($workerStopBody -notmatch (
        '(?s)if\s*\(\s*!wallpaper_io_shutdown_guard_request_stop.*?' +
        '\(void\)task_wallpaper_rollback_lifecycle\s*\(' +
        '\s*worker->business\s*,\s*previous_owner\s*\)\s*;.*?' +
        'return\s+ESP_ERR_INVALID_STATE\s*;')) {
    $failures.Add(
        'Failed stop request does not restore the atomically replaced owner')
}
foreach ($token in @(
    'wallpaper_io_shutdown_guard_stop_requested',
    'ulTaskNotifyTake',
    'WALLPAPER_IO_WORKER_COMMAND_POLL_MS',
    'wallpaper_io_shutdown_guard_mark_worker_exited',
    'xSemaphoreGive(worker->worker_exited)',
    'vTaskDelete(NULL)'
)) {
    if (-not $workerTaskBody.Contains($token)) {
        $failures.Add("Worker does not exit cooperatively: $token")
    }
}
$markExitedIndex = $workerTaskBody.IndexOf(
    'wallpaper_io_shutdown_guard_mark_worker_exited')
$signalExitedIndex = $workerTaskBody.IndexOf(
    'xSemaphoreGive(worker->worker_exited)')
$selfDeleteIndex = $workerTaskBody.IndexOf('vTaskDelete(NULL)')
if ($markExitedIndex -lt 0 -or
    $signalExitedIndex -le $markExitedIndex -or
    $selfDeleteIndex -le $signalExitedIndex) {
    $failures.Add(
        'Worker exit order is not mark-exited -> semaphore -> self-delete')
}
$rollbackBody = Get-CFunctionBody -Text $runtime -Name (
    'rollback_runtime_start')
if ($rollbackBody -notmatch (
        '(?s)wallpaper_io_worker_stop\s*\(\s*\).*?' +
        'return\s+stop_error')) {
    $failures.Add('Runtime rollback does not propagate worker-stop failure')
}

if ($failures.Count -gt 0) {
    throw "Task 6 review regressions ($($failures.Count)):`n$($failures -join "`n")"
}

Write-Output (
    'EEBADGE_WALLPAPER_BLE_REVIEW_OK generations=session+transport ' +
    'ownership=cas-staging-stopped-lifecycle reset=closed-serialized status=32-byte-idle ' +
    'rebind=request-driven bond-store=host-locked-max2 rollback=unregistered')
