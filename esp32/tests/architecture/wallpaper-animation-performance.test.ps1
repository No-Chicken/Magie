Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$esp32Root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$playerPath = Join-Path $esp32Root (
    'components/wallpaper_animation/wallpaper_animation_player.c')
$corePath = Join-Path $esp32Root (
    'components/wallpaper_animation/wallpaper_animation_player_core.c')
$coreHeaderPath = Join-Path $esp32Root (
    'components/wallpaper_animation/wallpaper_animation_player_core.h')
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
    $playerPath, $corePath, $coreHeaderPath, $decoderPath, $headerPath,
    $storagePath, $protocolPath, $partitionPath, $sdkconfigPath)) {
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
        throw "Animation performance source is missing: $path"
    }
}
$player = Get-Content -Raw -LiteralPath $playerPath
$core = Get-Content -Raw -LiteralPath $corePath
$coreHeader = Get-Content -Raw -LiteralPath $coreHeaderPath
$decoder = Get-Content -Raw -LiteralPath $decoderPath
$header = Get-Content -Raw -LiteralPath $headerPath
$storage = Get-Content -Raw -LiteralPath $storagePath
$protocol = Get-Content -Raw -LiteralPath $protocolPath
$partition = Get-Content -Raw -LiteralPath $partitionPath
$sdkconfigLines = Get-Content -LiteralPath $sdkconfigPath

if (($player + $core) -match '\blv_[a-zA-Z0-9_]+\s*\(' -or
    $player -match '(?i)bsp_(?:display|wallpaper)') {
    throw 'Raw animation player must stay above LVGL and BSP-private display paths'
}
foreach ($token in @(
    'WALLPAPER_ANIMATION_PLAYER_SLOT_COUNT 3U',
    'WALLPAPER_FRAME_ALIGNMENT 16U',
    'heap_caps_aligned_alloc(',
    'WALLPAPER_ANIMATION_FRAME_BYTES',
    'wallpaper_animation_read_frame(',
    'player->pixels[slot]',
    'eebadge_directory_blob_reader_open(',
    'eebadge_directory_blob_reader_read(',
    'eebadge_directory_blob_reader_close(')) {
    if (-not ($player + $coreHeader).Contains($token)) {
        throw "Three-slot direct raw read contract is missing: $token"
    }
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
    'WALLPAPER_ANIMATION_PLAYER_SLOT_FREE')) {
    if (-not ($core + $coreHeader).Contains($token)) {
        throw "Deadline recovery contract is missing: $token"
    }
}
foreach ($forbidden in @(
    'PackBits', 'decode_rle', 'tile_scratch', 'changed_tile',
    'dense_threshold', 'decode_prefetched', 'record_buffer',
    'package_cache')) {
    if (($player + $core + $decoder + $header) -match
            [regex]::Escape($forbidden)) {
        throw "Raw player retained compression/cache residue: $forbidden"
    }
}
foreach ($contract in @(
    'WALLPAPER_ANIMATION_FORMAT_VERSION 2U',
    'WALLPAPER_ANIMATION_FRAME_BYTES UINT32_C(434312)',
    'WALLPAPER_ANIMATION_MAX_PACKAGE_BYTES UINT32_C(5242880)',
    'WALLPAPER_ANIMATION_MIN_FRAMES 2U',
    'WALLPAPER_ANIMATION_MAX_FRAMES 12U',
    'WALLPAPER_ANIMATION_MIN_FRAME_TICKS 100U',
    'WALLPAPER_ANIMATION_MAX_DURATION_TICKS UINT32_C(12000)')) {
    if (-not $header.Contains($contract)) {
        throw "Raw EEPA v2 format limit is missing: $contract"
    }
}
foreach ($contract in @(
    'WALLPAPER_ANIMATION_MAX_BYTES UINT32_C(5242880)',
    'WALLPAPER_ANIMATION_MAX_FRAMES 12U',
    'WALLPAPER_ANIMATION_MAX_DURATION_TICKS UINT32_C(12000)',
    'WALLPAPER_ANIMATION_PACKAGE_VERSION 2U')) {
    if (-not $protocol.Contains($contract)) {
        throw "BLE capability limit diverged from EEPA v2: $contract"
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
    'reader=persistent-ro raw_read=direct frame_bytes=434312 ' +
    'frames=2-12 storage_usable=6353217 slots=3 deadline=reanchor')
