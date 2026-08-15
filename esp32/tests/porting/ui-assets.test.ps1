Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$uiRoot = Join-Path $projectRoot 'components/ui'
$assetLockPath = Join-Path $uiRoot 'assets/assets-lock.json'
$fontLockPath = Join-Path $uiRoot 'fonts/font-lock.json'
$approvedNormalizedWallpaperSha256 =
    'bb85223369e5c2356016b7f617678e797289e7b2227f319a90628a979ca445e2'
$approvedRgb565LeSha256 =
    '62af4779776057b6d6c55a426330e4a6e537b643e5d7b577bc1b365dd9ecd15a'

function Get-BytesSha256Hex {
    param([Parameter(Mandatory = $true)][byte[]]$Bytes)

    $sha = [Security.Cryptography.SHA256]::Create()
    try {
        -join @(
            $sha.ComputeHash($Bytes) |
                ForEach-Object { $_.ToString('x2') }
        )
    } finally {
        $sha.Dispose()
    }
}

function Assert-ByteArraysEqual {
    param(
        [Parameter(Mandatory = $true)][byte[]]$Expected,
        [Parameter(Mandatory = $true)][byte[]]$Actual,
        [Parameter(Mandatory = $true)][string]$Message
    )

    if ($Expected.Length -ne $Actual.Length) {
        throw "$Message (length $($Actual.Length), expected $($Expected.Length))"
    }
    for ($index = 0; $index -lt $Expected.Length; $index++) {
        if ($Expected[$index] -ne $Actual[$index]) {
            throw "$Message (first mismatch at byte $index)"
        }
    }
}

