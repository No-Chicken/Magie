Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$esp32Root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$workerPath = Join-Path $esp32Root (
    'components/bsp_eebadge/bsp_wallpaper_animation.c')
$corePath = Join-Path $esp32Root (
    'components/bsp_eebadge/bsp_wallpaper_animation_core.c')
$coreHeaderPath = Join-Path $esp32Root (
    'components/bsp_eebadge/bsp_wallpaper_animation_core.h')
$decoderPath = Join-Path $esp32Root (
    'components/wallpaper_animation/wallpaper_animation.c')
$headerPath = Join-Path $esp32Root (
    'components/wallpaper_animation/include/eebadge/wallpaper_animation.h')
$storagePath = Join-Path $esp32Root (
    'components/eebadge_storage/storage_spiffs.c')
$protocolPath = Join-Path $esp32Root (
    'components/app/services/wallpaper/wallpaper_protocol.h')
$partitionPath = Join-Path $esp32Root 'partitions/partitions_16mb.csv'
$sdkconfigPath = Join-Path $esp32Root 'sdkconfig.defaults'
foreach ($path in @(
    $workerPath, $corePath, $coreHeaderPath, $decoderPath, $headerPath,
    $storagePath, $protocolPath, $partitionPath, $sdkconfigPath)) {
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
        throw "Animation performance source is missing: $path"
    }
}
$worker = Get-Content -Raw -LiteralPath $workerPath
$core = Get-Content -Raw -LiteralPath $corePath
$coreHeader = Get-Content -Raw -LiteralPath $coreHeaderPath
$decoder = Get-Content -Raw -LiteralPath $decoderPath
$header = Get-Content -Raw -LiteralPath $headerPath
$storage = Get-Content -Raw -LiteralPath $storagePath
$protocol = Get-Content -Raw -LiteralPath $protocolPath
$partition = Get-Content -Raw -LiteralPath $partitionPath
$sdkconfig = Get-Content -Raw -LiteralPath $sdkconfigPath
$sdkconfigLines = Get-Content -LiteralPath $sdkconfigPath

if ($worker -match '\blv_[a-zA-Z0-9_]+\s*\(') {
    throw 'Animation decode worker must not call LVGL'
}
foreach ($token in @(
    'BSP_WALLPAPER_SOURCE_CACHE_BYTES (64U * 1024U)',
    'BSP_WALLPAPER_RECORD_BUFFER_COUNT 2U',
    'BSP_WALLPAPER_PACKAGE_CACHE_RESERVE_BYTES (256U * 1024U)',
    'package_cache_is_safe(',
    'remaining_required <= free_bytes - package_bytes',
    'maximum_span == 0U',
    'prefetch_worker_task(',
    'find_ready_record(',
    'eebadge_directory_blob_reader_read(',
    'wallpaper_animation_decode_prefetched_frame(',
    'cache_fill_us=',
    'cache_hit=%u',
    'dense_prefetched_fullframe',
    'BSP_WALLPAPER_ANIMATION_SLOT_COUNT 3U'
)) {
    if (-not ($worker + $coreHeader + $header).Contains($token)) {
        throw "Dense sequential playback contract is missing: $token"
    }
}
if ($worker.Contains('maximum_span <= BSP_WALLPAPER_SOURCE_CACHE_BYTES') -or
    $worker.Contains('all_frames_are_dense(')) {
    throw 'Dense prefetch must not depend on sample record size or all-dense packages'
}
if ($worker -notmatch
    'async_prefetch_enabled\s*=\s*\r?\n\s*player->records\[0\]\.bytes != NULL &&\s*\r?\n\s*player->records\[1\]\.bytes != NULL;') {
    throw 'Two successful record allocations must enable generic async prefetch'
}
foreach ($token in @(
    'fopen(path, "rb")',
    'reader->next_offset != offset',
    'eebadge_directory_blob_reader_close(')) {
    if (-not $storage.Contains($token)) {
        throw "Read-only persistent blob reader contract is missing: $token"
    }
}
foreach ($token in @(
    'last_dropped_ready_frames',
    'total_dropped_ready_frames',
    'core->deadline_us = now_us + elapsed',
    'core->slots[index].state = BSP_WALLPAPER_ANIMATION_SLOT_FREE'
)) {
    if (-not $core.Contains($token)) {
        throw "Deadline recovery contract is missing: $token"
    }
}
foreach ($token in @(
    'WALLPAPER_ANIMATION_DENSE_TILE_THRESHOLD 450U',
    'decode_prefetched_tile(',
    'crc32_iso_hdlc(output, WALLPAPER_ANIMATION_FRAME_BYTES)'
)) {
    if (-not ($decoder + $header).Contains($token)) {
        throw "Prefetched decoder safety contract is missing: $token"
    }
}

foreach ($forbidden in @(
    'wp_00000009',
    'frame_count == 11',
    'duration_ticks == 240')) {
    if (($worker + $core + $decoder + $header).Contains($forbidden)) {
        throw "Sample-specific animation playback constant is forbidden: $forbidden"
    }
}
foreach ($contract in @(
    'WALLPAPER_ANIMATION_MAX_PACKAGE_BYTES UINT32_C(5242880)',
    'WALLPAPER_ANIMATION_MAX_FRAMES 120U',
    'WALLPAPER_ANIMATION_DENSE_TILE_THRESHOLD 450U')) {
    if (-not $header.Contains($contract)) {
        throw "Animation format limit is missing: $contract"
    }
}
foreach ($contract in @(
    'WALLPAPER_ANIMATION_MAX_BYTES UINT32_C(5242880)',
    'WALLPAPER_ANIMATION_MAX_FRAMES 120U',
    'WALLPAPER_ANIMATION_MAX_DURATION_TICKS UINT32_C(12000)')) {
    if (-not $protocol.Contains($contract)) {
        throw "BLE capability limit diverged from EEPA: $contract"
    }
}
if ($partition -notmatch '(?m)^storage,\s+data,\s+spiffs,\s*,\s+7M,') {
    throw 'eebadge_v1 storage partition must remain exactly 7 MiB'
}
if (-not ($sdkconfigLines -contains 'CONFIG_SPIFFS_PAGE_SIZE=512')) {
    throw 'SPIFFS page size must remain 512 bytes for audited usable capacity'
}

$partitionBytes = 7 * 1024 * 1024
$blockBytes = 4096
$pageBytes = 512
$pageHeaderBytes = 5
$blocks = [int]($partitionBytes / $blockBytes)
$usablePages = ($blocks - 2) * (($blockBytes / $pageBytes) - 1) + 1
$usableBytes = $usablePages * ($pageBytes - $pageHeaderBytes)
if ($usableBytes -ne 6353217) {
    throw "SPIFFS usable capacity audit changed: $usableBytes"
}

Write-Output (
    'WALLPAPER_ANIMATION_PERFORMANCE_ARCH_OK ' +
    'cache=package-gated record_buffers=2 reader=persistent-ro ' +
    'dense_threshold=450 frames=2-120 storage_usable=6353217 ' +
    'slots=3 deadline=reanchor')
