Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$componentRoot = Join-Path $projectRoot 'components'
$bspRoot = Join-Path $componentRoot 'bsp_eebadge'
$implementationPath = Join-Path $bspRoot 'bsp_eebadge.c'
$boardPath = Join-Path $bspRoot 'boards/eebadge_s3/board.h'
$targetDefaultsPath = Join-Path $projectRoot 'sdkconfig.defaults.esp32s3'
$implementation = Get-Content -Raw -LiteralPath $implementationPath
$board = Get-Content -Raw -LiteralPath $boardPath
$targetDefaults = Get-Content -Raw -LiteralPath $targetDefaultsPath

$touchDepth = 0
$guardStack = [Collections.Generic.List[bool]]::new()
$lineNumber = 0
foreach ($line in Get-Content -LiteralPath $implementationPath) {
    $lineNumber++
    if ($line -match '^\s*#if(?:def|ndef)?\b') {
        $isTouchGuard =
            $touchDepth -gt 0 -or
            $line -match 'CONFIG_EEBADGE_HAS_TOUCH'
        $guardStack.Add($isTouchGuard)
        if ($isTouchGuard) {
            $touchDepth++
        }
        continue
    }
    if ($line -match '^\s*#endif\b') {
        if ($guardStack.Count -eq 0) {
            throw "Unmatched #endif at line $lineNumber"
        }
        $index = $guardStack.Count - 1
        if ($guardStack[$index]) {
            $touchDepth--
        }
        $guardStack.RemoveAt($index)
        continue
    }
    if ($line -match
        '^\s*(?:esp_err_t|int)\s+bsp_display_(?:brightness_(?:set|get)|rotation_set)\s*\(' -and
        $touchDepth -ne 0) {
        throw "Display API is incorrectly gated by touch support at line $lineNumber"
    }
}
if ($touchDepth -ne 0 -or $guardStack.Count -ne 0) {
    throw 'Unbalanced CONFIG_EEBADGE_HAS_TOUCH guards'
}

foreach ($token in @(
    '#define BOARD_LCD_H_RES',
    '#define BOARD_LCD_V_RES',
    '#define BOARD_I2C_SDA',
    '#define BOARD_I2C_SCL',
    '#define BOARD_LCD_CS',
    '#define BOARD_LCD_PCLK',
    '#define BOARD_LCD_DATA0',
    '#define BOARD_LCD_DATA1',
    '#define BOARD_LCD_DATA2',
    '#define BOARD_LCD_DATA3',
    '#define BOARD_LCD_RST',
    '#define BOARD_LCD_TOUCH_RST',
    '#define BOARD_LCD_TOUCH_INT'
)) {
    if (-not $board.Contains($token)) {
        throw "Board profile is missing hardware fact: $token"
    }
}

$leakedPins = @(
    Get-ChildItem -LiteralPath $componentRoot -Recurse -File |
        Where-Object {
            $_.FullName -notlike '*\bsp_eebadge\boards\*' -and
            $_.Extension -in @('.c', '.h')
        } |
        Select-String -Pattern 'GPIO_NUM_[0-9]+'
)
if ($leakedPins.Count -ne 0) {
    throw "GPIO pin leaked outside a board profile: $($leakedPins[0].Path)"
}