function Assert-ApprovedRgb565Bytes {
    param(
        [Parameter(Mandatory = $true)][byte[]]$Expected,
        [Parameter(Mandatory = $true)][byte[]]$Candidate
    )

    if ((Get-BytesSha256Hex -Bytes $Candidate) -cne
        $approvedRgb565LeSha256) {
        throw 'RGB565 candidate does not have the approved hash'
    }
    Assert-ByteArraysEqual `
        -Expected $Expected `
        -Actual $Candidate `
        -Message 'RGB565 candidate differs from independent PNG pixels'
}

function Assert-Rgb565FixtureRejected {
    param(
        [Parameter(Mandatory = $true)][byte[]]$Expected,
        [Parameter(Mandatory = $true)][byte[]]$FixtureBytes,
        [Parameter(Mandatory = $true)][string]$Fixture
    )

    $rejected = $false
    try {
        Assert-ApprovedRgb565Bytes `
            -Expected $Expected `
            -Candidate $FixtureBytes
    } catch {
        $rejected = $true
    }
    if (-not $rejected) {
        throw "Adversarial Wallpaper fixture was accepted: $Fixture"
    }
}

foreach ($required in @($assetLockPath, $fontLockPath)) {
    if (-not (Test-Path -LiteralPath $required -PathType Leaf)) {
        throw "Missing locked UI resource manifest: $required"
    }
}

$assetLock = Get-Content -Raw -LiteralPath $assetLockPath | ConvertFrom-Json
foreach ($asset in @($assetLock.assets)) {
    $path = Join-Path $uiRoot ([string]$asset.path)
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
        throw "Missing UI asset: $path"
    }
    $hash = (Get-FileHash -Algorithm SHA256 -LiteralPath $path).Hash.ToLowerInvariant()
    if ($hash -cne [string]$asset.sha256) {
        throw "UI asset hash drift: $path"
    }
}

$weatherSource = Get-Content -Raw -LiteralPath (
    Join-Path $uiRoot 'assets/weather/weather_paper_assets.c')
foreach ($dimension in @(
    '.w = 90, .h = 92',
    '.w = 144, .h = 92',
    '.w = 143, .h = 92',
    '.w = 134, .h = 92',
    '.w = 132, .h = 85'
)) {
    if (-not $weatherSource.Contains($dimension)) {
        throw "Latest large Weather asset dimension missing: $dimension"
    }
}

$wallpaperSource = Get-Content -Raw -LiteralPath (
    Join-Path $uiRoot 'assets/wallpaper/wallpaper_assets.c')
$wallpaperHeaderPath = Join-Path $uiRoot 'assets/wallpaper/wallpaper_assets.h'
$wallpaperHeader = Get-Content -Raw -LiteralPath $wallpaperHeaderPath
$wallpaperPngPath = Join-Path $uiRoot (
    'assets/wallpaper/source/eepaki_builtin.png')
$wallpaperGeneratorPath = Join-Path $uiRoot (
    'assets/wallpaper/tools/generate_wallpaper_asset.ps1')
$wallpaperViewPath = Join-Path $uiRoot 'apps/wallpaper/wallpaper_view.c'
$wallpaperRuntimePath = Join-Path $uiRoot (
    'apps/wallpaper/wallpaper_runtime.c')
$wallpaperSurfacePath = Join-Path $uiRoot (
    'apps/wallpaper/wallpaper_surface.c')
$wallpaperRegistryPath = Join-Path $uiRoot (
    'assets/wallpaper/wallpaper_asset_registry.c')
$uiImagesHeaderPath = Join-Path $uiRoot 'images/ui_images.h'
foreach ($required in @(
    $wallpaperPngPath, $wallpaperGeneratorPath, $wallpaperViewPath,
    $wallpaperRuntimePath, $wallpaperSurfacePath, $wallpaperRegistryPath,
    $uiImagesHeaderPath
)) {
    if (-not (Test-Path -LiteralPath $required -PathType Leaf)) {
        throw "Missing reproducible built-in Wallpaper input/tool: $required"
    }
}

$obsoleteWallpaperNames = @('aurora', 'sunset', 'ocean', 'bloom')
$wallpaperView = Get-Content -Raw -LiteralPath $wallpaperViewPath
$wallpaperRuntime = Get-Content -Raw -LiteralPath $wallpaperRuntimePath
$wallpaperSurface = Get-Content -Raw -LiteralPath $wallpaperSurfacePath
$wallpaperRegistry = Get-Content -Raw -LiteralPath $wallpaperRegistryPath
$uiImagesHeader = Get-Content -Raw -LiteralPath $uiImagesHeaderPath
if ($wallpaperView -match
    '(?im)^\s*#\s*include\s*[<"]wallpaper_assets\.h[>"]') {
    throw 'Wallpaper View must not include the Wallpaper asset header'
}
$viewAssetSymbols = @(
    [regex]::Matches(
        $wallpaperView,
        '\bwallpaper_asset_[A-Za-z0-9_]+\b') |
        ForEach-Object { $_.Value } |
        Sort-Object -Unique
)
if ($viewAssetSymbols.Count -ne 0) {
    throw 'Wallpaper View must not reference Wallpaper asset symbols'
}
foreach ($escape in @(
    'wallpaper_asset_eepaki',
    '#define BAD wallpaper_asset_eepaki',
    '(const void *)wallpaper_asset_eepaki',
    'holder.wallpaper_asset_eepaki'
)) {
    if ($escape -notmatch '\bwallpaper_asset_[A-Za-z0-9_]+\b') {
        throw "Wallpaper View asset escape fixture was not rejected: $escape"
    }
}
foreach ($name in $obsoleteWallpaperNames) {
    if ($wallpaperHeader -match "(?i)wallpaper_asset_$name" -or
        $wallpaperSource -match "(?i)wallpaper_asset_$name" -or
        $wallpaperRuntime -match "(?i)wallpaper_asset_$name" -or
        $wallpaperView -match "(?i)wallpaper_asset_$name") {
        throw "Obsolete built-in Wallpaper remains in the asset contract: $name"
    }
}

$descriptorMatches = @(
    [regex]::Matches(
        $wallpaperSource,
        '(?m)^const lv_image_dsc_t wallpaper_asset_[A-Za-z0-9_]+ =')
)
$declarationMatches = @(
    [regex]::Matches(
        $wallpaperHeader,
        '(?m)^LV_IMAGE_DECLARE\(wallpaper_asset_[A-Za-z0-9_]+\);')
)
if ($descriptorMatches.Count -ne 1 -or
    $declarationMatches.Count -ne 1 -or
    -not $wallpaperSource.Contains(
        'const lv_image_dsc_t wallpaper_asset_eepaki =') -or
    -not $wallpaperHeader.Contains(
        'LV_IMAGE_DECLARE(wallpaper_asset_eepaki);')) {
    throw 'Wallpaper asset contract must expose exactly one EEPaki descriptor'
}
$runtimeAssetReferences = @(
    [regex]::Matches(
        $wallpaperRuntime,
        '\b(?<name>wallpaper_asset_(?!registry(?:_|\b))[A-Za-z0-9_]+)\b') |
        ForEach-Object { $_.Groups['name'].Value } |
        Sort-Object -Unique
)
if ($runtimeAssetReferences.Count -ne 0 -or
    $wallpaperRuntime -notmatch
        '\bwallpaper_asset_registry_find\s*\(') {
    throw 'Wallpaper Runtime must resolve built-ins only through the asset registry'
}
if ($wallpaperView -match '&wallpaper_asset_[A-Za-z0-9_]+') {
    throw 'Wallpaper View must consume only Runtime-provided descriptors'
}
function Assert-WallpaperNativeAssetOwnership {
    param(
        [Parameter(Mandatory = $true)][string]$Runtime,
        [Parameter(Mandatory = $true)][string]$View,
        [Parameter(Mandatory = $true)][string]$Surface
    )
    if ($Runtime -notmatch '\bwallpaper_asset_registry_find\s*\(' -or
        [regex]::Matches($Surface, '\blv_image_create\s*\(').Count -ne 3 -or
        $Surface -notmatch '\blv_image_set_src\s*\(' -or
        $Surface -notmatch '\blv_obj_invalidate\s*\(' -or
        $View -match '\bwallpaper_asset_[A-Za-z0-9_]+\b' -or
        $Surface -match '\bwallpaper_asset_registry_find\s*\(') {
        throw 'Wallpaper assets must flow through Runtime into one native surface'
    }
}
Assert-WallpaperNativeAssetOwnership `
    -Runtime $wallpaperRuntime -View $wallpaperView -Surface $wallpaperSurface
foreach ($mutation in @(
    @{
        Runtime = $wallpaperRuntime
        View = $wallpaperView + "`nwallpaper_asset_eepaki"
        Surface = $wallpaperSurface
    },
    @{
        Runtime = $wallpaperRuntime
        View = $wallpaperView
        Surface = $wallpaperSurface + "`nwallpaper_asset_registry_find(key);"
    }
)) {
    $rejected = $false
    try {
        Assert-WallpaperNativeAssetOwnership @mutation
    } catch {
        $rejected = $true
    }
    if (-not $rejected) {
        throw 'Wallpaper native asset ownership mutation escaped the gate'
    }
}
$registryDescriptorReferences = @(
    [regex]::Matches(
        $wallpaperRegistry,
        '&(?<name>(?:wallpaper_asset_eepaki|img_wallpaper_[123]))\b') |
        ForEach-Object { $_.Groups['name'].Value } |
        Sort-Object -Unique
)
$expectedRegistryDescriptors = @(
    'img_wallpaper_1',
    'img_wallpaper_2',
    'img_wallpaper_3',
    'wallpaper_asset_eepaki'
)
if ($registryDescriptorReferences.Count -ne
        $expectedRegistryDescriptors.Count) {
    throw 'Wallpaper registry must resolve exactly four built-in descriptors'
}
foreach ($descriptor in $expectedRegistryDescriptors) {
    if ($registryDescriptorReferences -cnotcontains $descriptor) {
        throw "Wallpaper registry descriptor missing: $descriptor"
    }
}
foreach ($mapping in @(
        '"builtin/eepaki", &wallpaper_asset_eepaki',
        '"builtin/home-1", &img_wallpaper_1',
        '"builtin/home-2", &img_wallpaper_2',
        '"builtin/home-3", &img_wallpaper_3')) {
    if (-not $wallpaperRegistry.Contains($mapping)) {
        throw "Wallpaper registry mapping missing: $mapping"
    }
}
foreach ($mainDescriptor in @(
        'img_wallpaper_1', 'img_wallpaper_2', 'img_wallpaper_3')) {
    if (-not $uiImagesHeader.Contains(
            "LV_IMAGE_DECLARE($mainDescriptor);")) {
        throw "Main Wallpaper declaration missing: $mainDescriptor"
    }
}
if (-not $wallpaperSource.Contains(
        '.w = 466, .h = 466, .stride = 932') -or
    -not $wallpaperSource.Contains(
        '.cf = LV_COLOR_FORMAT_RGB565') -or
    -not $wallpaperSource.Contains(
        '.data_size = 434312')) {
    throw 'EEPaki Wallpaper must be 466x466 RGB565 LE with 434312 bytes'
}

Add-Type -AssemblyName System.Drawing
$wallpaperBitmap = [Drawing.Bitmap]::FromFile($wallpaperPngPath)
try {
    if ($wallpaperBitmap.Width -ne 466 -or $wallpaperBitmap.Height -ne 466) {
        throw 'Checked-in EEPaki Wallpaper PNG must be exactly 466x466'
    }
    if ($wallpaperBitmap.RawFormat.Guid -ne
        [Drawing.Imaging.ImageFormat]::Png.Guid) {
        throw 'Checked-in EEPaki Wallpaper source must be a PNG'
    }
    foreach ($point in @(
        [Drawing.Point]::new(0, 0),
        [Drawing.Point]::new(465, 0),
        [Drawing.Point]::new(0, 465),
        [Drawing.Point]::new(465, 465)
    )) {
        $pixel = $wallpaperBitmap.GetPixel($point.X, $point.Y)
        if ($pixel.R -ne 255 -or $pixel.G -ne 255 -or $pixel.B -ne 255) {
            throw "Wallpaper white background was not preserved at $point"
        }
    }

    $independentRgb565Bytes = [byte[]]::new(434312)
    $channelSwappedBytes = [byte[]]::new(434312)
    $outputOffset = 0
    for ($y = 0; $y -lt 466; $y++) {
        for ($x = 0; $x -lt 466; $x++) {
            $pixel = $wallpaperBitmap.GetPixel($x, $y)
            $pixel565 = (([int]$pixel.R -shr 3) -shl 11) -bor
                (([int]$pixel.G -shr 2) -shl 5) -bor
                ([int]$pixel.B -shr 3)
            $independentRgb565Bytes[$outputOffset] =
                $pixel565 -band 0xff
            $independentRgb565Bytes[$outputOffset + 1] =
                ($pixel565 -shr 8) -band 0xff

            $swapped565 = (([int]$pixel.B -shr 3) -shl 11) -bor
                (([int]$pixel.G -shr 2) -shl 5) -bor
                ([int]$pixel.R -shr 3)
            $channelSwappedBytes[$outputOffset] =
                $swapped565 -band 0xff
            $channelSwappedBytes[$outputOffset + 1] =
                ($swapped565 -shr 8) -band 0xff
            $outputOffset += 2
        }
    }
} finally {
    $wallpaperBitmap.Dispose()
}

$wallpaperLock = $assetLock.wallpaperBuiltIn
if ($null -eq $wallpaperLock -or
    [string]$wallpaperLock.name -cne 'eepaki' -or
    [string]$wallpaperLock.sourcePath -cne
        'assets/wallpaper/source/eepaki_builtin.png' -or
    [string]$wallpaperLock.originalSourceSha256 -cne
        '281513ebc722e0a2c2e6e35cb7df93381a7315c1d6a9e954aaa5fedc0a6ffd9c' -or
    [string]$wallpaperLock.normalizedPngSha256 -cne
        $approvedNormalizedWallpaperSha256 -or
    [string]$wallpaperLock.rgb565LeSha256 -cne
        $approvedRgb565LeSha256 -or
    [int]$wallpaperLock.width -ne 466 -or
    [int]$wallpaperLock.height -ne 466 -or
    [int]$wallpaperLock.rgb565ByteCount -ne 434312 -or
    [string]$wallpaperLock.colorFormat -cne 'RGB565' -or
    [string]$wallpaperLock.byteOrder -cne 'little-endian') {
    throw 'Wallpaper lock metadata is incomplete or not deterministic'
}
$normalizedHash = (
    Get-FileHash -Algorithm SHA256 -LiteralPath $wallpaperPngPath
).Hash.ToLowerInvariant()
if ($normalizedHash -cne $approvedNormalizedWallpaperSha256) {
    throw 'Normalized Wallpaper PNG hash drift'
}

$mapMatch = [regex]::Match(
    $wallpaperSource,
    '(?s)static const uint8_t wallpaper_asset_eepaki_map\[\] = \{(?<body>.*?)\};')
if (-not $mapMatch.Success) {
    throw 'EEPaki RGB565 map is missing'
}
$hexMatches = [regex]::Matches($mapMatch.Groups['body'].Value, '0x([0-9a-f]{2})')
if ($hexMatches.Count -ne 434312) {
    throw "EEPaki RGB565 map byte count drift: $($hexMatches.Count)"
}
$rgb565Bytes = [byte[]]::new($hexMatches.Count)
for ($i = 0; $i -lt $hexMatches.Count; $i++) {
    $rgb565Bytes[$i] = [Convert]::ToByte(
        $hexMatches[$i].Groups[1].Value, 16)
}
$rgb565Hash = Get-BytesSha256Hex -Bytes $rgb565Bytes
if ($rgb565Hash -cne $approvedRgb565LeSha256) {
    throw 'Generated Wallpaper RGB565 little-endian hash drift'
}
if ((Get-BytesSha256Hex -Bytes $independentRgb565Bytes) -cne
    $approvedRgb565LeSha256) {
    throw 'Independent PNG-to-RGB565 conversion hash drift'
}
Assert-ApprovedRgb565Bytes `
    -Expected $independentRgb565Bytes `
    -Candidate $rgb565Bytes

$byteSwappedBytes = [byte[]]::new($independentRgb565Bytes.Length)
for ($index = 0; $index -lt $independentRgb565Bytes.Length; $index += 2) {
    $byteSwappedBytes[$index] = $independentRgb565Bytes[$index + 1]
    $byteSwappedBytes[$index + 1] = $independentRgb565Bytes[$index]
}
Assert-Rgb565FixtureRejected `
    -Expected $independentRgb565Bytes `
    -FixtureBytes $byteSwappedBytes `
    -Fixture 'RGB565 byte swap'
Assert-Rgb565FixtureRejected `
    -Expected $independentRgb565Bytes `
    -FixtureBytes $channelSwappedBytes `
    -Fixture 'red/blue channel swap'

$rowReversedBytes = [byte[]]::new($independentRgb565Bytes.Length)
$rowByteCount = 466 * 2
for ($y = 0; $y -lt 466; $y++) {
    [Array]::Copy(
        $independentRgb565Bytes,
        (465 - $y) * $rowByteCount,
        $rowReversedBytes,
        $y * $rowByteCount,
        $rowByteCount)
}
Assert-Rgb565FixtureRejected `
    -Expected $independentRgb565Bytes `
    -FixtureBytes $rowReversedBytes `
    -Fixture 'row reversal'
foreach ($pixelOffset in @(0, 465, (465 * 466), ((466 * 466) - 1))) {
    $byteOffset = $pixelOffset * 2
    if ($rgb565Bytes[$byteOffset] -ne 0xff -or
        $rgb565Bytes[$byteOffset + 1] -ne 0xff) {
        throw "RGB565 output did not preserve a white corner: $pixelOffset"
    }
}

$generatorText = Get-Content -Raw -LiteralPath $wallpaperGeneratorPath
if ($generatorText -match '(?i)AppData[/\\]Local[/\\]Temp|codex-clipboard') {
    throw 'Wallpaper generator depends on a temporary source path'
}

function Assert-GeneratorRejectsLockWithoutWrites {
    param(
        [Parameter(Mandatory = $true)][string]$Name,
        [Parameter(Mandatory = $true)][string]$LockText,
        [Parameter(Mandatory = $true)][string]$SandboxRoot
    )

    $caseRoot = Join-Path $SandboxRoot $Name
    [void](New-Item -ItemType Directory -Path $caseRoot)
    $caseSource = Join-Path $caseRoot 'eepaki_builtin.png'
    $caseHeader = Join-Path $caseRoot 'wallpaper_assets.h'
    $caseC = Join-Path $caseRoot 'wallpaper_assets.c'
    $caseLock = Join-Path $caseRoot 'assets-lock.json'
    Copy-Item -LiteralPath $wallpaperPngPath -Destination $caseSource
    Copy-Item -LiteralPath $wallpaperHeaderPath -Destination $caseHeader
    Copy-Item -LiteralPath (
        Join-Path $uiRoot 'assets/wallpaper/wallpaper_assets.c'
    ) -Destination $caseC
    [IO.File]::WriteAllText(
        $caseLock, $LockText, [Text.UTF8Encoding]::new($false))

    $before = @{}
    foreach ($path in @($caseHeader, $caseC, $caseLock)) {
        $before[$path] = [IO.File]::ReadAllBytes($path)
    }

    $rejected = $false
    try {
        & $wallpaperGeneratorPath `
            -SourcePath $caseSource `
            -HeaderPath $caseHeader `
            -SourceOutputPath $caseC `
            -LockPath $caseLock | Out-Null
    } catch {
        $rejected = $true
    }
    if (-not $rejected) {
        throw "Wallpaper generator accepted invalid lock fixture: $Name"
    }
    foreach ($path in @($caseHeader, $caseC, $caseLock)) {
        Assert-ByteArraysEqual `
            -Expected $before[$path] `
            -Actual ([IO.File]::ReadAllBytes($path)) `
            -Message "Generator changed a target after rejecting $Name"
    }
    $residue = @(
        Get-ChildItem -LiteralPath $caseRoot -Force -File |
            Where-Object { $_.Name -match '\.(?:tmp|bak)\.' }
    )
    if ($residue.Count -ne 0) {
        throw "Generator left transaction residue after rejecting $Name"
    }
}

