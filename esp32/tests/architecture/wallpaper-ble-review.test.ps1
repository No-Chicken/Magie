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
$notifyGuardPath = Join-Path $projectRoot (
    'components/app/providers/ble/wallpaper/wallpaper_ble_notify_guard.c')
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
$transferServicePath = Join-Path $projectRoot (
    'components/app/services/wallpaper/wallpaper_transfer_service.c')
$taskPath = Join-Path $projectRoot 'components/app/tasks/task_wallpaper.c'
$taskHeaderPath = Join-Path $projectRoot 'components/app/tasks/task_wallpaper.h'
$uiCommandPath = Join-Path $projectRoot (
    'components/app_bridge/include/eebadge/events/ui_command.h')
$uiStatePath = Join-Path $projectRoot (
    'components/app_bridge/include/eebadge/events/ui_state.h')
$runtimePath = Join-Path $projectRoot 'components/app/tasks/task_runtime.c'
$animationPlayerPath = Join-Path $projectRoot (
    'components/wallpaper_animation/wallpaper_animation_player.c')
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
$notifyGuard = Get-Content -Raw -LiteralPath $notifyGuardPath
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
$transferService = Get-Content -Raw -LiteralPath $transferServicePath
$task = Get-Content -Raw -LiteralPath $taskPath
$taskHeader = Get-Content -Raw -LiteralPath $taskHeaderPath
$uiCommand = Get-Content -Raw -LiteralPath $uiCommandPath
$uiState = Get-Content -Raw -LiteralPath $uiStatePath
$runtime = Get-Content -Raw -LiteralPath $runtimePath
$animationPlayer = Get-Content -Raw -LiteralPath $animationPlayerPath
$sdkDefaults = Get-Content -Raw -LiteralPath $sdkDefaultsPath
$failures = [Collections.Generic.List[string]]::new()
$gapCallbackInitialBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_gap_event_callback')
$snapshotCallbackBody = Get-CFunctionBody -Text $transport -Name (
    'snapshot_callback_context')

$releaseAnimationFrameBody = Get-CFunctionBody -Text $animationPlayer -Name (
    'wallpaper_animation_player_release')
$releaseUnlockIndex = $releaseAnimationFrameBody.IndexOf('player_unlock(player)')
$releaseNotifyIndex = $releaseAnimationFrameBody.IndexOf('xTaskNotifyGive')
$releaseRelockIndex = $releaseAnimationFrameBody.IndexOf(
    'player_lock(player)',
    $releaseAnimationFrameBody.IndexOf('player_lock(player)') + 1)
if ($releaseNotifyIndex -lt 0 -or
    $releaseUnlockIndex -lt 0 -or
    $releaseNotifyIndex -gt $releaseUnlockIndex -or
    $releaseRelockIndex -gt $releaseUnlockIndex) {
    $failures.Add(
        'Animation frame release touches player after finalizer handoff')
}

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
if ($snapshotCallbackBody -notmatch (
        '(?s)callback_token\s*==\s*token.*?' +
        '\*snapshot\s*=\s*\*context') -or
    $gapCallbackInitialBody -notmatch (
        '(?s)snapshot_callback_context.*?' +
        'callback_snapshot\.connection_incarnation.*?' +
        'stamp_bound_gap_event\s*\(\s*&callback_snapshot')) {
    $failures.Add(
        'GAP callbacks can relabel an old handle with the current incarnation')
}
if ($gapCallbackInitialBody -notmatch (
        '(?s)ble_gap_set_event_cb.*?!=\s*0.*?' +
        'transfer_stop_connect_entry.*?' +
        'release_callback_token\s*\(.*?connection_callback_token.*?' +
        'wallpaper_ble_fence_disconnect.*?' +
        'request_rejected_connection_disconnect')) {
    $failures.Add(
        'ble_gap_set_event_cb failure can leak or prematurely free callback context')
}
$disconnectBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_disconnect')
$releaseConnectionBody = Get-CFunctionBody -Text $transport -Name (
    'release_connection_callback_context')
