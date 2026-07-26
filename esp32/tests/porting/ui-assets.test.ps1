Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$uiRoot = Join-Path $projectRoot 'components/ui'
$assetLockPath = Join-Path $uiRoot 'assets/assets-lock.json'
$fontLockPath = Join-Path $uiRoot 'fonts/font-lock.json'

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
foreach ($required in @($wallpaperPngPath, $wallpaperGeneratorPath)) {
    if (-not (Test-Path -LiteralPath $required -PathType Leaf)) {
        throw "Missing reproducible built-in Wallpaper input/tool: $required"
    }
}

$obsoleteWallpaperNames = @('aurora', 'sunset', 'ocean', 'bloom')
foreach ($name in $obsoleteWallpaperNames) {
    if ($wallpaperHeader -match "(?i)wallpaper_asset_$name" -or
        $wallpaperSource -match "(?i)wallpaper_asset_$name") {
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
    [string]$wallpaperLock.normalizedPngSha256 -notmatch '^[0-9a-f]{64}$' -or
    [string]$wallpaperLock.rgb565LeSha256 -notmatch '^[0-9a-f]{64}$' -or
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
if ($normalizedHash -cne [string]$wallpaperLock.normalizedPngSha256) {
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
$sha = [Security.Cryptography.SHA256]::Create()
try {
    $rgb565Hash = -join @(
        $sha.ComputeHash($rgb565Bytes) |
            ForEach-Object { $_.ToString('x2') }
    )
} finally {
    $sha.Dispose()
}
if ($rgb565Hash -cne [string]$wallpaperLock.rgb565LeSha256) {
    throw 'Generated Wallpaper RGB565 little-endian hash drift'
}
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