function Assert-GeneratorRollsBackReplacementFailure {
    param(
        [Parameter(Mandatory = $true)][string]$LockText,
        [Parameter(Mandatory = $true)][string]$SandboxRoot
    )

    $caseRoot = Join-Path $SandboxRoot 'replacement-failure'
    [void](New-Item -ItemType Directory -Path $caseRoot)
    $caseSource = Join-Path $caseRoot 'eepaki_builtin.png'
    $caseHeader = Join-Path $caseRoot 'wallpaper_assets.h'
    $caseC = Join-Path $caseRoot 'wallpaper_assets.c'
    $caseLock = Join-Path $caseRoot 'assets-lock.json'
    Copy-Item -LiteralPath $wallpaperPngPath -Destination $caseSource
    Copy-Item -LiteralPath $wallpaperHeaderPath -Destination $caseHeader
    Copy-Item -LiteralPath (
        Join-Path $uiRoot 'assets/wallpaper/wallpaper_assets.c'
    ) -Destination $caseC
    [IO.File]::WriteAllText(
        $caseLock, $LockText, [Text.UTF8Encoding]::new($false))

    $before = @{}
    foreach ($path in @($caseHeader, $caseC, $caseLock)) {
        $before[$path] = [IO.File]::ReadAllBytes($path)
    }

    $rejected = $false
    $lockedHeader = [IO.File]::Open(
        $caseHeader,
        [IO.FileMode]::Open,
        [IO.FileAccess]::Read,
        [IO.FileShare]::None)
    try {
        try {
            & $wallpaperGeneratorPath `
                -SourcePath $caseSource `
                -HeaderPath $caseHeader `
                -SourceOutputPath $caseC `
                -LockPath $caseLock | Out-Null
        } catch {
            $rejected = $true
        }
    } finally {
        $lockedHeader.Dispose()
    }
    if (-not $rejected) {
        throw 'Wallpaper generator did not surface a replacement failure'
    }
    foreach ($path in @($caseHeader, $caseC, $caseLock)) {
        Assert-ByteArraysEqual `
            -Expected $before[$path] `
            -Actual ([IO.File]::ReadAllBytes($path)) `
            -Message 'Generator failed to roll back a replacement failure'
    }
    $residue = @(
        Get-ChildItem -LiteralPath $caseRoot -Force -File |
            Where-Object { $_.Name -match '\.(?:tmp|bak)\.' }
    )
    if ($residue.Count -ne 0) {
        throw 'Generator left residue after replacement rollback'
    }
}

$generatorSandbox = Join-Path (
    [IO.Path]::GetTempPath()
) ('eebadge-wallpaper-generator-' + [Guid]::NewGuid().ToString('N'))
[void](New-Item -ItemType Directory -Path $generatorSandbox)
try {
    $validLockText = Get-Content -Raw -LiteralPath $assetLockPath

    Assert-GeneratorRejectsLockWithoutWrites `
        -Name 'corrupt-json' `
        -LockText '{"schemaVersion":1,' `
        -SandboxRoot $generatorSandbox

    $missingEntryLock = $validLockText | ConvertFrom-Json
    $missingEntryLock.assets = @(
        $missingEntryLock.assets |
            Where-Object {
                [string]$_.path -cne
                    'assets/wallpaper/wallpaper_assets.h'
            }
    )
    Assert-GeneratorRejectsLockWithoutWrites `
        -Name 'missing-entry' `
        -LockText (($missingEntryLock | ConvertTo-Json -Depth 10) + "`n") `
        -SandboxRoot $generatorSandbox

    $duplicateEntryLock = $validLockText | ConvertFrom-Json
    $duplicateEntryLock.assets = @(
        @($duplicateEntryLock.assets) +
        [pscustomobject]@{
            path = 'assets/wallpaper/wallpaper_assets.c'
            sha256 = ('0' * 64)
        }
    )
    Assert-GeneratorRejectsLockWithoutWrites `
        -Name 'duplicate-entry' `
        -LockText (($duplicateEntryLock | ConvertTo-Json -Depth 10) + "`n") `
        -SandboxRoot $generatorSandbox

    $invalidSchemaLock = $validLockText | ConvertFrom-Json
    $invalidSchemaLock.schemaVersion = 99
    Assert-GeneratorRejectsLockWithoutWrites `
        -Name 'invalid-schema' `
        -LockText (($invalidSchemaLock | ConvertTo-Json -Depth 10) + "`n") `
        -SandboxRoot $generatorSandbox

    Assert-GeneratorRollsBackReplacementFailure `
        -LockText $validLockText `
        -SandboxRoot $generatorSandbox
} finally {
    Remove-Item -LiteralPath $generatorSandbox -Recurse -Force
}

$fontLock = Get-Content -Raw -LiteralPath $fontLockPath | ConvertFrom-Json
if ($fontLock.languageMode -cne 'english' -or
    $fontLock.lvFontConvVersion -cne '1.5.3') {
    throw 'Font generation lock must pin English mode and lv_font_conv 1.5.3'
}
foreach ($font in @($fontLock.outputs)) {
    $path = Join-Path $uiRoot ([string]$font.path)
    $hash = (Get-FileHash -Algorithm SHA256 -LiteralPath $path).Hash.ToLowerInvariant()
    if ($hash -cne [string]$font.sha256) {
        throw "Generated font hash drift: $path"
    }
}

$corpus = @(
    Get-ChildItem -LiteralPath (Join-Path $uiRoot 'fonts/corpus') -File |
        ForEach-Object { Get-Content -Raw -LiteralPath $_.FullName }
) -join ''
$criticalCopy = @(
    'Weather', 'Sunny', 'Thunder', 'Offline Demo',
    'Focus', 'Short Break', 'Long Break', 'Build firmware'
) -join ''
foreach ($character in $criticalCopy.ToCharArray() | Sort-Object -Unique) {
    if (-not $corpus.Contains([string]$character)) {
        throw "Font corpus misses critical English character: $character"
    }
}

$domainRoots = @(
    (Join-Path $projectRoot 'components/app/domain'),
    (Join-Path $projectRoot 'components/app/providers')
)
foreach ($root in $domainRoots) {
    foreach ($file in Get-ChildItem -LiteralPath $root -Recurse -File -Include '*.c','*.h') {
        if ((Get-Content -Raw -LiteralPath $file.FullName) -match
            '(?i)components/ui/(?:assets|fonts)|weather_paper_assets|wallpaper_assets|eepaki_font_') {
            throw "Domain/Provider references a UI resource: $($file.FullName)"
        }
    }
}

Write-Output (
    "EEBADGE_UI_ASSETS_OK assets=$(@($assetLock.assets).Count) " +
    "fonts=$(@($fontLock.outputs).Count) language=english")