if ($disconnectBody -notmatch (
        '(?s)snapshot_connection_callback_context.*?' +
        'BLE_HS_ENOTCONN.*?release_connection_callback_context')) {
    $failures.Add(
        'ENOTCONN does not reclaim the exact incarnation callback context')
}
if ($releaseConnectionBody -notmatch (
        '(?s)stop_connect_entered.*?memset.*?' +
        'wallpaper_ble_stop_quiescence_connect_exit')) {
    $failures.Add(
        'Exact ENOTCONN context reclamation leaks stop-connect ownership')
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

# Post-merge Task 6 recovery and request-race gates.  Keep these structural
# checks cross-layer so refactors cannot silently restore the reviewed bugs.
$securedRebindBody = Get-CFunctionBody -Text $rebindService -Name (
    'wallpaper_rebind_service_secured')
$bootReconcileBody = Get-CFunctionBody -Text $rebindService -Name (
    'wallpaper_rebind_service_reconcile_boot')
$journalPreparedBody = Get-CFunctionBody -Text $rebindService -Name (
    'journal_confirms_active_prepared')
$serviceDisconnectBody = Get-CFunctionBody -Text $rebindService -Name (
    'wallpaper_rebind_service_disconnect')
$runtimeAuthorizeBody = Get-CFunctionBody -Text $worker -Name (
    'rebind_authorize_candidate')
$rebindAbortBody = Get-CFunctionBody -Text $worker -Name (
    'rebind_abort_staging')
$authLossBody = Get-CFunctionBody -Text $worker -Name (
    'handle_authentication_failed')
$pendingRequestBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_rebind_request_pending')
$takeTransportEventBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_take_event')
$candidateDisconnectBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_disconnect_candidate')
$authRevokeBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_revoke_authorized_event')
$disconnectCompletionBody = Get-CFunctionBody -Text $transport -Name (
    'complete_stamped_disconnect')
$enqueueRebindBody = Get-CFunctionBody -Text $transport -Name (
    'enqueue_rebind_request')
$faultStopAckBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_rebind_acknowledge_fault_recovery_for_stop')
$rebindPollBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_rebind_worker_poll')
$rebindRadioStopBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_rebind_worker_radio_stop')
$rebindTransportBody = Get-CFunctionBody -Text $worker -Name (
    'handle_rebind_transport_event')
$rebindCoreEventBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_rebind_worker_handle_event')
$radioStartCoreBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_rebind_worker_radio_start_current')
$radioStartTransactionBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_rebind_handle_radio_start')

if ($securedRebindBody -notmatch (
        '(?s)WALLPAPER_REBIND_AUTHORIZE_RUNTIME_CONNECTION.*?' +
        'candidate_is_current.*?journal_mark_owner_committed') -or
    $bootReconcileBody -notmatch (
        '(?s)owner_advanced.*?' +
        'WALLPAPER_REBIND_AUTHORIZE_BOOT_FORWARD') -or
    $runtimeAuthorizeBody -notmatch (
        '(?s)WALLPAPER_REBIND_AUTHORIZE_BOOT_FORWARD.*?' +
        'wallpaper_owner_store_matches.*?' +
        'WALLPAPER_REBIND_AUTHORIZE_RUNTIME_CONNECTION.*?' +
        'wallpaper_ble_transport_authorize_connection')) {
    $failures.Add(
        'Boot-forward and runtime candidate authorization contexts are not exact and separate')
}
if ($journalPreparedBody -notmatch (
        '(?s)wallpaper_rebind_journal_open.*?!present.*?' +
        'durable\.owner_committed.*?durable\.generation.*?' +
        'durable\.candidate_owner') -or
    $securedRebindBody -notmatch (
        '(?s)journal_confirms_active_prepared.*?rollback_active.*?' +
        'ambiguous_owner_persist_failure')) {
    $failures.Add(
        'Ambiguous same-identity journal mark can still destructively roll back OWNER_COMMITTED')
}
if ($serviceDisconnectBody -notmatch (
        '(?s)candidate_equal.*?now_ms\s*>=\s*' +
        'service->session\.deadline_ms.*?WALLPAPER_REBIND_STATE_EXPIRED.*?' +
        'wallpaper_rebind_session_disconnect')) {
    $failures.Add(
        'Exact disconnect does not resolve deadline before cancellation')
}
if ($rebindTransportBody -notmatch (
        '(?s)occurred_at_ms\s*=\s*event->event_time_ms.*?' +
        'occurred_at_valid\s*=.*?WALLPAPER_BLE_EVENT_DISCONNECTED') -or
    -not $rebindCoreEventBody.Contains(
        'wallpaper_rebind_service_disconnect') -or
    -not $rebindCoreEventBody.Contains('event->occurred_at_valid') -or
    -not $rebindCoreEventBody.Contains('event->occurred_at_ms')) {
    $failures.Add(
        'Disconnect deadline is not bound to callback occurrence time')
}
if ($rebindAbortBody -notmatch (
        '(?s)if\s*\(\s*!wallpaper_transfer_service_abort_staging_only.*?' +
        'return\s+false.*?release_transfer_owner_if_no_staging.*?' +
        'refresh_storage_info')) {
    $failures.Add(
        'Rebind staging cleanup releases owner or journal before physical abort confirmation')
}
foreach ($ownedDisconnect in @(
    $disconnectBody, $candidateDisconnectBody, $authRevokeBody
)) {
    if ($ownedDisconnect -notmatch (
            '(?s)BLE_HS_ENOTCONN.*?' +
            'complete_stamped_disconnect.*?' +
            'release_connection_callback_context')) {
        $failures.Add(
            'A worker-owned ENOTCONN path bypasses shared exact completion/release')
    }
}
if ($disconnectCompletionBody -notmatch (
        '(?s)hold_disconnect_recovery.*?' +
        'claim\s*!=\s*DISCONNECT_COMPLETION_CLAIM_OWNED.*?' +
        'return\s+claim.*?xQueueSend.*?' +
        'wallpaper_ble_notify_guard_disconnect_finish')) {
    $failures.Add(
        'Shared disconnect completion lacks single-producer exact delivery')
}
if ($disconnectCompletionBody -notmatch (
        '(?s)esp_timer_get_time.*?event_time_ms.*?' +
        'hold_disconnect_recovery.*?xQueueSend')) {
    $failures.Add(
        'Exact disconnect delivery does not preserve callback occurrence time')
}
foreach ($token in @(
    'rebind_notify_subscribed',
    'pending_rebind_request_valid',
    'rebind_candidates_equal',
    'candidate_matches_current_connection'
)) {
    if (-not $pendingRequestBody.Contains($token)) {
        $failures.Add("Pending suffix-07 request fence missing: $token")
    }
}
if ($takeTransportEventBody -notmatch (
        '(?s)WALLPAPER_BLE_EVENT_REBIND_FRAME.*?' +
        'consume_pending_rebind_request') -or
    $authLossBody -notmatch (
        '(?s)auth_loss_cleanup_required.*?' +
        'auth_loss_cleanup_safe.*?' +
        'wallpaper_owner_store_matches.*?' +
        'wallpaper_io_rebind_candidate_equal.*?' +
        'wallpaper_ble_transport_rebind_request_pending.*?' +
        'wallpaper_ble_transport_authorize_connection.*?false.*?' +
        'return.*?wallpaper_ble_transport_revoke_authorized_event')) {
    $failures.Add(
        'Lost-local-bond suffix-07 request does not narrowly preempt terminal disconnect')
}
if ($enqueueRebindBody -notmatch (
        '(?s)pending_rebind_request_candidate\s*=\s*candidate.*?' +
        'pending_rebind_request_valid\s*=\s*true.*?' +
        'pending_rebind_request_count\s*=\s*1U.*?' +
        'xQueueSend\s*\(.*?0\s*\)\s*==\s*pdTRUE.*?' +
        '!queued.*?pending_rebind_request_candidate\s*=\s*previous.*?' +
        'pending_rebind_request_valid\s*=\s*previous_valid.*?' +
        'pending_rebind_request_count\s*=\s*previous_count') -or
    $authLossBody -notmatch (
        '(?s)exact_same_identity_transaction_active.*?' +
        'wallpaper_ble_transport_rebind_request_pending.*?' +
        'exact_same_identity_transaction_active')) {
    $failures.Add(
        'Suffix-07 pending marker is not atomic with queue success or active transaction fallback')
}
if ($transport -notmatch (
        '(?s)_Static_assert\s*\(\s*' +
        'WALLPAPER_BLE_CALLBACK_QUEUE_DEPTH\s*<\s*UINT8_MAX') -or
    $enqueueRebindBody -notmatch (
        '(?s)pending_rebind_request_count\s*<\s*' +
        'WALLPAPER_BLE_CALLBACK_QUEUE_DEPTH\s*\+\s*1U.*?' +
        'pending_rebind_request_count\+\+')) {
    $failures.Add(
        'Suffix-07 pending count omits the single dequeued in-flight frame')
}
if ($faultStopAckBody -notmatch (
        '(?s)teardown_requested.*?recovery_fault_latched.*?' +
        'fault_recovery_candidate_valid.*?' +
        'acknowledge_disconnect_for_stop.*?' +
        'fault_recovery_candidate.*?' +
        'acknowledged_recovery_for_stop\s*=\s*true') -or
    $radioStartTransactionBody -notmatch (
        '(?s)stale_after_advertising:.*?' +
        'previous_outer_session_epoch.*?' +
        'wallpaper_io_rebind_worker_radio_stop') -or
    $radioStartCoreBody -notmatch (
        '(?s)is_current\(current_ctx\).*?' +
        'before_advertising\(current_ctx\).*?' +
        'is_current\(current_ctx\).*?' +
        'start_advertising')) {
    $failures.Add(
        'Fault-stop recovery or stale RADIO_START compensation lost its exact gate')
}
$faultPollAckIndex = $rebindPollBody.IndexOf(
    'wallpaper_io_rebind_acknowledge_fault_recovery_for_stop')
$faultPollExactStatusIndex = $rebindPollBody.IndexOf(
    '&worker->acknowledged_recovery_candidate', $faultPollAckIndex + 1)
if (-not $rebindRadioStopBody.Contains(
        'wallpaper_io_rebind_acknowledge_fault_recovery_for_stop') -or
    $faultPollAckIndex -lt 0 -or
    $faultPollExactStatusIndex -le $faultPollAckIndex) {
    $failures.Add(
        'Faulted disconnect cannot retry exact stop-only recovery to quiescence')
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
$abortAdvertisingBody = Get-CFunctionBody -Text $transport -Name (
    'abort_advertising_start')
$rollbackAdvertisingBody = Get-CFunctionBody -Text $transport -Name (
    'rollback_advertising_open')
$deinitBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_deinit')
$releaseDeinitializedBody = Get-CFunctionBody -Text $transport -Name (
    'release_deinitialized_transport')
$registerRejectedBody = Get-CFunctionBody -Text $transport -Name (
    'register_rejected_connection')
$claimRejectedBody = Get-CFunctionBody -Text $transport -Name (
    'claim_rejected_connection_termination')
$completeRejectedBody = Get-CFunctionBody -Text $transport -Name (
    'complete_rejected_connection')
$finishRejectedBody = Get-CFunctionBody -Text $transport -Name (
    'finish_rejected_connection_termination')
$requestRejectedBody = Get-CFunctionBody -Text $transport -Name (
    'request_rejected_connection_disconnect')
$retryRejectedBody = Get-CFunctionBody -Text $transport -Name (
    'retry_rejected_connection_disconnect')
if ($transportHeader -notmatch (
        '(?s)rejection_confirmed.*?retry_claimed.*?' +
        'disconnect_observed.*?wallpaper_ble_rejected_connection_t') -or
    $gapCallbackInitialBody -notmatch (
        '(?s)BLE_GAP_EVENT_CONNECT.*?' +
        'register_rejected_connection.*?false\s*,\s*false.*?' +
        'snapshot_callback_context') -or
    $registerRejectedBody -notmatch (
        '(?s)current_generation_owned.*?' +
        '!pending->rejection_confirmed.*?!pending->retry_claimed.*?' +
        'pending->transport_generation') -or
    $claimRejectedBody -notmatch (
        '(?s)!pending->rejection_confirmed.*?pending->retry_claimed.*?' +
        'pending->retry_claimed\s*=\s*true') -or
    $completeRejectedBody -notmatch (
        '(?s)pending->retry_claimed.*?disconnect_observed\s*=\s*true.*?' +
        'collect_rejected_connection_completion_locked') -or
    $finishRejectedBody -notmatch (
        '(?s)disconnect_observed.*?BLE_HS_ENOTCONN.*?' +
        'rejected_completion_waits_for_start_owner.*?' +
        'collect_rejected_connection_completion_locked') -or
    $requestRejectedBody -notmatch (
        '(?s)register_rejected_connection.*?' +
        'claim_rejected_connection_termination.*?ble_gap_terminate.*?' +
        'finish_rejected_connection_termination') -or
    $retryRejectedBody -notmatch (
        '(?s)claim_rejected_connection_termination.*?' +
        'disconnect_observed.*?BLE_HS_ENOTCONN.*?' +
        'ble_gap_terminate.*?finish_rejected_connection_termination') -or
    $startBody -notmatch (
        '(?s)rejected_connection_pending.*?' +
        'wallpaper_ble_transport_begin_stop.*?' +
        'WALLPAPER_BLE_ADVERTISING_CLEANUP_REQUIRED')) {
    $failures.Add(
        'Rejected CONNECT lifecycle lacks provisional/claim/start-owner ABA fences')
}
if ($startBody -notmatch '\bxQueueReset\s*\(') {
    $failures.Add('OPEN does not drain stale BLE callback values')
}
if ($stopBody -notmatch '\bxQueueReset\s*\(') {
    $failures.Add('CLOSE does not drain stale BLE callback values')
}
if ($transportHeader -notmatch (
        '\bbool\s+wallpaper_ble_transport_stop_advertising\s*\(') -or
    $stopBody.Contains('release_advertising_callback_contexts') -or
    $stopBody -notmatch (
        '(?s)!finish_stop_without_rejected_connection.*?return\s+false.*?' +
        'clear_stop_tracking_for_generation.*?xQueueReset') -or
    $deinitBody -notmatch (
        '(?s)wallpaper_ble_host_deinit_attempt.*?' +
        'release_deinitialized_transport') -or
    $releaseDeinitializedBody -notmatch (
        '(?s)release_all_callback_contexts_after_host_stop.*?' +
        'vQueueDelete.*?vSemaphoreDelete.*?memset')) {
    $failures.Add(
        'Final stop is not sealed/closed before mutation or tombstones are reclaimed before host stop')
}
if ($abortAdvertisingBody.Contains(
        'release_advertising_callback_contexts')) {
    $failures.Add(
        'Canceled advertising start reuses callback context before host drain')
}
if ($rollbackAdvertisingBody -notmatch (
        '(?s)stop_external_state_is_quiescent.*?' +
        'wallpaper_ble_stop_quiescence_try_seal')) {
    $failures.Add(
        'Advertising rollback seals without proving external transport quiescence')
}
$stopExternalStateBody = Get-CFunctionBody -Text $transport -Name (
    'stop_external_state_is_quiescent')
if (-not $rollbackAdvertisingBody.Contains(
        'wallpaper_ble_notify_guard_in_flight')) {
    $failures.Add(
        'Advertising rollback lacks a never-opened notify drain proof')
}
$rollbackStopSealIndex = $rollbackAdvertisingBody.IndexOf(
    'wallpaper_ble_stop_quiescence_try_seal')
$rollbackNotifySealIndex = $rollbackAdvertisingBody.IndexOf(
    'wallpaper_ble_notify_guard_try_seal_idle')
if ($rollbackStopSealIndex -lt 0 -or
    $rollbackNotifySealIndex -le $rollbackStopSealIndex) {
    $failures.Add(
        'Advertising rollback can idle-seal notify before CONNECT admission is sealed')
}
$rollbackDeferredIndex = $rollbackAdvertisingBody.IndexOf(
    'return WALLPAPER_BLE_ADVERTISING_DEFERRED')
$rollbackSessionClearIndex = $rollbackAdvertisingBody.IndexOf(
    'active_session_epoch, 0U')
$rollbackFailedIndex = $rollbackAdvertisingBody.IndexOf(
    'return WALLPAPER_BLE_ADVERTISING_FAILED')
if ($rollbackDeferredIndex -lt 0 -or
    $rollbackSessionClearIndex -le $rollbackDeferredIndex -or
    $rollbackFailedIndex -le $rollbackSessionClearIndex -or
    [regex]::Matches(
        $rollbackAdvertisingBody,
        'return\s+WALLPAPER_BLE_ADVERTISING_FAILED').Count -ne 1) {
    $failures.Add(
        'Advertising rollback reports FAILED before CLOSED/session ownership release')
}
$startOwnedIndex = $startBody.IndexOf('active_session_epoch')
$startRecoveryHeldIndex = $startBody.IndexOf(
    'wallpaper_ble_transport_readiness_recovery_is_held')
$startPreflightIndex = $startBody.IndexOf(
    'wallpaper_ble_transport_start_preflight')
$startRetainedIndex = $startBody.IndexOf(
    'WALLPAPER_BLE_START_PREFLIGHT_RETAINED')
$startRejectedIndex = $startBody.IndexOf(
    'WALLPAPER_BLE_START_PREFLIGHT_REJECTED')
$startDestructiveIndex = $startBody.IndexOf(
    'clear_stop_tracking_for_generation')
if ($startOwnedIndex -lt 0 -or
    $startRecoveryHeldIndex -le $startOwnedIndex -or
    $startPreflightIndex -le $startRecoveryHeldIndex -or
    $startRetainedIndex -le $startPreflightIndex -or
    $startRejectedIndex -le $startRetainedIndex -or
    $startDestructiveIndex -le $startRejectedIndex -or
    -not $disconnectRecovery.Contains(
        'wallpaper_ble_transport_start_preflight')) {
    $failures.Add(
        'Advertising start can report FAILED or clear an already-owned transport session')
}
$rollbackPhysicalIndex = $rollbackAdvertisingBody.IndexOf(
    'wallpaper_ble_stop_quiescence_ensure_advertising_stopped')
if ($rollbackPhysicalIndex -lt 0) {
    $failures.Add(
        'Advertising rollback bypasses the generation-scoped physical-stop owner')
}
$startPhysicalBody = Get-CFunctionBody -Text $transport -Name (
    'start_advertising_now_internal')
if ($startPhysicalBody -notmatch (
        '(?s)acquire_callback_context\s*\(\s*transport,\s*' +
        'session_epoch,\s*transport_generation.*?' +
        'advertising_callback_token\s*=.*?callback_token.*?' +
        'ble_gap_adv_start\s*\(.*?' +
        'callback_arg_from_token\(advertising_callback_token\)')) {
    $failures.Add('GAP callback context does not capture the advertising generation')
}
if ($transport -notmatch '(?s)wallpaper_ble_gap_event_callback.*?transport_generation.*?connection_generation') {
    $failures.Add('GAP connection state is not fenced by its captured generation')
}

$transportEventBody = Get-CFunctionBody -Text $worker -Name (
    'handle_transport_event')
if ($transportEventBody -notmatch (
        'event->session_epoch\s*!=\s*' +
        'worker->rebind_worker\.active_session_epoch')) {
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
$workerMigrationBody = Get-CFunctionBody -Text $worker -Name (
    'migrate_legacy_wallpaper_nvs')
$initializationCallCount = [regex]::Matches(
    $worker, '\binitialize_worker_io\s*\(').Count
if ($initializationCallCount -ne 2) {
    $failures.Add(
        'initialize_worker_io must have exactly one production call site')
}
if ($worker -match '\bnvs_flash_init\s*\(') {
    $failures.Add(
        'Wallpaper IO worker must not own global NVS initialization')
}
foreach ($forbiddenStartupCall in @(
    'eebadge_spiffs_mount',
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
$nvsOpenPattern = '\beebadge_nvs_open\s*\('
if ([regex]::Matches($worker, $nvsOpenPattern).Count -ne 3 -or
    [regex]::Matches($workerInitializeBody, $nvsOpenPattern).Count -ne 2 -or
    [regex]::Matches($workerMigrationBody, $nvsOpenPattern).Count -ne 1 -or
    $workerStartBody -match $nvsOpenPattern) {
    $failures.Add(
        'Wallpaper NVS domains must open only in worker initialization/migration')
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
        'cleanup_error\s*!=\s*ESP_OK.*?initialization_error')) {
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
if (-not $worker.Contains('bool start_cleanup_pending;') -or
    $cleanupStartBody -notmatch (
        '(?s)wallpaper_io_transport_cleanup_retry.*?' +
        'transport_error\s*!=\s*ESP_OK.*?' +
        'start_cleanup_pending\s*=\s*true.*?' +
        'return\s+\(esp_err_t\)transport_error.*?' +
        'memset') -or
    $workerStartBody -notmatch (
        '(?s)start_cleanup_pending.*?cleanup_start_failure.*?' +
        'cleanup_error\s*!=\s*ESP_OK.*?return\s+cleanup_error')) {
    $failures.Add(
        'Worker start-failure cleanup cannot retain and retry a failed transport deinit')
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

$rebindGateIndex = $gattAccessBody.IndexOf('characteristic == 7U')
$encryptedGateIndex = $gattAccessBody.IndexOf(
    '!event_value.security.encrypted')
if ($rebindGateIndex -lt 0 -or
    $encryptedGateIndex -le $rebindGateIndex -or
    $gattAccessBody -notmatch (
        '(?s)characteristic\s*==\s*7U.*?' +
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
    $disconnectIndex = $gapBody.IndexOf(
        'BLE_GAP_EVENT_DISCONNECT', $encChangeIndex)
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
            'portENTER_CRITICAL(&transport->disconnect_recovery_lock)',
            'portENTER_CRITICAL(&transport->candidate_lock)',
            'transport->candidate_passkey.armed',
            'rebind_candidates_equal(',
            'transport->candidate_passkey.candidate = *resolved_candidate',
            'transport->live_connection_candidate = *resolved_candidate',
            'transport->queued_connected_candidate = *resolved_candidate',
            'portEXIT_CRITICAL(&transport->candidate_lock)')) {
        if (-not $migrateCandidateBody.Contains($token)) {
            $failures.Add(
                "Candidate identity migration is not exact and locked: $token")
        }
    }
    $identityRecoveryLockIndex = $migrateCandidateBody.IndexOf(
        'disconnect_recovery_lock')
    $identityCandidateLockIndex = $migrateCandidateBody.IndexOf(
        'candidate_lock')
    $identityAcceptedIndex = $migrateCandidateBody.IndexOf(
        'candidate_passkey.candidate = *resolved_candidate')
    $identityLiveIndex = $migrateCandidateBody.IndexOf(
        'live_connection_candidate = *resolved_candidate')
    $identityQueuedIndex = $migrateCandidateBody.IndexOf(
        'queued_connected_candidate = *resolved_candidate')
    if ($identityRecoveryLockIndex -lt 0 -or
        $identityCandidateLockIndex -le $identityRecoveryLockIndex -or
        $identityAcceptedIndex -le $identityCandidateLockIndex -or
        $identityLiveIndex -le $identityAcceptedIndex -or
        $identityQueuedIndex -le $identityAcceptedIndex) {
        $failures.Add(
            'Accepted identity does not migrate exact live/queued mirrors under recovery-before-candidate lock order')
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
        'wallpaper_ble_transport_event_is_authorized.*?' +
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
if (-not $releaseDeinitializedBody.Contains(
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
$disconnectCompletionBody = Get-CFunctionBody -Text $transport -Name (
    'complete_stamped_disconnect')
if ($disconnectCallback -notmatch (
        '(?s)BLE_GAP_EVENT_DISCONNECT.*?' +
        'complete_stamped_disconnect.*?' +
        'release_callback_token_and_stop_connect') -or
    $disconnectCompletionBody -notmatch (
        '(?s)hold_disconnect_recovery.*?' +
        'wallpaper_ble_notify_guard_disconnect_begin.*?' +
        'invalidate_connection_candidate.*?' +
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
            'wallpaper_ble_notify_guard_disconnect_finish',
            'finish_disconnect_notification_recovery(')) {
        if (-not $disconnectCompletionBody.Contains($token)) {
            $failures.Add(
                "Disconnect callback lacks worker recovery hold: $token")
        }
    }
    if ($disconnectBranch -notmatch (
            '(?s)complete_stamped_disconnect\s*\(\s*' +
            'transport\s*,\s*&event_value\s*\)') -or
        $disconnectCompletionBody -notmatch (
            '(?s)xQueueSend\s*\(\s*transport->event_queue\s*,\s*' +
            '&occurred\s*,\s*0\s*\)')) {
        $failures.Add(
            'Disconnect callback does not enqueue exact event with zero ticks')
    }
    foreach ($forbidden in @(
            'resume_advertising_after_notification(',
            'start_advertising_now(')) {
        if ($disconnectBranch.Contains($forbidden) -or
            $disconnectCompletionBody.Contains($forbidden)) {
            $failures.Add(
                "Disconnect callback automatically resumes advertising: $forbidden")
        }
    }
}
$eventCurrentBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_event_is_current')
foreach ($token in @(
        'wallpaper_ble_fence_is_current(',
        'WALLPAPER_BLE_EVENT_DISCONNECTED',
        'disconnect_recovery_lock',
        'wallpaper_ble_disconnect_recovery_is_held(',
        'disconnect_recovery_candidate',
        'rebind_candidates_equal(',
        'last_acknowledged_disconnect_valid',
        'last_acknowledged_disconnect')) {
    if (-not $eventCurrentBody.Contains($token)) {
        $failures.Add(
            "Disconnected event currentness is not exact/recovery-held: $token")
    }
}
if ($eventCurrentBody -notmatch (
        '(?s)if\s*\(.*?wallpaper_ble_fence_is_current.*?' +
        'return\s+true\s*;.*?event->type\s*!=\s*' +
        'WALLPAPER_BLE_EVENT_DISCONNECTED.*?return\s+false\s*;')) {
    $failures.Add(
        'Only DISCONNECTED may use the held-recovery currentness path')
}
$heldCurrentLockIndex = $eventCurrentBody.IndexOf(
    'portENTER_CRITICAL(&mutable_transport->disconnect_recovery_lock)')
$heldCurrentCompareIndex = $eventCurrentBody.IndexOf(
    'rebind_candidates_equal(')
$heldCurrentUnlockIndex = $eventCurrentBody.IndexOf(
    'portEXIT_CRITICAL(&mutable_transport->disconnect_recovery_lock)')
if ($heldCurrentLockIndex -lt 0 -or
    $heldCurrentCompareIndex -le $heldCurrentLockIndex -or
    $heldCurrentUnlockIndex -le $heldCurrentCompareIndex) {
    $failures.Add(
        'Held DISCONNECTED candidate is not compared under its recovery lock')
}
$disconnectAckName =
    'wallpaper_ble_transport_acknowledge_disconnect_recovery'
if (-not $transportHeader.Contains($disconnectAckName)) {
    $failures.Add('Worker disconnect-recovery acknowledgement API is missing')
} else {
    $disconnectAckBody = Get-CFunctionBody -Text $transport -Name (
        'acknowledge_disconnect_recovery')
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
        'journal_open(',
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
        'return\s+ESP_ERR_INVALID_STATE.*?' +
        'wallpaper_ble_host_deinit_attempt')) {
    $failures.Add('Deinit does not fail finitely before destroying active notify state')
}
if ($deinitBody.Contains(
        'wallpaper_ble_transport_stop_advertising') -or
    $deinitBody -notmatch (
        '(?s)active_session_epoch.*?!=\s*0U.*?' +
        'return\s+ESP_ERR_INVALID_STATE.*?' +
        'wallpaper_ble_host_deinit_attempt')) {
    $failures.Add(
        'Deinit mutates an active transport before host stop has succeeded')
}
if (-not $transportHeader.Contains('bool host_stopped;') -or
    $deinitBody -notmatch (
        '(?s)wallpaper_ble_host_deinit_attempt.*?' +
        'deinit_error\s*!=\s*0.*?return.*?' +
        'release_deinitialized_transport') -or
    $transport -notmatch (
        '(?s)stop_nimble_host.*?nimble_port_stop\s*\(\s*\).*?' +
        'deinit_nimble_host.*?nimble_port_deinit\s*\(\s*\)') -or
    $notifyGuard -notmatch (
        '(?s)wallpaper_ble_host_deinit_attempt.*?' +
        '!\*host_stopped.*?stop_host.*?stop_error\s*!=\s*0.*?' +
        'return\s+stop_error.*?\*host_stopped\s*=\s*true.*?' +
        'return\s+deinit_host') -or
    $releaseDeinitializedBody -notmatch (
        '(?s)release_all_callback_contexts_after_host_stop.*?' +
        'vQueueDelete.*?vSemaphoreDelete.*?memset')) {
    $failures.Add(
        'Deinit does not retain all resources across stop/deinit failure and retry its exact phase')
}
$initDeinitIndex = $transportInitBody.IndexOf('nimble_port_deinit')
if ($initDeinitIndex -ge 0 -and
    ($transportInitBody.Contains('(void)nimble_port_deinit()') -or
     -not $transportInitBody.Contains('host_stopped'))) {
    $failures.Add(
        'Transport initialization failure discards a failed NimBLE deinit')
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
$readyStatusBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_ready_status')
$publishIdleBody = Get-CFunctionBody -Text $worker -Name (
    'publish_idle_status')
if ($readyStatusBody -notmatch 'WALLPAPER_STATE_IDLE' -or
    $publishIdleBody -notmatch 'wallpaper_io_ready_status' -or
    $publishIdleBody -notmatch 'WALLPAPER_STATUS_FRAME_BYTES') {
    $failures.Add('Worker lacks an exact 32-byte IDLE Status initializer')
}
if ($readyStatusBody -notmatch 'WALLPAPER_OP_READY' -or
    $publishIdleBody -notmatch 'wallpaper_protocol_encode_status') {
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
    @{ Text = $uiCommand; Pattern = '(?m)^#define APP_UI_COMMAND_VERSION 8U\r?$';
       Failure = 'Wallpaper navigation command ABI version was not advanced to 8' },
    @{ Text = $uiState; Pattern = '(?m)^#define APP_UI_MSG_VERSION 12U\r?$';
       Failure = 'Wallpaper navigation state ABI version was not advanced to 12' },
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
    'refresh_storage_info', $deleteCountIndex)
if ($activeDeleteGuardIndex -lt 0 -or
    $activeDeleteGuardIndex -ge $deleteRepositoryIndex -or
    $deleteWorkerBody -notmatch (
        '(?s)worker->transfer\.staging_live.*?' +
        'TASK_WALLPAPER_RESULT_DELETE_ITEM.*?' +
        '\.result\s*=\s*map_delete_result\s*\(\s*' +
        'WALLPAPER_REPOSITORY_DELETE_STORAGE_IO\s*\).*?' +
        'publish_catalog_result.*?return\s+false\s*;.*?' +
        'wallpaper_repository_delete')) {
    $failures.Add(
        'Authoritative active-transfer guard does not fail before deletion')
}
if ($deleteRepositoryIndex -lt 0 -or
    $deleteCountIndex -le $deleteRepositoryIndex -or
    $deleteRefreshIndex -le $deleteCountIndex -or
    $deleteResultIndex -le $deleteRefreshIndex) {
    $failures.Add(
        'Delete order is not repository -> count/storage-info -> typed result')
}
if ($deleteWorkerBody -notmatch (
        '(?s)if\s*\(\s*delete_result\s*==\s*' +
        'WALLPAPER_REPOSITORY_DELETE_OK\s*\)\s*\{.*?' +
        'wallpaper_transfer_service_set_repository_count.*?' +
        'refresh_storage_info.*?' +
        'TASK_WALLPAPER_RESULT_DELETE_ITEM.*?' +
        'publish_catalog_result')) {
    $failures.Add(
        'Delete count/storage-info update is not success-only before typed result')
}
if ($deleteWorkerBody -match (
        '\(void\)\s*publish_catalog_result\s*\(') -or
    $deleteWorkerBody -notmatch (
        '(?s)delete_result_published\s*=\s*' +
        'publish_catalog_result')) {
    $failures.Add(
        'Delete result delivery is not retained after slot reservation')
}
if ($deleteWorkerBody -match (
        '\(void\)\s*wallpaper_transfer_service_set_repository_count') -or
    $deleteWorkerBody -notmatch (
        '(?s)repository_count_synced\s*=\s*' +
        'wallpaper_transfer_service_set_repository_count.*?' +
        'if\s*\(\s*!repository_count_synced\s*\).*?ESP_LOGE.*?' +
        '\.result\s*=\s*delete_result_code\s*,.*?' +
        'publish_catalog_result')) {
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
        '&task->radio_open')
    $closedLifecycleRollbackIndex = $closedLifecycleBody.IndexOf(
        'task_wallpaper_rollback_lifecycle')
    if ($closedLifecycleAcquireIndex -lt 0 -or
        $closedLifecycleSessionIndex -le $closedLifecycleAcquireIndex -or
        $closedLifecycleRollbackIndex -le $closedLifecycleSessionIndex -or
        $closedLifecycleBody -notmatch (
            '(?s)atomic_load_explicit\s*\(\s*&task->radio_open\s*,\s*' +
            'memory_order_acquire\s*\).*?' +
            'task_wallpaper_rollback_lifecycle\s*\(\s*' +
            'task\s*,\s*\*previous_owner\s*\).*?return\s+false\s*;')) {
        $failures.Add(
            'Closed lifecycle admission does not CAS before radio check and exact rollback')
    }
}
$requestCatalogBody = Get-CFunctionBody -Text $task -Name 'request_catalog'
if ($requestCatalogBody -notmatch (
        '(?s)command_queue_has_capacity.*?catalog_open.*?' +
        'advance_epoch\s*\(\s*&task->catalog_epoch\s*\).*?' +
        'catalog_open\s*,\s*true.*?enqueue_catalog_request') -or
    $requestCatalogBody -match 'try_acquire_io_owner|radio_open') {
    $failures.Add(
        'Resident catalog request is not independent from radio/I/O ownership')
}
$startRadioBody = Get-CFunctionBody -Text $task -Name 'try_start_radio'
if ($startRadioBody -notmatch (
        '(?s)radio_start_pending.*?WALLPAPER_PAGE_CAROUSEL.*?radio_open.*?' +
        'command_queue_has_capacity.*?' +
        'advance_epoch\s*\(\s*&task->radio_epoch\s*\).*?' +
        'radio_open\s*,\s*true.*?' +
        'TASK_WALLPAPER_WORKER_RADIO_START')) {
    $failures.Add('Explicit radio start lacks its own epoch and command admission')
}
$stopRadioBody = Get-CFunctionBody -Text $task -Name 'stop_radio'
if ($stopRadioBody -notmatch (
        '(?s)radio_open.*?command_queue_has_capacity\s*\(\s*task\s*,\s*' +
        '2U\s*,\s*true\s*\).*?radio_open\s*,\s*false.*?' +
        'TASK_WALLPAPER_WORKER_CANCEL_TRANSFER.*?' +
        'TASK_WALLPAPER_WORKER_RADIO_STOP') -or
    $stopRadioBody -match
        'release_io_owner|clear_playback_permission|catalog_open') {
    $failures.Add(
        'Radio stop clears catalog/playback/ownership before worker teardown')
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
    'wallpaper_io_handle_commit_event')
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
        'wallpaper_io_handle_commit_event.*?' +
        'commit_event_finalize.*?' +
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
$pollTransferCleanupBody = Get-CFunctionBody -Text $worker -Name (
    'poll_transfer_cleanup')
if ($pollTransferCleanupBody -notmatch (
        '(?s)wallpaper_transfer_service_poll.*?' +
        'release_transfer_owner_if_no_staging')) {
    $failures.Add(
        'Transfer timeout poll does not release terminal staging ownership')
}
$cleanupRefreshBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_transfer_cleanup_requires_refresh')
if ($cleanupRefreshBody -notmatch (
        '(?s)staging_was_live.*?!\s*transfer->staging_live') -or
    $pollTransferCleanupBody -notmatch (
        '(?s)staging_was_live\s*=\s*worker->transfer\.staging_live.*?' +
        'wallpaper_transfer_service_poll.*?' +
        'wallpaper_io_transfer_cleanup_requires_refresh.*?' +
        'refresh_storage_info')) {
    $failures.Add(
        'Completed deferred staging cleanup does not refresh dynamic Storage Info')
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
    'worker->active_radio_epoch = 0U')
$resetTransportIndex = $performFactoryResetBody.IndexOf(
    'wallpaper_ble_transport_factory_reset')
$resetRepositoryIndex = $performFactoryResetBody.IndexOf(
    'wallpaper_repository_factory_reset')
$resetOwnerStoreIndex = $performFactoryResetBody.IndexOf(
    'wallpaper_io_rebind_worker_factory_reset')
$resetServiceIndex = $performFactoryResetBody.IndexOf(
    'wallpaper_transfer_service_factory_reset')
$resetPublishIndex = $performFactoryResetBody.IndexOf(
    'publish_idle_status')
$resetReleaseIndex = $performFactoryResetBody.IndexOf(
    'task_wallpaper_release_lifecycle')
foreach ($resetSideEffect in @(
    @{ Name = 'transfer close'; Index = $resetCloseIndex },
    @{ Name = 'radio epoch reset'; Index = $resetEpochIndex },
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
    'worker->active_catalog_epoch = 0U')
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
$publishDeleteBody = Get-CFunctionBody -Text $worker -Name (
    'publish_delete_busy')
if ($publishDeleteBody -notmatch (
        '(?s)wallpaper_io_local_error_status.*?' +
        'request_header_recognized.*?request_header')) {
    $failures.Add(
        'Delete transfer BUSY does not preserve typed request identity')
}
foreach ($requestBody in @($controlBody, $dataBody)) {
    if ($requestBody -notmatch (
            '(?s)publish_delete_busy\s*\(\s*worker\s*,\s*' +
            'event->wire_header_recognized\s*,\s*' +
            '&event->wire_header\s*\)')) {
        $failures.Add(
            'Owner BUSY call does not pass bounded transport header identity')
    }
}
if ($handleTransportBody -notmatch (
        '(?s)WALLPAPER_BLE_EVENT_BUSY.*?' +
        'wallpaper_io_local_error_status\s*\(\s*' +
        '&worker->transfer\s*,\s*false\s*,\s*NULL')) {
    $failures.Add(
        'Callback-overflow BUSY does not use active session identity')
}
$securedBody = Get-CFunctionBody -Text $worker -Name 'rebind_worker_publish_ui'
if ($securedBody -notmatch (
        'publish_idle_status\s*\(\s*worker\s*,\s*true\s*\)')) {
    $failures.Add(
        'Secured reconnect READY does not use the negotiated session version')
}
$radioStartBeforeBody = Get-CFunctionBody -Text $worker -Name (
    'radio_start_before_advertising')
$factoryResetBody = Get-CFunctionBody -Text $worker -Name (
    'perform_factory_reset')
$initializeWorkerBody = Get-CFunctionBody -Text $worker -Name (
    'initialize_worker_io')
foreach ($legacyReadyBody in @(
    $radioStartBeforeBody,
    $factoryResetBody,
    $initializeWorkerBody
)) {
    if ($legacyReadyBody -notmatch (
            'publish_idle_status\s*\([^,]+,\s*false\s*\)')) {
        $failures.Add(
            'Startup/reset READY no longer preserves the frozen v1 identity')
    }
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
        'schedule_catalog_refresh')) {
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
    'wallpaper_io_transport_cleanup_retry'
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
$deinitIndex = $workerStopBody.IndexOf(
    'wallpaper_io_transport_cleanup_retry')
if ($stopAlreadyRequestedIndex -lt 0 -or
    $stopAcquireIndex -le $stopAlreadyRequestedIndex -or
    $requestIndex -le $stopAcquireIndex -or
    $waitIndex -le $requestIndex -or
    $deinitIndex -le $waitIndex) {
    $failures.Add(
        'Shutdown order is not retry-check -> reserve -> stop-request -> worker-exited -> transport-deinit')
}
if ($workerStopBody -notmatch (
        '(?s)if\s*\(\s*worker->transport_initialized\s*\).*?' +
        'wallpaper_io_transport_cleanup_retry.*?' +
        'transport_error\s*!=\s*ESP_OK.*?' +
        'return\s+\(esp_err_t\)transport_error.*?' +
        '\}')) {
    $failures.Add(
        'Worker shutdown does not retain transport ownership for a later deinit retry')
}
$transportCleanupAdapterBody = Get-CFunctionBody -Text $worker -Name (
    'deinit_worker_transport')
if (-not $transportCleanupAdapterBody.Contains(
        'wallpaper_ble_transport_deinit') -or
    $worker -notmatch (
        '(?s)wallpaper_io_transport_cleanup_retry.*?' +
        '!\*transport_initialized.*?deinit_transport.*?' +
        'error\s*!=\s*0.*?return\s+error.*?' +
        '\*transport_initialized\s*=\s*false')) {
    $failures.Add(
        'Worker deinit retry seam is not bound to the real transport result')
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

foreach ($token in @(
    'wallpaper_rebind_service_t rebind',
    'wallpaper_io_rebind_worker_t rebind_worker',
    'rebind_service_ports(',
    'rebind_worker_ports(',
    'wallpaper_rebind_service_init(',
    'wallpaper_io_rebind_worker_reconcile_boot(',
    'wallpaper_io_rebind_worker_radio_start(',
    'wallpaper_io_rebind_worker_handle_event(',
    'wallpaper_io_rebind_worker_poll(',
    'wallpaper_transfer_service_abort_staging_only(',
    'wallpaper_rebind_service_factory_reset(')) {
    if (-not $worker.Contains($token)) {
        $failures.Add("Task 6 worker/service binding missing: $token")
    }
}
$corePublishUiBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_rebind_publish_ui')
$coreUiFenceBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_rebind_ui_candidate_is_eligible')
$coreConsumeResultBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_rebind_consume_result')
$businessPublishBody = Get-CFunctionBody -Text $worker -Name (
    'publish_ble_state')
$rebindBusinessAdapterBody = Get-CFunctionBody -Text $worker -Name (
    'rebind_worker_publish_ui')
$coreEventBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_rebind_worker_handle_event')
$coreBusyBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_rebind_handle_busy')
$corePollBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_rebind_worker_poll')
$workerCurrentCandidateBody = Get-CFunctionBody -Text $worker -Name (
    'rebind_worker_candidate_is_current')
$workerUiCandidateBody = Get-CFunctionBody -Text $worker -Name (
    'rebind_worker_candidate_ui_is_eligible')
foreach ($mapping in @(
    @('WALLPAPER_REBIND_STATE_IDLE',
      'WALLPAPER_IO_REBIND_UI_IDLE'),
    @('WALLPAPER_REBIND_STATE_ARMED',
      'WALLPAPER_IO_REBIND_UI_ARMED'),
    @('WALLPAPER_REBIND_STATE_SUCCEEDED',
      'WALLPAPER_IO_REBIND_UI_SUCCEEDED'),
    @('WALLPAPER_REBIND_STATE_EXPIRED',
      'WALLPAPER_IO_REBIND_UI_TERMINAL'),
    @('WALLPAPER_REBIND_STATE_CANCELED',
      'WALLPAPER_IO_REBIND_UI_TERMINAL'),
    @('WALLPAPER_REBIND_STATE_ERROR',
      'WALLPAPER_IO_REBIND_UI_TERMINAL')
)) {
    if ($corePublishUiBody -notmatch (
            '(?s)' + $mapping[0] + '.*?' + $mapping[1])) {
        $failures.Add(
            "Rebind worker UI mapping missing: $($mapping[0])")
    }
}
if ($corePublishUiBody -notmatch (
        '(?s)WALLPAPER_REBIND_STATE_BUSY.*?return\s*;') -or
    $corePublishUiBody -notmatch (
        '(?s)pairing_marker.*?candidate.*?' +
        'WALLPAPER_IO_REBIND_UI_PAIRING')) {
    $failures.Add(
        'BUSY can overwrite the active modal or PAIRING is not retained')
}
if ($worker -match '\bpairing_started\b' -or
    $worker -notmatch (
        '(?s)typedef\s+struct\s*\{\s*bool\s+valid\s*;\s*' +
        'wallpaper_rebind_candidate_t\s+candidate\s*;\s*\}\s*' +
        'wallpaper_io_rebind_candidate_marker_t\s*;') -or
    $worker -notmatch (
        'wallpaper_io_rebind_candidate_marker_t\s+pairing_marker\s*;')) {
    $failures.Add(
        'PAIRING UI state is not bound to one exact candidate marker')
}
foreach ($token in @(
    'worker->connected',
    'worker->connected_candidate',
    'wallpaper_io_rebind_candidate_equal',
    'candidate_is_current',
    'candidate_ui_is_eligible')) {
    if (-not $coreUiFenceBody.Contains($token)) {
        $failures.Add("Candidate UI pre-enqueue fence missing: $token")
    }
}
$uiFenceIndex = $corePublishUiBody.IndexOf(
    'wallpaper_io_rebind_ui_candidate_is_eligible')
$uiEnqueueIndex = $corePublishUiBody.IndexOf(
    'worker->ports.publish_ui')
if ($uiFenceIndex -lt 0 -or $uiEnqueueIndex -le $uiFenceIndex -or
    $corePublishUiBody -notmatch (
        '(?s)begin_pairing.*?pairing_marker\.candidate\s*=\s*\*candidate')) {
    $failures.Add(
        'Candidate UI values are not fenced and marked immediately before enqueue')
}
if ($coreConsumeResultBody -notmatch (
        '(?s)result\.ui_ready.*?result\.candidate_ready.*?' +
        'wallpaper_io_rebind_publish_ui.*?&result\.candidate')) {
    $failures.Add(
        'Value-only rebind UI can publish a stale result candidate')
}
foreach ($field in @(
    'rebind_error_code',
    'rebind_state',
    'rebind_seconds_remaining'
)) {
    if ($businessPublishBody -notmatch (
            '\.' + $field + '\s*=\s*' + $field)) {
        $failures.Add(
            "Business BLE result does not publish value-only field: $field")
    }
}
foreach ($token in @(
    'status->error',
    'status->remaining_seconds',
    'rebind_state',
    'publish_ble_state(')) {
    if (-not $rebindBusinessAdapterBody.Contains($token)) {
        $failures.Add(
            "Rebind business adapter loses exact value: $token")
    }
}
if ($coreEventBody -notmatch (
        '(?s)WALLPAPER_IO_REBIND_EVENT_PASSKEY_DISPLAYED.*?' +
        'wallpaper_rebind_service_pairing\s*\(.*?' +
        'result\.ui_ready.*?result\.candidate_ready.*?' +
        'wallpaper_io_rebind_candidate_equal.*?' +
        'wallpaper_io_rebind_consume_result')) {
    $failures.Add(
        'Exact accepted PASSKEY_DISPLAYED does not advance value UI to PAIRING')
}
if ($coreEventBody -notmatch (
        '(?s)identity_accepted.*?wallpaper_io_rebind_marker_matches.*?' +
        'pairing_marker\.candidate.*?event->candidate')) {
    $failures.Add(
        'Accepted identity resolution does not migrate the exact PAIRING marker')
}
if ($coreBusyBody -notmatch (
        '(?s)busy_terminal_marker\.candidate.*?' +
        'publish_rebind_status.*?wallpaper_io_rebind_publish_ui.*?' +
        '&worker->busy_terminal_marker\.candidate')) {
    $failures.Add(
        'Callback BUSY UI is not re-fenced after status publication')
}
foreach ($token in @(
    'worker->rebind_worker.connected',
    'worker->rebind_worker.connected_candidate',
    'wallpaper_io_rebind_candidate_equal',
    'wallpaper_ble_transport_candidate_is_live')) {
    if (-not $workerCurrentCandidateBody.Contains($token)) {
        $failures.Add(
            "Active candidate currentness is incomplete: $token")
    }
}
foreach ($token in @(
    'WALLPAPER_BLE_EVENT_DISCONNECTED',
    'live_connection_candidate_valid',
    'queued_connected_candidate_valid')) {
    if ($workerCurrentCandidateBody.Contains($token) -or
        -not $workerUiCandidateBody.Contains($token)) {
        $failures.Add(
            "Active and terminal-UI candidate currentness are not split: $token")
    }
}
if ($corePollBody -notmatch (
        '(?s)candidate_is_current.*?wallpaper_rebind_service_poll') -or
    $corePollBody.Contains('candidate_ui_is_eligible') -or
    $coreUiFenceBody -notmatch (
        '(?s)WALLPAPER_REBIND_STATE_EXPIRED.*?' +
        'WALLPAPER_REBIND_STATE_CANCELED.*?' +
        'WALLPAPER_REBIND_STATE_ERROR.*?' +
        'candidate_ui_is_eligible')) {
    $failures.Add(
        'Held DISCONNECTED currentness can still enter service polling or nonterminal UI')
}
foreach ($token in @(
    'wallpaper_ble_transport_snapshot_bond(',
    'wallpaper_ble_transport_delete_bond(',
    'wallpaper_ble_transport_restore_bond(',
    'wallpaper_ble_transport_bond_exists(',
    'wallpaper_ble_transport_set_candidate_passkey(',
    'wallpaper_ble_transport_migrate_candidate_identity(',
    'wallpaper_ble_transport_reconcile_owner_bonds(',
    'wallpaper_ble_transport_disconnect_candidate(',
    'wallpaper_ble_transport_publish_rebind_status(',
    'wallpaper_ble_transport_acknowledge_disconnect_recovery(',
    'wallpaper_ble_transport_acknowledge_disconnect_for_stop(',
    'wallpaper_ble_transport_disconnect_recovery_released(',
    'wallpaper_ble_transport_disconnect_stop_status(',
    'wallpaper_ble_transport_initiate_security(',
    'wallpaper_ble_transport_mark_repeat_pairing_ready(',
    'wallpaper_ble_transport_advertising_status(')) {
    if (-not $worker.Contains($token)) {
        $failures.Add("Task 5 worker API is not bound: $token")
    }
}
foreach ($token in @(
    'pending_disconnect_event',
    'wallpaper_ble_disconnect_delivery_t disconnect_delivery',
    'wallpaper_ble_disconnect_delivery_begin',
    'wallpaper_ble_disconnect_delivery_producer_complete',
    'wallpaper_ble_disconnect_delivery_consume_queued',
    'wallpaper_ble_disconnect_delivery_take_pending',
    'wallpaper_ble_disconnect_delivery_clear',
    'take_pending_disconnect_event')) {
    if (-not ($transport + "`n" + $transportHeader).Contains($token)) {
        $failures.Add(
            "Exact queue-full disconnect slot is not wired: $token")
    }
}
foreach ($token in @(
    'disconnect_stop_candidate',
    'disconnect_stop_intent_valid',
    'live_connection_candidate',
    'queued_connected_candidate',
    'suppress_disconnect_recovery_resume',
    'WALLPAPER_BLE_DISCONNECT_STOP_RECONNECT',
    'WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT')) {
    if (-not ($transport + "`n" + $transportHeader).Contains($token)) {
        $failures.Add("Exact stop recovery contract missing: $token")
    }
}
$stopAckWrapperBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_acknowledge_disconnect_for_stop')
$normalAckWrapperBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_acknowledge_disconnect_recovery')
$exactAckBody = Get-CFunctionBody -Text $transport -Name (
    'acknowledge_disconnect_recovery')
$suppressResumeBody = Get-CFunctionBody -Text $transport -Name (
    'suppress_disconnect_recovery_resume')
$completeRecoveryBody = Get-CFunctionBody -Text $transport -Name (
    'complete_acknowledged_disconnect_recovery')
$recoveryLifecycleBody = Get-CFunctionBody -Text $transport -Name (
    'disconnect_recovery_lifecycle_is_current')
$attemptRecoveryBody = Get-CFunctionBody -Text $transport -Name (
    'attempt_disconnect_recovery_completion')
$stopStatusBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_disconnect_stop_status')
$beginStopBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_begin_stop')
$finalStopBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_stop_advertising')
$startForStopBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_start_advertising')
$recordConnectedBody = Get-CFunctionBody -Text $transport -Name (
    'record_connected_candidate')
$stopGapCallbackBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_gap_event_callback')
$stopTakeEventBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_take_event')
$stopSeam = $disconnectRecovery + "`n" + $disconnectRecoveryHeader
if ($transport -match
        '\(void\)wallpaper_ble_stop_quiescence_finish') {
    $failures.Add('Transport ignores a STOPPING-to-CLOSED transition failure')
}
foreach ($token in @(
    'STOP_SEALED',
    'STOP_CLOSED',
    'WALLPAPER_BLE_STOP_CONNECT_SEALED',
    'wallpaper_ble_stop_quiescence_try_seal',
    'atomic_compare_exchange')) {
    if (-not $stopSeam.Contains($token)) {
        $failures.Add("Sealed stop CAS contract missing: $token")
    }
}
if (-not $transportHeader.Contains('bool stop_connect_entered;')) {
    $failures.Add(
        'Callback context does not retain exact stop-connect entry ownership')
}
if (-not $transport.Contains('release_callback_token_and_stop_connect')) {
    $failures.Add(
        'DISCONNECT lacks a single context-release/connect-exit finally edge')
} else {
    $disconnectFinallyBody = Get-CFunctionBody -Text $transport -Name (
        'release_callback_token_and_stop_connect')
    if ($disconnectFinallyBody -notmatch (
            '(?s)stop_connect_entered.*?memset.*?' +
            'wallpaper_ble_stop_quiescence_connect_exit')) {
        $failures.Add(
            'DISCONNECT finally does not consume exact entry ownership after context release')
    }
}
if ($disconnectBranch -notmatch (
        '(?s)complete_stamped_disconnect.*?' +
        'disconnect_finally:.*?' +
        'release_callback_token_and_stop_connect')) {
    $failures.Add(
        'DISCONNECT releases connect ownership before exact cleanup/enqueue finishes')
}
if ($disconnectCompletionBody -notmatch (
        '(?s)hold_disconnect_recovery.*?clear_live_connection_candidate.*?' +
        'xQueueSend.*?finish_disconnect_notification_recovery')) {
    $failures.Add(
        'Shared DISCONNECT completion reorders exact cleanup/enqueue')
}
if ($stopGapCallbackBody -notmatch (
        '(?s)WALLPAPER_BLE_STOP_CONNECT_SEALED.*?' +
        'request_rejected_connection_disconnect.*?return\s+0') -or
    $stopGapCallbackBody -notmatch (
        '(?s)transfer_stop_connect_entry.*?record_connected_candidate')) {
    $failures.Add(
        'Late sealed CONNECT is not rejected or accepted CONNECT ownership is not transferred')
}
$stopAckAdapterBody = Get-CFunctionBody -Text $worker -Name (
    'rebind_worker_acknowledge_disconnect_for_stop')
$stopStatusAdapterBody = Get-CFunctionBody -Text $worker -Name (
    'rebind_worker_disconnect_stop_status')
if ($normalAckWrapperBody -notmatch (
        '(?s)acknowledge_disconnect_recovery\s*\(.*?false\s*\)') -or
    $stopAckWrapperBody -notmatch (
        '(?s)acknowledge_disconnect_recovery\s*\(.*?true\s*\)')) {
    $failures.Add(
        'Normal and teardown disconnect acknowledgements are not distinct')
}
$exactCandidateIndex = $exactAckBody.IndexOf(
    'disconnect_recovery_candidate')
$suppressIntentIndex = $exactAckBody.IndexOf(
    'suppress_disconnect_recovery_resume')
$recoveryAckIndex = $exactAckBody.IndexOf(
    'wallpaper_ble_disconnect_recovery_acknowledge')
if ($exactCandidateIndex -lt 0 -or $suppressIntentIndex -le $exactCandidateIndex -or
    $recoveryAckIndex -le $suppressIntentIndex) {
    $failures.Add(
        'Teardown stop intent is not recorded after exact match and before ack')
}
$cancelResumeIndex = $suppressResumeBody.IndexOf(
    'wallpaper_ble_transport_readiness_cancel')
$recordStopIndex = $suppressResumeBody.IndexOf(
    'disconnect_stop_candidate = *candidate')
$validateStopIndex = $suppressResumeBody.IndexOf(
    'disconnect_stop_intent_valid = true')
if ($cancelResumeIndex -lt 0 -or $recordStopIndex -le $cancelResumeIndex -or
    $validateStopIndex -le $recordStopIndex) {
    $failures.Add(
        'Exact stop intent does not cancel recovery advertising before becoming valid')
}
$releaseHoldIndex = $completeRecoveryBody.IndexOf(
    'wallpaper_ble_transport_readiness_recovery_release')
$skipResumeIndex = $completeRecoveryBody.IndexOf(
    'disconnect_recovery_resume_is_suppressed')
$resumeAdvertisingIndex = $completeRecoveryBody.IndexOf(
    'dispatch_advertising_start')
if ($releaseHoldIndex -lt 0 -or $skipResumeIndex -le $releaseHoldIndex -or
    $resumeAdvertisingIndex -le $skipResumeIndex) {
    $failures.Add(
        'Recovery completion does not suppress teardown resume before generic resume')
}
if ($recoveryLifecycleBody.Contains(
        'wallpaper_ble_transport_readiness_status') -or
    -not $recoveryLifecycleBody.Contains('active_session_epoch') -or
    -not $recoveryLifecycleBody.Contains('transport_generation') -or
    -not $attemptRecoveryBody.Contains(
        'disconnect_recovery_lifecycle_is_current') -or
    -not $exactAckBody.Contains(
        'disconnect_recovery_lifecycle_is_current')) {
    $failures.Add(
        'Disconnect recovery lifecycle completion still depends on advertising readiness')
}
foreach ($token in @(
    'disconnect_stop_intent_valid',
    'disconnect_stop_candidate',
    'last_acknowledged_disconnect_valid',
    '!wallpaper_ble_disconnect_recovery_is_held',
    '!wallpaper_ble_transport_readiness_recovery_is_held',
    'wallpaper_ble_notify_guard_try_seal_idle',
    'live_connection_candidate_valid',
    'queued_connected_candidate_valid',
    'WALLPAPER_BLE_DISCONNECT_STOP_RECONNECT',
    'WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT')) {
    if (-not $stopStatusBody.Contains($token)) {
        $failures.Add("Exact teardown release proof missing: $token")
    }
}
if ($stopStatusBody.Contains('wallpaper_ble_notify_guard_acquire') -or
    $stopStatusBody.Contains('wallpaper_ble_notify_guard_release')) {
    $failures.Add(
        'Teardown status uses a shared notify admission instead of an exclusive idle seal')
}
$stopSealIndex = $stopStatusBody.IndexOf(
    'wallpaper_ble_stop_quiescence_try_seal')
$notifySealIndex = $stopStatusBody.IndexOf(
    'wallpaper_ble_notify_guard_try_seal_idle')
if ($stopSealIndex -lt 0 -or $notifySealIndex -le $stopSealIndex) {
    $failures.Add(
        'Notify idle seal can strand a CONNECT callback before stop admission is sealed')
}
$statusRecoveryLockIndex = $stopStatusBody.IndexOf(
    'disconnect_recovery_lock')
$statusCandidateLockIndex = $stopStatusBody.IndexOf(
    'candidate_lock')
if ($statusRecoveryLockIndex -lt 0 -or
    $statusCandidateLockIndex -le $statusRecoveryLockIndex) {
    $failures.Add(
        'Teardown release does not serialize recovery before live/queued connection state')
}
if ($recordConnectedBody -notmatch (
        '(?s)disconnect_recovery_lock.*?candidate_lock.*?' +
        'live_connection_candidate\s*=\s*candidate.*?' +
        'queued_connected_candidate\s*=\s*candidate') -or
    $stopGapCallbackBody -notmatch (
        '(?s)BLE_GAP_EVENT_CONNECT.*?record_connected_candidate.*?' +
        'xQueueSend') -or
    $stopTakeEventBody -notmatch (
        '(?s)xQueueReceive.*?WALLPAPER_BLE_EVENT_CONNECTED.*?' +
        'clear_queued_connected_candidate')) {
    $failures.Add(
        'CONNECTED live/queued mirror is not atomically tracked through FIFO delivery')
}
if ($stopAckAdapterBody -notmatch
        'wallpaper_ble_transport_acknowledge_disconnect_for_stop' -or
    $stopStatusAdapterBody -notmatch (
        '(?s)wallpaper_ble_transport_disconnect_stop_status.*?' +
        'WALLPAPER_BLE_DISCONNECT_STOP_RECONNECT.*?' +
        'WALLPAPER_IO_REBIND_STOP_RECONNECT.*?' +
        'WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT.*?' +
        'WALLPAPER_IO_REBIND_STOP_QUIESCENT')) {
    $failures.Add('Worker teardown adapters bypass the exact stop contract')
}
$beginStopRequestIndex = $beginStopBody.IndexOf(
    'wallpaper_ble_stop_quiescence_request')
$beginStopCancelIndex = $beginStopBody.IndexOf(
    'wallpaper_ble_transport_readiness_cancel')
$beginStopPhysicalIndex = $beginStopBody.IndexOf(
    'wallpaper_ble_stop_quiescence_ensure_advertising_stopped')
if ($beginStopRequestIndex -lt 0 -or
    $beginStopCancelIndex -le $beginStopRequestIndex -or
    $beginStopPhysicalIndex -le $beginStopCancelIndex) {
    $failures.Add(
        'Begin-stop does not resume an existing stop phase before physical stop')
}
if ($finalStopBody.Contains('ble_gap_adv_stop')) {
    $failures.Add(
        'SEALED-to-CLOSED final stop repeats the physical advertising stop')
}
if ($transport -notmatch (
        '(?s)stop_advertising_for_quiescence\s*\([^)]*\)\s*\{.*?' +
        'ble_gap_adv_stop\s*\(\).*?BLE_HS_EALREADY.*?BLE_HS_ENOTCONN')) {
    $failures.Add(
        'Physical advertising stop does not normalize already-stopped results')
}
if ($beginStopBody.Contains('release_advertising_callback_contexts') -or
    $finalStopBody.Contains('release_advertising_callback_contexts')) {
    $failures.Add(
        'Radio stop reclaims callback tombstones before NimBLE host drain')
}
foreach ($forbidden in @(
    'active_session_epoch, 0U',
    'wallpaper_ble_fence_end_session',
    'xQueueReset',
    'wallpaper_ble_notify_guard_close',
    'wallpaper_ble_transport_disconnect(')) {
    if ($beginStopBody.Contains($forbidden)) {
        $failures.Add("Begin-stop prematurely ends transport ownership: $forbidden")
    }
}
$connectEntryBody = Get-CFunctionBody -Text $transport -Name (
    'enter_stop_connect_for_callback')
if ($startForStopBody -notmatch
        'wallpaper_ble_stop_quiescence_begin' -or
    $finalStopBody -notmatch
        'finish_stop_without_rejected_connection' -or
    $stopGapCallbackBody -notmatch (
        '(?s)BLE_GAP_EVENT_CONNECT.*?' +
        'enter_stop_connect_for_callback.*?' +
        'transfer_stop_connect_entry.*?' +
        'record_connected_candidate') -or
    $stopGapCallbackBody -notmatch (
        '(?s)BLE_GAP_EVENT_DISCONNECT.*?' +
        'release_callback_token_and_stop_connect') -or
    $connectEntryBody -notmatch (
        '(?s)portENTER_CRITICAL.*?' +
        'wallpaper_ble_stop_quiescence_connect_enter_reopen_seal.*?' +
        'stop_connect_entered\s*=\s*true.*?' +
        'portEXIT_CRITICAL')) {
    $failures.Add(
        'CONNECT callbacks are not generation-linearized with begin-stop')
}
foreach ($token in @(
    'wallpaper_ble_stop_quiescence_try_seal',
    '!wallpaper_ble_disconnect_recovery_is_held',
    '!wallpaper_ble_transport_readiness_start_is_claimed',
    '!wallpaper_ble_transport_readiness_recovery_is_held',
    'live_connection_candidate_valid',
    'queued_connected_candidate_valid')) {
    if (-not $stopStatusBody.Contains($token)) {
        $failures.Add("Global stop quiescence proof missing: $token")
    }
}
$stopPhysicalBody = Get-CFunctionBody -Text $transport -Name (
    'stop_advertising_for_quiescence')
if (-not $transportReadinessHeader.Contains(
        'wallpaper_ble_transport_readiness_start_is_claimed') -or
    $transportReadiness -notmatch (
        '(?s)wallpaper_ble_transport_readiness_start_is_claimed.*?' +
        'READINESS_START_CLAIMED') -or
    $stopPhysicalBody -notmatch (
        '(?s)ble_gap_adv_stop.*?' +
        '!wallpaper_ble_transport_readiness_start_is_claimed.*?' +
        'release_advertising_callback_tokens') -or
    $stopGapCallbackBody -notmatch (
        '(?s)!snapshot_callback_context.*?' +
        'BLE_GAP_EVENT_CONNECT.*?ble_gap_terminate')) {
    $failures.Add(
        'In-flight physical advertising owner can outlive stop/token ownership')
}
$radioStopCoreBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_rebind_worker_radio_stop')
$stopCorePollBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_rebind_worker_poll')
$teardownCompleteBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_rebind_worker_teardown_complete')
$beginStopCoreIndex = $radioStopCoreBody.IndexOf('ports.begin_stop')
$closeForStopIndex = $radioStopCoreBody.IndexOf(
    'wallpaper_rebind_service_close')
if ($beginStopCoreIndex -lt 0 -or
    $closeForStopIndex -le $beginStopCoreIndex -or
    $stopCorePollBody -notmatch (
        '(?s)teardown_requested.*?!worker->stop_begin_succeeded.*?' +
        'ports\.begin_stop.*?disconnect_stop_status\s*\(.*?NULL')) {
    $failures.Add(
        'Worker does not begin stop before service close and poll global quiescence')
}
if (-not $worker.Contains('bool transport_session_owned;') -or
    $worker -notmatch (
        '(?s)result\s*==\s*WALLPAPER_BLE_ADVERTISING_FAILED.*?' +
        'return\s+false.*?' +
        'transport_session_owned\s*=\s*true') -or
    $teardownCompleteBody -notmatch '!worker->transport_session_owned') {
    $failures.Add(
        'Worker can complete teardown while an accepted transport session is still owned')
}
$workerInitializeBody = Get-CFunctionBody -Text $worker -Name (
    'initialize_worker_io')
$transportInitIndex = $workerInitializeBody.IndexOf(
    'wallpaper_ble_transport_init')
$rebindInitIndex = $workerInitializeBody.IndexOf(
    'wallpaper_rebind_service_init')
$reconcileBootIndex = $workerInitializeBody.IndexOf(
    'wallpaper_io_rebind_worker_reconcile_boot')
if ($transportInitIndex -lt 0 -or $rebindInitIndex -le $transportInitIndex -or
    $reconcileBootIndex -le $rebindInitIndex) {
    $failures.Add(
        'Boot does not initialize transport/service then reconcile before commands')
}
if ($handleTransportBody -notmatch (
        '(?s)wallpaper_ble_transport_event_is_current.*?' +
        'handle_rebind_transport_event')) {
    $failures.Add(
        'Transport events do not pass the exact Task 5 currentness gate')
}
if ($handleTransportBody -notmatch (
        '(?s)WALLPAPER_BLE_EVENT_CONTROL_FRAME.*?' +
        'WALLPAPER_BLE_EVENT_DATA_FRAME.*?' +
        'wallpaper_ble_transport_event_is_authorized.*?' +
        'WALLPAPER_BLE_EVENT_SECURED.*?' +
        'wallpaper_ble_transport_candidate_is_current.*?' +
        'WALLPAPER_BLE_EVENT_AUTHENTICATION_FAILED')) {
    $failures.Add(
        'Worker can consume queued legacy/SECURED events after exact auth loss')
}
$handleRebindTransportBody = Get-CFunctionBody -Text $worker -Name (
    'handle_rebind_transport_event')
if (-not $handleRebindTransportBody.Contains(
        'wallpaper_io_rebind_worker_handle_event')) {
    $failures.Add(
        'Current transport events do not reach the tested rebind worker seam')
}
if ($handleTransportBody -match (
        'event->type\s*!=\s*WALLPAPER_BLE_EVENT_DISCONNECTED.*?' +
        'wallpaper_ble_transport_event_is_current')) {
    $failures.Add(
        'Worker still bypasses exact currentness for DISCONNECTED')
}
if ($workerTaskBody -notmatch (
        '(?s)wallpaper_io_rebind_worker_poll.*?' +
        'poll_transfer_cleanup')) {
    $failures.Add('Worker iteration does not poll rebind before transfer state')
}
if ($handleWorkerCommandBody -notmatch (
        '(?s)TASK_WALLPAPER_WORKER_RADIO_STOP.*?' +
        'wallpaper_io_rebind_worker_radio_stop')) {
    $failures.Add('RADIO_STOP bypasses transactional rebind teardown')
}
if ($worker -notmatch (
        '(?s)rebind_worker_random32\s*\([^)]*\)\s*\{.*?esp_random\s*\(')) {
    $failures.Add('Accepted rebind passkeys are not sourced from hardware RNG')
}

$holdRecoveryBody = Get-CFunctionBody -Text $transport -Name (
    'hold_disconnect_recovery')
$gapCallbackBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_gap_event_callback')
$takePendingBody = Get-CFunctionBody -Text $transport -Name (
    'take_pending_disconnect_event')
$completeEnqueueBody = Get-CFunctionBody -Text $transport -Name (
    'complete_pending_disconnect_event_enqueue')
$consumeQueuedBody = Get-CFunctionBody -Text $transport -Name (
    'consume_queued_disconnect_event')
$takeEventBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_take_event')
$ackRecoveryBody = Get-CFunctionBody -Text $transport -Name (
    'acknowledge_disconnect_recovery')
$releaseRecoveryBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_disconnect_recovery_released')
$startAdvertisingBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_start_advertising')
$stopAdvertisingBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_stop_advertising')
$transportDeinitBody = Get-CFunctionBody -Text $transport -Name (
    'wallpaper_ble_transport_deinit')
$corePollBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_rebind_worker_poll')
$coreEventBody = Get-CFunctionBody -Text $worker -Name (
    'wallpaper_io_rebind_worker_handle_event')

if ($coreEventBody -notmatch (
        '(?s)WALLPAPER_IO_REBIND_EVENT_CONNECTED.*?' +
        'exact_duplicate.*?teardown_requested.*?' +
        'if\s*\(\s*exact_duplicate\s*\)\s*\{\s*return\s*;')) {
    $failures.Add(
        'Exact duplicate CONNECTED events can reauthorize an auth-lost link')
}
if (-not $transport.Contains('authorization_generation') -or
    $transport -notmatch (
        '(?s)latch_authentication_failure.*?' +
        'atomic_fetch_add_explicit.*?authorization_generation') -or
    $takeEventBody -notmatch (
        '(?s)xQueueReceive.*?' +
        'authentication_failure_blocks_event.*?' +
        'take_authentication_failure_latch')) {
    $failures.Add(
        'Terminal-first auth loss lacks a persistent dequeue-generation fence')
}

if ($holdRecoveryBody -notmatch (
        '(?s)disconnect_recovery_hold.*?' +
        'wallpaper_ble_disconnect_delivery_begin.*?' +
        'pending_disconnect_event\s*=\s*\*event')) {
    $failures.Add(
        'Disconnect hold does not establish the fixed undelivered exact slot')
}
if ($gapCallbackBody -notmatch (
        '(?s)BLE_GAP_EVENT_DISCONNECT.*?complete_stamped_disconnect') -or
    $disconnectCompletionBody -notmatch (
        '(?s)hold_disconnect_recovery.*?' +
        'xQueueSend\s*\([^;]+?\)\s*==\s*pdTRUE.*?' +
        'complete_pending_disconnect_event_enqueue.*?' +
        'record_callback_overflow')) {
    $failures.Add(
        'Disconnect callback does not preserve queue-full recovery delivery')
}
foreach ($token in @(
    'WALLPAPER_BLE_EVENT_DISCONNECTED',
    'expected_session_epoch',
    'generation',
    'disconnect_recovery_candidate',
    'last_acknowledged_disconnect',
    'wallpaper_ble_disconnect_delivery_take_pending',
    '*event = transport->pending_disconnect_event')) {
    if (-not $takePendingBody.Contains($token)) {
        $failures.Add("Synthesized exact disconnect guard missing: $token")
    }
}
if (-not $completeEnqueueBody.Contains(
        'wallpaper_ble_disconnect_delivery_producer_complete') -or
    -not $consumeQueuedBody.Contains(
        'wallpaper_ble_disconnect_delivery_consume_queued') -or
    $takeEventBody -notmatch (
        '(?s)xQueueReceive.*?WALLPAPER_BLE_EVENT_DISCONNECTED.*?' +
        'consume_queued_disconnect_event.*?continue.*?return\s+true')) {
    $failures.Add(
        'Queued disconnect does not arbitrate late producer exactly once')
}
$queueDrainIndex = $takeEventBody.IndexOf('xQueueReceive')
$pendingTakeIndex = $takeEventBody.IndexOf(
    'take_pending_disconnect_event')
$busyOverflowIndex = $takeEventBody.IndexOf(
    'wallpaper_ble_fence_take_overflow')
if ($queueDrainIndex -lt 0 -or $pendingTakeIndex -le $queueDrainIndex -or
    $busyOverflowIndex -le $pendingTakeIndex) {
    $failures.Add(
        'Event take order is not FIFO queue -> exact disconnect -> BUSY')
}
if (-not $ackRecoveryBody.Contains(
        'clear_pending_disconnect_event_locked')) {
    $failures.Add('Exact disconnect ack does not clear the delivery slot')
}
foreach ($entry in @(
    @{ Name = 'generation rollover'; Body = $startAdvertisingBody },
    @{ Name = 'transport stop'; Body = $stopAdvertisingBody })) {
    if (-not $entry.Body.Contains('clear_pending_disconnect_event')) {
        $failures.Add(
            "$($entry.Name) does not clear the exact disconnect slot")
    }
}
foreach ($token in @(
    'last_acknowledged_disconnect_valid',
    'rebind_candidates_equal',
    '!wallpaper_ble_disconnect_recovery_is_held',
    '!wallpaper_ble_transport_readiness_recovery_is_held',
    'wallpaper_ble_notify_guard_acquire',
    'wallpaper_ble_notify_guard_release')) {
    if (-not $releaseRecoveryBody.Contains($token)) {
        $failures.Add("Exact recovery release proof missing: $token")
    }
}
if ($releaseRecoveryBody.Contains(
        'disconnect_recovery_session_is_current') -or
    -not $releaseRecoveryBody.Contains('active_session_epoch') -or
    -not $releaseRecoveryBody.Contains('transport_generation')) {
    $failures.Add(
        'Released query still depends on advertising readiness status')
}
$releaseQueryIndex = $corePollBody.IndexOf(
    'disconnect_recovery_released')
$finishAfterReleaseIndex = $corePollBody.IndexOf(
    'wallpaper_io_rebind_finish_transport_stop')
$clearRecoveryIndex = if ($finishAfterReleaseIndex -ge 0) {
    $corePollBody.LastIndexOf(
        'worker->recovery_blocked = false',
        $finishAfterReleaseIndex)
} else {
    -1
}
$invalidateStagingBody = Get-CFunctionBody -Text $transferService -Name (
    'invalidate_staging')
$authorizeTransferBody = Get-CFunctionBody -Text $transferService -Name (
    'authorize_request')
$publishGrantBody = Get-CFunctionBody -Text $transferService -Name (
    'wallpaper_transfer_service_status_published')
$pollTransferBody = Get-CFunctionBody -Text $transferService -Name (
    'wallpaper_transfer_service_poll')
if ($invalidateStagingBody -notmatch (
        '(?s)!service->cleanup_pending.*?' +
        'cleanup_pending\s*=\s*true.*?' +
        'grant_pending\s*=\s*false.*?' +
        'pending_grant_token\s*=\s*0U.*?' +
        'pending_cleanup_status\s*=\s*\*terminal_status') -or
    $authorizeTransferBody -notmatch (
        '(?s)authorize_active.*?cleanup_pending.*?WALLPAPER_ERROR_BUSY') -or
    -not $publishGrantBody.Contains('service->cleanup_pending') -or
    $pollTransferBody -notmatch (
        '(?s)if\s*\(\s*service->cleanup_pending\s*\).*?' +
        'storage\.abort.*?clear_transaction.*?return\s+terminal')) {
    $failures.Add(
        'Physical staging cleanup failure can revive a terminal transfer')
}
if ($releaseQueryIndex -lt 0 -or
    $clearRecoveryIndex -le $releaseQueryIndex -or
    $finishAfterReleaseIndex -le $clearRecoveryIndex) {
    $failures.Add(
        'Worker does not retain teardown until exact recovery release')
}
if ($corePollBody -notmatch (
        '(?s)busy_terminal_marker\.valid\s*\|\|.*?' +
        '!worker->service->session.active.*?return')) {
    $failures.Add('BUSY terminal state can still re-enter service polling')
}
$identityAcceptedIndex = $coreEventBody.IndexOf(
    'const bool identity_accepted')
$identityExactIndex = $coreEventBody.IndexOf(
    'wallpaper_io_rebind_candidate_equal', $identityAcceptedIndex)
$identityMirrorIndex = $coreEventBody.IndexOf(
    'if (identity_accepted && worker->connected', $identityExactIndex)
if ($identityAcceptedIndex -lt 0 -or
    $identityExactIndex -le $identityAcceptedIndex -or
    $identityMirrorIndex -le $identityExactIndex) {
    $failures.Add(
        'Resolved identity is mirrored without explicit exact acceptance')
}
if ([regex]::Matches(
        $workerTaskBody,
        'wallpaper_io_rebind_worker_poll\s*\(').Count -lt 2) {
    $failures.Add(
        'Worker does not poll recovery during both shutdown and radio stop')
}

if ($failures.Count -gt 0) {
    throw "Task 6 review regressions ($($failures.Count)):`n$($failures -join "`n")"
}

$command=Get-Content -Raw "$projectRoot/components/app_bridge/include/eebadge/events/ui_command.h"
$state=Get-Content -Raw "$projectRoot/components/app_bridge/include/eebadge/events/ui_state.h"
if($command -notmatch '#define\s+APP_UI_COMMAND_VERSION\s+8U' -or
   $state -notmatch '#define\s+APP_UI_MSG_VERSION\s+12U'){throw 'final ABI version mismatch'}
$commandMappings = @(
 @('APP_UI_CMD_WALLPAPER_CORRUPT','24'),
 @('APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN','28'),
 @('APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END','29'),
 @('APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT','30'),
 @('APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS','31'),
 @('APP_UI_CMD_WALLPAPER_REBIND_CANCEL','32'),
 @('APP_UI_CMD_COUNT','33')
)
function Get-WallpaperCommandAbiMismatches {
 param([Parameter(Mandatory=$true)][string]$Text)
 $mismatches = [Collections.Generic.List[string]]::new()
 foreach($pair in $commandMappings){
  if($Text -notmatch ('\b'+$pair[0]+'\s*=\s*'+$pair[1]+'\b')){
   $mismatches.Add($pair[0])
  }
 }
 return @($mismatches)
}
$commandMismatches = @(Get-WallpaperCommandAbiMismatches -Text $command)
if($commandMismatches.Count -ne 0){
 throw "wallpaper command ABI mismatch $($commandMismatches -join ', ')"
}
foreach($pair in $commandMappings){
 $mutation = $command -replace ([regex]::Escape($pair[0])),
  ($pair[0] + '_REMOVED')
 if(@(Get-WallpaperCommandAbiMismatches -Text $mutation).Count -eq 0){
  throw "wallpaper command existence mutation escaped: $($pair[0])"
 }
}
$valueMutation = $command -replace (
 'APP_UI_CMD_WALLPAPER_CORRUPT\s*=\s*24',
 'APP_UI_CMD_WALLPAPER_CORRUPT = 23')
if(@(Get-WallpaperCommandAbiMismatches -Text $valueMutation).Count -eq 0){
 throw 'wallpaper command numeric mutation escaped'
}
foreach($token in @('transition_target_item_id','transition_active')){
 if($state.Contains($token)){throw "BLE review retained $token"}
}

Write-Output (
    'EEBADGE_WALLPAPER_BLE_REVIEW_OK generations=session+transport ' +
    'ownership=cas-staging-stopped-lifecycle reset=closed-serialized status=32-byte-idle ' +
    'rebind=request-driven bond-store=host-locked-max2 rollback=unregistered')