foreach ($layer in @('app', 'ui')) {
    $leaks = @(
        Get-ChildItem -LiteralPath (Join-Path $componentRoot $layer) `
            -Recurse -File -Include '*.c', '*.h' |
            Select-String -Pattern 'CO5300|CST9217|GPIO_NUM_'
    )
    if ($leaks.Count -ne 0) {
        throw "$layer references a board controller or GPIO: $($leaks[0].Path)"
    }
}

foreach ($token in @(
    'static const co5300_lcd_init_cmd_t s_lcd_init_cmds[]',
    '{0x2A, (uint8_t[]){0x00, 0x06, 0x01, 0xD7}, 4, 0}',
    'esp_lcd_panel_set_gap(s_panel_handle, 0x06, 0)',
    'area->x1 = (area->x1 >> 1) << 1',
    'area->x2 = ((area->x2 >> 1) << 1) + 1',
    'LV_EVENT_INVALIDATE_AREA'
)) {
    if (-not $implementation.Contains($token)) {
        throw "CO5300 panel contract is missing: $token"
    }
}

foreach ($token in @(
    'CONFIG_ESPTOOLPY_FLASHSIZE_32MB=y',
    'CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="partitions/partitions_32mb.csv"'
)) {
    if (-not $targetDefaults.Contains($token)) {
        throw "ESP32-S3 target profile does not match the 32 MB device: $token"
    }
}
if ($targetDefaults.Contains('CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y')) {
    throw 'ESP32-S3 target profile still declares a 16 MB flash image header'
}

$partitionFilenameMatches = [regex]::Matches(
    $targetDefaults,
    '(?m)^\s*CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="([^"]+)"\s*$')
if ($partitionFilenameMatches.Count -ne 1) {
    throw 'ESP32-S3 target profile must select exactly one custom partition table'
}
$partitionPath = Join-Path $projectRoot $partitionFilenameMatches[0].Groups[1].Value
if (-not (Test-Path -LiteralPath $partitionPath -PathType Leaf)) {
    throw "ESP32-S3 partition table does not exist: $partitionPath"
}

$storageRows = @(
    Get-Content -LiteralPath $partitionPath |
        Where-Object { $_ -notmatch '^\s*(?:#|$)' } |
        ForEach-Object {
            $columns = @($_ -split ',', 6 | ForEach-Object { $_.Trim() })
            if ($columns.Count -ge 5 -and
                $columns[0] -ceq 'storage' -and
                $columns[1] -ceq 'data' -and
                $columns[2] -ceq 'spiffs') {
                $columns
            }
        }
)
if ($storageRows.Count -ne 6) {
    throw 'ESP32-S3 partition table must contain exactly one storage/data/spiffs row'
}
$storageSizeText = [string]$storageRows[4]
$storageSizeMatch = [regex]::Match(
    $storageSizeText,
    '^(?i)(0x[0-9a-f]+|[0-9]+)([km]?)$')
if (-not $storageSizeMatch.Success) {
    throw "Unsupported SPIFFS storage size: $storageSizeText"
}
$storageBytes = if ($storageSizeMatch.Groups[1].Value.StartsWith(
        '0x', [StringComparison]::OrdinalIgnoreCase)) {
    [Convert]::ToUInt64($storageSizeMatch.Groups[1].Value.Substring(2), 16)
} else {
    [Convert]::ToUInt64($storageSizeMatch.Groups[1].Value, 10)
}
switch ($storageSizeMatch.Groups[2].Value.ToUpperInvariant()) {
    'K' { $storageBytes *= 1KB }
    'M' { $storageBytes *= 1MB }
}

$pageSizeMatches = [regex]::Matches(
    $targetDefaults,
    '(?m)^\s*CONFIG_SPIFFS_PAGE_SIZE=([0-9]+)\s*$')
$pageSize = if ($pageSizeMatches.Count -eq 0) {
    [uint64]256
} else {
    [Convert]::ToUInt64($pageSizeMatches[0].Groups[1].Value, 10)
}
if ($pageSize -lt 256 -or $pageSize -gt 1024 -or $pageSize % 256 -ne 0) {
    throw "SPIFFS_PAGE_SIZE_INVALID page_size=$pageSize range=256..1024 multiple=256"
}
$pageCount = [uint64][Math]::Ceiling(
    [decimal]$storageBytes / [decimal]$pageSize)
$maximumPageCount = [uint64][uint16]::MaxValue
if ($pageCount -gt $maximumPageCount) {
    throw (
        "SPIFFS_PAGE_CAPACITY_INVALID storage_bytes=$storageBytes " +
        "page_size=$pageSize page_count=$pageCount max_pages=$maximumPageCount")
}
if ($pageSizeMatches.Count -ne 1) {
    throw 'ESP32-S3 target profile must explicitly set one stable CONFIG_SPIFFS_PAGE_SIZE'
}

Write-Output 'EEBADGE_BSP_CONTRACT_OK pins=profile display_api_touch_independent=1 flash_mb=32'
