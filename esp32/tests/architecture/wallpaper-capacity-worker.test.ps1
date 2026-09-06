Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$workerPath = Join-Path $projectRoot (
    'components/app/services/wallpaper/wallpaper_io_worker.c')
$source = Get-Content -Raw -LiteralPath $workerPath
$repositoryPath = Join-Path $projectRoot (
    'components/app/providers/storage/wallpaper/wallpaper_repository.c')
$repositorySource = Get-Content -Raw -LiteralPath $repositoryPath
$taskPath = Join-Path $projectRoot 'components/app/tasks/task_wallpaper.c'
$taskSource = Get-Content -Raw -LiteralPath $taskPath
$appCMakePath = Join-Path $projectRoot 'components/app/CMakeLists.txt'
$appCMake = Get-Content -Raw -LiteralPath $appCMakePath
$hostCMakePath = Join-Path $projectRoot 'tests/host/CMakeLists.txt'
$hostCMake = Get-Content -Raw -LiteralPath $hostCMakePath
$normalizerPath = Join-Path $projectRoot (
    'components/app/services/wallpaper/wallpaper_projection_normalizer.c')
$normalizerHeaderPath = Join-Path $projectRoot (
    'components/app/services/wallpaper/wallpaper_projection_normalizer.h')
$normalizer = Get-Content -Raw -LiteralPath $normalizerPath
$normalizerHeader = Get-Content -Raw -LiteralPath $normalizerHeaderPath

function Assert-Contains {
    param([string]$Needle)
    if (-not $source.Contains($Needle)) {
        throw "Missing dynamic-capacity worker contract: $Needle"
    }
}

if ($source.Contains('#include "esp_spiffs.h"') -or
    $source.Contains('esp_spiffs_info(')) {
    throw 'Wallpaper worker must obtain geometry through the generic blob port'
}

Assert-Contains 'wallpaper_repository_reserve('
Assert-Contains 'task_wallpaper_selected_item_id(worker->business)'
Assert-Contains 'wallpaper_repository_release_reservation('
Assert-Contains '#include "wallpaper_io_worker_projection.h"'
Assert-Contains 'static bool projection_slot_at('
Assert-Contains '.slot_at = projection_slot_at'
Assert-Contains 'wallpaper_io_worker_projection_build_result('
Assert-Contains 'eebadge_blob_last_error(adapter->blobs)'
Assert-Contains '.repository_count = storage_repository_count'
Assert-Contains 'wallpaper_protocol_encode_storage_info('
Assert-Contains 'wallpaper_ble_transport_publish_storage_info('
Assert-Contains 'refresh_storage_info(worker)'
Assert-Contains 'wallpaper_io_conservative_upload_capacity('
Assert-Contains 'WALLPAPER_IO_STORAGE_SCOPE_UPLOAD'
Assert-Contains '#include "wallpaper_io_auth_loss.h"'
Assert-Contains 'WALLPAPER_BLE_EVENT_AUTHENTICATION_FAILED'
Assert-Contains 'wallpaper_io_auth_loss_apply('
Assert-Contains 'wallpaper_ble_transport_revoke_authorized_event('

if ($source -notmatch (
        '(?s)static\s+bool\s+wallpaper_io_storage_begin_adapter\s*\(.*?' +
        'const\s+uint8_t\s+sha256\s*\[\s*WALLPAPER_SHA256_BYTES\s*\].*?' +
        'wallpaper_repository_reserve\s*\(.*?' +
        'total_length\s*,\s*sha256\s*,\s*selected_item_id') -or
    $source -notmatch (
        '(?s)static\s+bool\s+storage_begin\s*\(.*?' +
        'wallpaper_io_storage_begin_adapter\s*\(.*?' +
        'total_length\s*,\s*sha256\s*,\s*' +
        'task_wallpaper_selected_item_id\s*\(\s*worker->business\s*\)')) {
    throw 'Wallpaper BEGIN digest does not reach repository reservation'
}
if ($repositorySource -notmatch (
        '(?s)wallpaper_repository_reserve\s*\(.*?' +
        'clear_reservation\s*\(\s*repository\s*\).*?' +
        'item_id_exhausted.*?manifest\.generation\s*==\s*UINT64_MAX.*?' +
        'WALLPAPER_REPOSITORY_RESERVE_FULL.*?' +
        'admission_has_item_slot_or_victims\s*\(.*?' +
        'WALLPAPER_REPOSITORY_RESERVE_FULL.*?' +
        'cleanup_namespace') -or
    $repositorySource -notmatch (
        '(?s)wallpaper_repository_reserve\s*\(.*?' +
        'listed_blob_size\s*\(.*?actual_bytes.*?' +
        'reclaimed\s*\+=\s*actual_bytes.*?' +
        'reclaimed\s*<.*?WALLPAPER_REPOSITORY_RESERVE_FULL.*?' +
        'publish_manifest') -or
    $repositorySource -notmatch (
        '(?s)commit_verified_staging\s*\(.*?' +
        'while\s*\(\s*proposed\.item_count\s*>=\s*capacity\s*\).*?' +
        'WALLPAPER_REPOSITORY_COMMIT_FAILED_STAGING_PRESERVED.*?' +
        'eebadge_blob_adopt.*?publish_manifest.*?' +
        'rollback_adopted_staging')) {
    throw 'Wallpaper admission, actual reclaim, or pre-adopt rollback safety regressed'
}
if ($repositorySource -notmatch (
        '(?s)commit_duplicate_staging\s*\(.*?' +
        'availability_changed\s*=\s*!custom->available.*?' +
        'custom->available\s*=\s*true.*?' +
        'advance_catalog_revision') -or
    $repositorySource -notmatch (
        '(?s)normalization_generation_exhausted\s*=.*?' +
        'manifest\.generation\s*==\s*UINT64_MAX.*?' +
        'normalization_fail_closed.*?' +
        'repository->manifest\s*=\s*durable_manifest.*?' +
        'build_entries\s*\(\s*repository\s*,\s*&initial\s*\)')) {
    throw 'Wallpaper duplicate recovery or max-generation fail-closed open regressed'
}

