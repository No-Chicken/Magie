[CmdletBinding()]
param()

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$wallpaperRoot = Split-Path -Parent $PSScriptRoot
$assetsRoot = Split-Path -Parent $wallpaperRoot
$sourcePath = Join-Path $wallpaperRoot 'source/eepaki_builtin.png'
$headerPath = Join-Path $wallpaperRoot 'wallpaper_assets.h'
$sourceOutputPath = Join-Path $wallpaperRoot 'wallpaper_assets.c'
$lockPath = Join-Path $assetsRoot 'assets-lock.json'
$width = 466
$height = 466
$byteCount = $width * $height * 2

function Get-Sha256Hex {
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

function Get-FileSha256Hex {
    param([Parameter(Mandatory = $true)][string]$Path)

    (Get-FileHash -Algorithm SHA256 -LiteralPath $Path).Hash.ToLowerInvariant()
}

function Write-Utf8NoBom {
    param(
        [Parameter(Mandatory = $true)][string]$Path,
        [Parameter(Mandatory = $true)][string]$Text
    )

    [IO.File]::WriteAllText(
        $Path, $Text.Replace("`r`n", "`n"), [Text.UTF8Encoding]::new($false))
}

foreach ($required in @($sourcePath, $lockPath)) {
    if (-not (Test-Path -LiteralPath $required -PathType Leaf)) {
        throw "Missing Wallpaper asset generator input: $required"
    }
}

Add-Type -AssemblyName System.Drawing
$bitmap = [Drawing.Bitmap]::FromFile($sourcePath)
try {
    if ($bitmap.Width -ne $width -or $bitmap.Height -ne $height) {
        throw "Normalized Wallpaper PNG must be ${width}x${height}"
    }
    foreach ($point in @(
        [Drawing.Point]::new(0, 0),
        [Drawing.Point]::new($width - 1, 0),
        [Drawing.Point]::new(0, $height - 1),
        [Drawing.Point]::new($width - 1, $height - 1)
    )) {
        $pixel = $bitmap.GetPixel($point.X, $point.Y)
        if ($pixel.R -ne 255 -or $pixel.G -ne 255 -or $pixel.B -ne 255) {
            throw "Normalized Wallpaper PNG lost its white background at $point"
        }
    }

    $rectangle = [Drawing.Rectangle]::new(0, 0, $width, $height)
    $bitmapData = $bitmap.LockBits(
        $rectangle,
        [Drawing.Imaging.ImageLockMode]::ReadOnly,
        [Drawing.Imaging.PixelFormat]::Format24bppRgb)
    try {
        if ($bitmapData.Stride -lt ($width * 3)) {
            throw "Unsupported normalized PNG stride: $($bitmapData.Stride)"
        }
        $row = [byte[]]::new($bitmapData.Stride)
        $rgb565 = [byte[]]::new($byteCount)
        $outputOffset = 0
        for ($y = 0; $y -lt $height; $y++) {
            $rowPointer = [IntPtr]::Add(
                $bitmapData.Scan0, $y * $bitmapData.Stride)
            [Runtime.InteropServices.Marshal]::Copy(
                $rowPointer, $row, 0, $row.Length)
            for ($x = 0; $x -lt $width; $x++) {
                $inputOffset = $x * 3
                $blue = [int]$row[$inputOffset]
                $green = [int]$row[$inputOffset + 1]
                $red = [int]$row[$inputOffset + 2]
                $pixel565 = (($red -shr 3) -shl 11) -bor
                    (($green -shr 2) -shl 5) -bor
                    ($blue -shr 3)
                $rgb565[$outputOffset] = $pixel565 -band 0xff
                $rgb565[$outputOffset + 1] = ($pixel565 -shr 8) -band 0xff
                $outputOffset += 2
            }
        }
    } finally {
        $bitmap.UnlockBits($bitmapData)
    }
} finally {
    $bitmap.Dispose()
}

if ($rgb565.Length -ne 434312) {
    throw "RGB565 output must contain exactly 434312 bytes"
}

$header = @'
#ifndef EEPAKI_WALLPAPER_ASSETS_H
#define EEPAKI_WALLPAPER_ASSETS_H

#include "lvgl.h"

LV_IMAGE_DECLARE(wallpaper_asset_eepaki);

#endif
'@
Write-Utf8NoBom -Path $headerPath -Text ($header + "`n")

$builder = [Text.StringBuilder]::new($rgb565.Length * 6)
[void]$builder.Append("#include `"wallpaper_assets.h`"`n`n")
[void]$builder.Append(
    "static const uint8_t wallpaper_asset_eepaki_map[] = {`n")
for ($i = 0; $i -lt $rgb565.Length; $i++) {
    if (($i % 16) -eq 0) {
        [void]$builder.Append('    ')
    }
    [void]$builder.Append(('0x{0:x2}' -f $rgb565[$i]))
    [void]$builder.Append(',')
    if (($i % 16) -eq 15 -or $i -eq ($rgb565.Length - 1)) {
        [void]$builder.Append("`n")
    } else {
        [void]$builder.Append(' ')
    }
}
[void]$builder.Append(@'
};

_Static_assert(
    sizeof(wallpaper_asset_eepaki_map) == 434312,
    "EEPaki Wallpaper RGB565 byte count must remain exact");

const lv_image_dsc_t wallpaper_asset_eepaki = {
    .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565,
        .flags = 0, .w = 466, .h = 466, .stride = 932 },
    .data_size = 434312,
    .data = wallpaper_asset_eepaki_map,
    .reserved = NULL,
};
'@)
Write-Utf8NoBom -Path $sourceOutputPath -Text ($builder.ToString() + "`n")

$normalizedHash = Get-FileSha256Hex -Path $sourcePath
$rgb565Hash = Get-Sha256Hex -Bytes $rgb565
$lock = Get-Content -Raw -LiteralPath $lockPath | ConvertFrom-Json
$wallpaperLock = $lock.wallpaperBuiltIn
if ($null -eq $wallpaperLock -or
    [string]$wallpaperLock.name -cne 'eepaki' -or
    [string]$wallpaperLock.sourcePath -cne
        'assets/wallpaper/source/eepaki_builtin.png' -or
    [int]$wallpaperLock.width -ne $width -or
    [int]$wallpaperLock.height -ne $height -or
    [int]$wallpaperLock.rgb565ByteCount -ne $byteCount -or
    [string]$wallpaperLock.colorFormat -cne 'RGB565' -or
    [string]$wallpaperLock.byteOrder -cne 'little-endian') {
    throw 'assets-lock.json does not declare the expected Wallpaper metadata'
}
$wallpaperLock.normalizedPngSha256 = $normalizedHash
$wallpaperLock.rgb565LeSha256 = $rgb565Hash

foreach ($assetPath in @(
    'assets/wallpaper/wallpaper_assets.c',
    'assets/wallpaper/wallpaper_assets.h'
)) {
    $entries = @(
        $lock.assets | Where-Object { [string]$_.path -ceq $assetPath }
    )
    if ($entries.Count -ne 1) {
        throw "assets-lock.json must declare exactly one entry for $assetPath"
    }
    $absolutePath = Join-Path (Split-Path -Parent $assetsRoot) $assetPath
    $entries[0].sha256 = Get-FileSha256Hex -Path $absolutePath
}

$lockJson = $lock | ConvertTo-Json -Depth 10
Write-Utf8NoBom -Path $lockPath -Text ($lockJson + "`n")

Write-Output (
    "EEBADGE_WALLPAPER_ASSET_OK width=$width height=$height " +
    "bytes=$byteCount normalized_sha256=$normalizedHash " +
    "rgb565_sha256=$rgb565Hash")
