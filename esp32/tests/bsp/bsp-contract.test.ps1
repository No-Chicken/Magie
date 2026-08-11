Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Assert-Contains {
    param(
        [Parameter(Mandatory)]
        [string]$Text,

        [Parameter(Mandatory)]
        [string]$Expected,

        [Parameter(Mandatory)]
        [string]$Context
    )

    if (-not $Text.Contains($Expected)) {
        throw "$Context is missing: $Expected"
    }
}

function Get-RequiredText {
    param(
        [Parameter(Mandatory)]
        [string]$Path,

        [Parameter(Mandatory)]
        [string]$Context
    )

    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        throw "$Context does not exist: $Path"
    }
    Get-Content -Raw -LiteralPath $Path
}

function Test-EEBadgeSpiffsIndexCapacity {
    param(
        [Parameter(Mandatory)]
        [uint64]$PartitionSize,

        [Parameter(Mandatory)]
        [uint64]$PageSize
    )

    $maximumIndex = [uint64][uint16]::MaxValue
    $eraseSectorSize = [uint64]4096
    $errors = [Collections.Generic.List[string]]::new()
    if ($PageSize -lt 256 -or $PageSize -gt 1024 -or $PageSize % 256 -ne 0) {
        $errors.Add(
            "SPIFFS_PAGE_SIZE_INVALID page_size=$PageSize range=256..1024 multiple=256")
    }
    $calculationPageSize = if ($PageSize -eq 0) {
        [uint64]1
    } else {
        $PageSize
    }
    $alignmentRemainder = $PartitionSize % $eraseSectorSize
    if ($alignmentRemainder -ne 0) {
        $errors.Add(
            "SPIFFS_PARTITION_ALIGNMENT_INVALID partition_bytes=$PartitionSize " +
            "alignment=$eraseSectorSize remainder=$alignmentRemainder")
    }

    $blockNeed = [uint64][Math]::Floor(
        [decimal]$PartitionSize / [decimal]$eraseSectorSize)
    $pageNeed = [uint64][Math]::Floor(
        [decimal]$PartitionSize / [decimal]$calculationPageSize)
    $objectNeed = [uint64]2 + [uint64]2 * [uint64][Math]::Floor(
        [decimal]$PartitionSize /
        ([decimal]2 * [decimal]$calculationPageSize))
    $spanNeed = if ($pageNeed -eq 0) {
        [uint64]::MaxValue
    } else {
        $pageNeed - [uint64]1
    }

    if ($blockNeed -gt $maximumIndex) {
        $errors.Add(
            "SPIFFS_INDEX_CAPACITY_INVALID index=block_ix need=$blockNeed max=$maximumIndex")
    }
    if ($pageNeed -gt $maximumIndex) {
        $errors.Add(
            "SPIFFS_INDEX_CAPACITY_INVALID index=page_ix need=$pageNeed max=$maximumIndex")
    }
    if ($objectNeed -gt $maximumIndex) {
        $errors.Add(
            "SPIFFS_INDEX_CAPACITY_INVALID index=object_id need=$objectNeed max=$maximumIndex")
    }
    if ($spanNeed -gt $maximumIndex) {
        $errors.Add(
            "SPIFFS_INDEX_CAPACITY_INVALID index=span_ix need=$spanNeed max=$maximumIndex")
    }

    [pscustomobject]@{
        Valid = $errors.Count -eq 0
        Errors = @($errors)
        BlockNeed = $blockNeed
        PageNeed = $pageNeed
        ObjectNeed = $objectNeed
        SpanNeed = $spanNeed
        MaximumIndex = $maximumIndex
    }
}

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$componentRoot = Join-Path $projectRoot 'components'
$bspRoot = Join-Path $componentRoot 'bsp_eebadge'
$implementationPath = Join-Path $bspRoot 'bsp_eebadge.c'
$boardPath = Join-Path $bspRoot 'boards/eebadge_s3/board.h'
$kconfigPath = Join-Path $bspRoot 'Kconfig'
$cmakePath = Join-Path $bspRoot 'CMakeLists.txt'
$manifestPath = Join-Path $bspRoot 'idf_component.yml'
$v1TouchManifestPath = Join-Path $componentRoot (
    'eebadge_touch_cst820/idf_component.yml')
