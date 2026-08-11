Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$workerPath = Join-Path $projectRoot (
    'components/app/services/wallpaper/wallpaper_io_worker.c')
$source = Get-Content -Raw -LiteralPath $workerPath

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
Assert-Contains 'eebadge_blob_last_error(&worker->blobs)'
Assert-Contains '.repository_count = storage_repository_count'
Assert-Contains 'wallpaper_protocol_encode_storage_info('
Assert-Contains 'wallpaper_ble_transport_publish_storage_info('
Assert-Contains 'refresh_storage_info(worker)'

Write-Output 'WALLPAPER_CAPACITY_WORKER_ARCH_OK generic_geometry=1 reservation=1 storage_info=1'
