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
if (($wallpaperSource |
     Select-String -AllMatches -Pattern '\.w = 233, \.h = 233').Matches.Count -ne 4) {
    throw 'Wallpaper assets must contain four 233x233 thumbnails'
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