$targetDefaultsPath = Join-Path $projectRoot 'sdkconfig.defaults.esp32s3'
$v1DefaultsPath = Join-Path $projectRoot 'sdkconfig.defaults.eebadge_v1'
$s3DefaultsPath = Join-Path $projectRoot 'sdkconfig.defaults.eebadge_s3'
$implementation = Get-Content -Raw -LiteralPath $implementationPath
$board = Get-Content -Raw -LiteralPath $boardPath
$kconfig = Get-RequiredText -Path $kconfigPath -Context 'BSP Kconfig'
$cmake = Get-RequiredText -Path $cmakePath -Context 'BSP CMake'
$manifest = Get-RequiredText -Path $manifestPath -Context 'BSP manifest'
$v1TouchManifest = Get-RequiredText `
    -Path $v1TouchManifestPath -Context 'V1 touch dependency manifest'
$targetCommonDefaults = Get-RequiredText `
    -Path $targetDefaultsPath -Context 'ESP32-S3 target defaults'
$v1Defaults = Get-RequiredText -Path $v1DefaultsPath -Context 'V1 defaults'
$s3Defaults = Get-RequiredText -Path $s3DefaultsPath -Context 'S3 defaults'

Assert-Contains $kconfig 'default EEBADGE_BOARD_EEBADGE_V1' 'BSP Kconfig'
Assert-Contains $kconfig 'select EEBADGE_TOUCH_CST820' 'BSP Kconfig'
Assert-Contains $kconfig 'select EEBADGE_TOUCH_CST9217' 'BSP Kconfig'
Assert-Contains $cmake 'eebadge_select_touch_driver(bsp_touch_req)' 'BSP CMake'
Assert-Contains $cmake '${bsp_touch_req}' 'BSP CMake'
if ($cmake.Contains('set(bsp_touch_reqs esp_lcd_touch_cst9217 esp_lcd_touch_cst816s)')) {
    throw 'BSP CMake must not inject both touch drivers during early expansion'
}
if ($manifest.Contains('espressif/esp_lcd_touch_cst816s:')) {
    throw 'Shared BSP manifest must not inject the V1-only CST816S driver'
}
Assert-Contains $v1TouchManifest `
    'espressif/esp_lcd_touch_cst816s:' 'V1 touch dependency manifest'
Assert-Contains $v1Defaults 'CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y' 'V1 defaults'
Assert-Contains $v1Defaults `
    'CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="partitions/partitions_16mb.csv"' `
    'V1 defaults'
Assert-Contains $s3Defaults 'CONFIG_ESPTOOLPY_FLASHSIZE_32MB=y' 'S3 defaults'
Assert-Contains $s3Defaults `
    'CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="partitions/partitions_32mb_v2.csv"' `
    'S3 defaults'

$targetDefaults = $targetCommonDefaults + "`n" + $s3Defaults

$generatedGraphs = @(
    @{
        Path = Join-Path $projectRoot 'build-v1/project_description.json'
        Required = 'espressif__esp_lcd_touch_cst816s'
        Forbidden = 'esp_lcd_touch_cst9217'
        Profile = 'V1'
    },
    @{
        Path = Join-Path $projectRoot 'build-s3/project_description.json'
        Required = 'esp_lcd_touch_cst9217'
        Forbidden = 'espressif__esp_lcd_touch_cst816s'
        Profile = 'S3'
    }
)
foreach ($graph in $generatedGraphs) {
    if (-not (Test-Path -LiteralPath $graph.Path -PathType Leaf)) {
        continue
    }
    $description = Get-Content -Raw -LiteralPath $graph.Path | ConvertFrom-Json
    $components = @($description.build_components)
    if ($components -cnotcontains $graph.Required) {
        throw "$($graph.Profile) build graph is missing $($graph.Required)"
    }
    if ($components -ccontains $graph.Forbidden) {
        throw "$($graph.Profile) build graph includes forbidden $($graph.Forbidden)"
    }
}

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
    '#define BOARD_LCD_TOUCH_INT',
    '#define BOARD_I2C_ADDR_TOUCH',
    '#define BOARD_I2C_DEVICES'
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
    'CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="partitions/partitions_32mb_v2.csv"'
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
if ($pageSizeMatches.Count -ne 1) {
    throw 'ESP32-S3 target profile must explicitly set one stable CONFIG_SPIFFS_PAGE_SIZE'
}

