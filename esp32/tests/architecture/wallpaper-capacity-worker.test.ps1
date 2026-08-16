Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$workerPath = Join-Path $projectRoot (
    'components/app/services/wallpaper/wallpaper_io_worker.c')
$source = Get-Content -Raw -LiteralPath $workerPath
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
Assert-Contains '#include "wallpaper_projection_normalizer.h"'
Assert-Contains 'static bool projection_slot_at('
Assert-Contains '.slot_at = projection_slot_at'
Assert-Contains 'wallpaper_projection_normalize('
Assert-Contains 'eebadge_blob_last_error(&worker->blobs)'
Assert-Contains '.repository_count = storage_repository_count'
Assert-Contains 'wallpaper_protocol_encode_storage_info('
Assert-Contains 'wallpaper_ble_transport_publish_storage_info('
Assert-Contains 'refresh_storage_info(worker)'
Assert-Contains '#include "wallpaper_io_auth_loss.h"'
Assert-Contains 'WALLPAPER_BLE_EVENT_AUTHENTICATION_FAILED'
Assert-Contains 'wallpaper_io_auth_loss_apply('
Assert-Contains 'wallpaper_ble_transport_revoke_authorized_event('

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

Write-Output 'WALLPAPER_CAPACITY_WORKER_ARCH_OK generic_geometry=1 reservation=1 storage_info=1 auth_loss=identity-scoped projection=normalized'