foreach ($shape in @(
    'wallpaper_projection_catalog_view_t',
    'wallpaper_projection_slot_at_fn',
    'bool wallpaper_projection_normalize('
)) {
    if (-not ($normalizerHeader + $normalizer).Contains($shape)) {
        throw "Missing shared projection normalizer contract: $shape"
    }
}
if ($source -match '\bfind_catalog_item\s*\(' -or
    $source -match '\.payload\.catalog\s*=' -or
    $normalizer -notmatch
        'TASK_WALLPAPER_NORMALIZATION_REPLACED_AT_FORMER_INDEX' -or
    $normalizer -notmatch
        'TASK_WALLPAPER_NORMALIZATION_REPLACED_AT_LAST_INDEX' -or
    $normalizer -notmatch 'TASK_WALLPAPER_NORMALIZATION_EMPTY') {
    throw 'Worker retained fallback selection or bypassed shared normalization'
}
if (-not $appCMake.Contains(
        'services/wallpaper/wallpaper_io_worker_projection.c') -or
    -not $hostCMake.Contains(
        'wallpaper_io_worker_projection_test_run') -or
    -not $hostCMake.Contains(
        'services/wallpaper/wallpaper_io_worker_projection.c')) {
    throw 'Production LOAD projection source must compile in IDF and host targets'
}
if ($source -match '\btask_wallpaper_worker_command_is_current\s*\(') {
    throw 'Worker must not read non-atomic Task projection state'
}
if ($source -match 'prepare_storage_before_advertising\s*\(' -or
    $source -match 'EEBADGE_SPIFFS_GC_BEGIN') {
    throw 'Wallpaper RADIO_START must not synchronously reclaim SPIFFS'
}
$takeCommand = [regex]::Match(
    $taskSource,
    '(?s)bool\s+task_wallpaper_take_worker_command\s*\(.*?^}',
    [Text.RegularExpressions.RegexOptions]::Multiline)
if (-not $takeCommand.Success -or
    $takeCommand.Value -match
        '\btask_wallpaper_worker_command_is_current\s*\(') {
    throw 'Worker dequeue must return immutable commands without Task-state filtering'
}
if ($taskSource -notmatch (
        '(?s)static\s+bool\s+apply_normalized_projection\s*\(.*?' +
        'projection_generation.*?worker_request_sequence')) {
    throw 'Normalized worker-result admission must remain Task-owned'
}

$authHandler = [regex]::Match(
    $source,
    '(?s)static void handle_authentication_failed\(.*?^}',
    [Text.RegularExpressions.RegexOptions]::Multiline)
if (-not $authHandler.Success) {
    throw 'Missing typed authentication-failure worker handler'
}
$apply = $authHandler.Value.IndexOf('wallpaper_io_auth_loss_apply(')
$revoke = $authHandler.Value.IndexOf(
    'wallpaper_ble_transport_revoke_authorized_event(')
if ($apply -lt 0 -or $revoke -lt 0 -or $apply -gt $revoke) {
    throw 'Worker must abort scoped staging before clearing authorization'
}

Write-Output 'WALLPAPER_CAPACITY_WORKER_ARCH_OK generic_geometry=1 reservation=1 storage_info=1 auth_loss=identity-scoped projection=production-host-compiled concurrency=task-admission'