$fixtureFailures = [Collections.Generic.List[string]]::new()
$objectOverflow = Test-EEBadgeSpiffsIndexCapacity `
    -PartitionSize ([uint64]65534 * [uint64]512) -PageSize 512
if ($objectOverflow.Errors -notcontains
    'SPIFFS_INDEX_CAPACITY_INVALID index=object_id need=65536 max=65535') {
    $fixtureFailures.Add('missing:SPIFFS_OBJECT_ID_LIMIT')
}
$blockOverflow = Test-EEBadgeSpiffsIndexCapacity `
    -PartitionSize ([uint64]65536 * [uint64]4096) -PageSize 1024
if ($blockOverflow.Errors -notcontains
    'SPIFFS_INDEX_CAPACITY_INVALID index=block_ix need=65536 max=65535') {
    $fixtureFailures.Add('missing:SPIFFS_BLOCK_IX_LIMIT')
}
$spanOverflow = Test-EEBadgeSpiffsIndexCapacity `
    -PartitionSize ([uint64]65537 * [uint64]512) -PageSize 512
if ($spanOverflow.Errors -notcontains
    'SPIFFS_INDEX_CAPACITY_INVALID index=span_ix need=65536 max=65535') {
    $fixtureFailures.Add('missing:SPIFFS_SPAN_IX_LIMIT')
}
$pageOverflow = Test-EEBadgeSpiffsIndexCapacity `
    -PartitionSize ([uint64]65536 * [uint64]512) -PageSize 512
if ($pageOverflow.Errors -notcontains
    'SPIFFS_INDEX_CAPACITY_INVALID index=page_ix need=65536 max=65535') {
    $fixtureFailures.Add('missing:SPIFFS_PAGE_IX_LIMIT')
}
$badPageSize = Test-EEBadgeSpiffsIndexCapacity `
    -PartitionSize ([uint64]27 * [uint64]1MB) -PageSize 128
if ($badPageSize.Errors -notcontains
    'SPIFFS_PAGE_SIZE_INVALID page_size=128 range=256..1024 multiple=256') {
    $fixtureFailures.Add('missing:SPIFFS_PAGE_CONFIGURATION')
}
try {
    $zeroPageSize = Test-EEBadgeSpiffsIndexCapacity `
        -PartitionSize ([uint64]27 * [uint64]1MB) -PageSize 0
    if ($zeroPageSize.Errors -notcontains
        'SPIFFS_PAGE_SIZE_INVALID page_size=0 range=256..1024 multiple=256') {
        $fixtureFailures.Add('missing:SPIFFS_ZERO_PAGE_CONFIGURATION')
    }
} catch {
    $fixtureFailures.Add('missing:SPIFFS_ZERO_PAGE_CONFIGURATION')
}
$badAlignment = Test-EEBadgeSpiffsIndexCapacity `
    -PartitionSize (([uint64]27 * [uint64]1MB) + [uint64]1) -PageSize 512
if ($badAlignment.Errors -notcontains
    'SPIFFS_PARTITION_ALIGNMENT_INVALID partition_bytes=28311553 alignment=4096 remainder=1') {
    $fixtureFailures.Add('missing:SPIFFS_PARTITION_ALIGNMENT')
}
$currentCapacity = Test-EEBadgeSpiffsIndexCapacity `
    -PartitionSize $storageBytes -PageSize $pageSize
if (-not $currentCapacity.Valid -or
    $currentCapacity.BlockNeed -ne 5888 -or
    $currentCapacity.PageNeed -ne 47104 -or
    $currentCapacity.ObjectNeed -ne 47106 -or
    $currentCapacity.SpanNeed -ne 47103) {
    $fixtureFailures.Add('missing:SPIFFS_CURRENT_CAPACITY_CONTROL')
}
if ($fixtureFailures.Count -ne 0) {
    throw ($fixtureFailures -join '; ')
}
if (-not $currentCapacity.Valid) {
    throw ($currentCapacity.Errors -join '; ')
}

Write-Output 'EEBADGE_BSP_CONTRACT_OK pins=profile display_api_touch_independent=1 flash_mb=32'
