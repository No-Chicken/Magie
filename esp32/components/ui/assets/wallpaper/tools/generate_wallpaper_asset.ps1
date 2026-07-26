[CmdletBinding()]
param(
    [string]$SourcePath,
    [string]$HeaderPath,
    [string]$SourceOutputPath,
    [string]$LockPath
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$wallpaperRoot = Split-Path -Parent $PSScriptRoot
$assetsRoot = Split-Path -Parent $wallpaperRoot
if ([string]::IsNullOrWhiteSpace($SourcePath)) {
    $SourcePath = Join-Path $wallpaperRoot 'source/eepaki_builtin.png'
}
if ([string]::IsNullOrWhiteSpace($HeaderPath)) {
    $HeaderPath = Join-Path $wallpaperRoot 'wallpaper_assets.h'
}
if ([string]::IsNullOrWhiteSpace($SourceOutputPath)) {
    $SourceOutputPath = Join-Path $wallpaperRoot 'wallpaper_assets.c'
}
if ([string]::IsNullOrWhiteSpace($LockPath)) {
    $LockPath = Join-Path $assetsRoot 'assets-lock.json'
}

$SourcePath = [IO.Path]::GetFullPath($SourcePath)
$HeaderPath = [IO.Path]::GetFullPath($HeaderPath)
$SourceOutputPath = [IO.Path]::GetFullPath($SourceOutputPath)
$LockPath = [IO.Path]::GetFullPath($LockPath)

$width = 466
$height = 466
$byteCount = $width * $height * 2
$approvedNormalizedSha256 =
    'bb85223369e5c2356016b7f617678e797289e7b2227f319a90628a979ca445e2'
$expectedAssetPaths = @(
    'assets/wallpaper/wallpaper_assets.c',
    'assets/wallpaper/wallpaper_assets.h'
)
$utf8NoBom = [Text.UTF8Encoding]::new($false)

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

function ConvertTo-Utf8NoBomBytes {
    param([Parameter(Mandatory = $true)][string]$Text)

    $utf8NoBom.GetBytes($Text.Replace("`r`n", "`n"))
}

function Assert-BytesEqual {
    param(
        [Parameter(Mandatory = $true)][byte[]]$Expected,
        [Parameter(Mandatory = $true)][byte[]]$Actual,
        [Parameter(Mandatory = $true)][string]$Description
    )

    if ($Expected.Length -ne $Actual.Length) {
        throw "$Description length changed"
    }
    for ($index = 0; $index -lt $Expected.Length; $index++) {
        if ($Expected[$index] -ne $Actual[$index]) {
            throw "$Description changed at byte $index"
        }
    }
}

# Validate every caller-controlled path before creating any transaction file.
foreach ($required in @($SourcePath, $LockPath)) {
    if (-not (Test-Path -LiteralPath $required -PathType Leaf)) {
        throw "Missing Wallpaper asset generator input: $required"
    }
}
$allPaths = @($SourcePath, $HeaderPath, $SourceOutputPath, $LockPath)
for ($left = 0; $left -lt $allPaths.Count; $left++) {
    if ([string]::IsNullOrWhiteSpace($allPaths[$left])) {
        throw 'Wallpaper generator paths must not be empty'
    }
    for ($right = $left + 1; $right -lt $allPaths.Count; $right++) {
        if ([string]::Equals(
                $allPaths[$left],
                $allPaths[$right],
                [StringComparison]::OrdinalIgnoreCase)) {
            throw "Wallpaper generator paths must be distinct: $($allPaths[$left])"
        }
    }
}
foreach ($target in @($HeaderPath, $SourceOutputPath, $LockPath)) {
    $parent = Split-Path -Parent $target
    if (-not (Test-Path -LiteralPath $parent -PathType Container)) {
        throw "Wallpaper generator target directory is missing: $parent"
    }
}

# Parse and validate the complete lock contract before image conversion or writes.
try {
    $lock = Get-Content -Raw -LiteralPath $LockPath | ConvertFrom-Json
} catch {
    throw "assets-lock.json is not valid JSON: $($_.Exception.Message)"
}
if ($null -eq $lock -or
    $lock.PSObject.Properties.Name -cnotcontains 'schemaVersion' -or
    [int]$lock.schemaVersion -ne 1 -or
    $lock.PSObject.Properties.Name -cnotcontains 'assets' -or
    $null -eq $lock.assets -or
    $lock.PSObject.Properties.Name -cnotcontains 'wallpaperBuiltIn' -or
    $null -eq $lock.wallpaperBuiltIn) {
    throw 'assets-lock.json does not match schema version 1'
}

$assetEntries = @($lock.assets)
$assetPaths = @($assetEntries | ForEach-Object { [string]$_.path })
foreach ($group in @($assetPaths | Group-Object -CaseSensitive)) {
    if ($group.Count -ne 1) {
        throw "assets-lock.json contains a duplicate asset path: $($group.Name)"
    }
}
foreach ($assetPath in $expectedAssetPaths) {
    $entries = @(
        $assetEntries |
            Where-Object { [string]$_.path -ceq $assetPath }
    )
    if ($entries.Count -ne 1 -or
        [string]$entries[0].sha256 -notmatch '^[0-9a-f]{64}$') {
        throw "assets-lock.json must declare exactly one valid entry for $assetPath"
    }
}

$wallpaperLock = $lock.wallpaperBuiltIn
if ([string]$wallpaperLock.name -cne 'eepaki' -or
    [string]$wallpaperLock.sourcePath -cne
        'assets/wallpaper/source/eepaki_builtin.png' -or
    [string]$wallpaperLock.originalSourceSha256 -cne
        '281513ebc722e0a2c2e6e35cb7df93381a7315c1d6a9e954aaa5fedc0a6ffd9c' -or
    [string]$wallpaperLock.normalizedPngSha256 -notmatch '^[0-9a-f]{64}$' -or
    [string]$wallpaperLock.rgb565LeSha256 -notmatch '^[0-9a-f]{64}$' -or
    [int]$wallpaperLock.width -ne $width -or
    [int]$wallpaperLock.height -ne $height -or
    [int]$wallpaperLock.rgb565ByteCount -ne $byteCount -or
    [string]$wallpaperLock.colorFormat -cne 'RGB565' -or
    [string]$wallpaperLock.byteOrder -cne 'little-endian') {
    throw 'assets-lock.json does not declare the expected Wallpaper metadata'
}

$sourceBytes = [IO.File]::ReadAllBytes($SourcePath)
$normalizedHash = Get-Sha256Hex -Bytes $sourceBytes
if ($normalizedHash -cne $approvedNormalizedSha256) {
    throw 'Wallpaper generator accepts only the approved normalized PNG'
}

Add-Type -AssemblyName System.Drawing
$bitmap = [Drawing.Bitmap]::FromFile($SourcePath)
try {
    if ($bitmap.RawFormat.Guid -ne [Drawing.Imaging.ImageFormat]::Png.Guid) {
        throw 'Normalized Wallpaper source must be a PNG'
    }
    if ($bitmap.PixelFormat -ne
        [Drawing.Imaging.PixelFormat]::Format24bppRgb) {
        throw "Normalized Wallpaper PNG must be Format24bppRgb, got $($bitmap.PixelFormat)"
    }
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
                $rgb565[$outputOffset + 1] =
                    ($pixel565 -shr 8) -band 0xff
                $outputOffset += 2
            }
        }
    } finally {
        $bitmap.UnlockBits($bitmapData)
    }
} finally {
    $bitmap.Dispose()
}
if ($rgb565.Length -ne $byteCount) {
    throw "RGB565 output must contain exactly $byteCount bytes"
}

# Construct all target contents in memory.
$header = @'
#ifndef EEPAKI_WALLPAPER_ASSETS_H
#define EEPAKI_WALLPAPER_ASSETS_H

#include "lvgl.h"

LV_IMAGE_DECLARE(wallpaper_asset_eepaki);

#endif
'@
$headerBytes = ConvertTo-Utf8NoBomBytes -Text ($header + "`n")

$builder = [Text.StringBuilder]::new($rgb565.Length * 6)
[void]$builder.Append("#include `"wallpaper_assets.h`"`n`n")
[void]$builder.Append(
    "static const uint8_t wallpaper_asset_eepaki_map[] = {`n")
for ($index = 0; $index -lt $rgb565.Length; $index++) {
    if (($index % 16) -eq 0) {
        [void]$builder.Append('    ')
    }
    [void]$builder.Append(('0x{0:x2}' -f $rgb565[$index]))
    [void]$builder.Append(',')
    if (($index % 16) -eq 15 -or $index -eq ($rgb565.Length - 1)) {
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
$sourceOutputBytes = ConvertTo-Utf8NoBomBytes -Text (
    $builder.ToString() + "`n")
$rgb565Hash = Get-Sha256Hex -Bytes $rgb565
$wallpaperLock.normalizedPngSha256 = $normalizedHash
$wallpaperLock.rgb565LeSha256 = $rgb565Hash
foreach ($assetPath in $expectedAssetPaths) {
    $entry = @(
        $assetEntries |
            Where-Object { [string]$_.path -ceq $assetPath }
    )[0]
    if ($assetPath.EndsWith('.c', [StringComparison]::Ordinal)) {
        $entry.sha256 = Get-Sha256Hex -Bytes $sourceOutputBytes
    } else {
        $entry.sha256 = Get-Sha256Hex -Bytes $headerBytes
    }
}
$lockBytes = ConvertTo-Utf8NoBomBytes -Text (
    (($lock | ConvertTo-Json -Depth 10) + "`n"))

# Validate unique sibling temp files before replacing any target. Existing
# targets are retained as sibling backups until the complete set is installed.
$outputs = @(
    [pscustomobject]@{
        Path = $SourceOutputPath
        Bytes = $sourceOutputBytes
        Temp = "$SourceOutputPath.tmp.$([Guid]::NewGuid().ToString('N'))"
        Backup = "$SourceOutputPath.bak.$([Guid]::NewGuid().ToString('N'))"
        Existed = $false
        Replaced = $false
    },
    [pscustomobject]@{
        Path = $HeaderPath
        Bytes = $headerBytes
        Temp = "$HeaderPath.tmp.$([Guid]::NewGuid().ToString('N'))"
        Backup = "$HeaderPath.bak.$([Guid]::NewGuid().ToString('N'))"
        Existed = $false
        Replaced = $false
    },
    [pscustomobject]@{
        Path = $LockPath
        Bytes = $lockBytes
        Temp = "$LockPath.tmp.$([Guid]::NewGuid().ToString('N'))"
        Backup = "$LockPath.bak.$([Guid]::NewGuid().ToString('N'))"
        Existed = $false
        Replaced = $false
    }
)

try {
    foreach ($output in $outputs) {
        if (Test-Path -LiteralPath $output.Temp) {
            throw "Wallpaper transaction temp path already exists: $($output.Temp)"
        }
        if (Test-Path -LiteralPath $output.Backup) {
            throw "Wallpaper transaction backup path already exists: $($output.Backup)"
        }
        [IO.File]::WriteAllBytes($output.Temp, $output.Bytes)
        Assert-BytesEqual `
            -Expected $output.Bytes `
            -Actual ([IO.File]::ReadAllBytes($output.Temp)) `
            -Description "Wallpaper transaction temp $($output.Path)"
    }

    $tempLock = Get-Content -Raw -LiteralPath $outputs[2].Temp |
        ConvertFrom-Json
    if ([int]$tempLock.schemaVersion -ne 1 -or
        [string]$tempLock.wallpaperBuiltIn.normalizedPngSha256 -cne
            $normalizedHash -or
        [string]$tempLock.wallpaperBuiltIn.rgb565LeSha256 -cne
            $rgb565Hash) {
        throw 'Generated Wallpaper lock temp failed validation'
    }
    foreach ($assetPath in $expectedAssetPaths) {
        $entry = @(
            $tempLock.assets |
                Where-Object { [string]$_.path -ceq $assetPath }
        )
        if ($entry.Count -ne 1) {
            throw "Generated lock temp lost asset entry: $assetPath"
        }
        $expectedHash = if ($assetPath.EndsWith(
                '.c', [StringComparison]::Ordinal)) {
            Get-Sha256Hex -Bytes $sourceOutputBytes
        } else {
            Get-Sha256Hex -Bytes $headerBytes
        }
        if ([string]$entry[0].sha256 -cne $expectedHash) {
            throw "Generated lock temp has the wrong hash: $assetPath"
        }
    }

    foreach ($output in $outputs) {
        $output.Existed = Test-Path -LiteralPath $output.Path -PathType Leaf
        if ($output.Existed) {
            [IO.File]::Replace(
                $output.Temp, $output.Path, $output.Backup, $true)
        } else {
            [IO.File]::Move($output.Temp, $output.Path)
        }
        $output.Replaced = $true
    }
} catch {
    $generationFailure = $_
    $rollbackFailures = [Collections.Generic.List[string]]::new()
    for ($rollbackIndex = $outputs.Count - 1;
         $rollbackIndex -ge 0;
         $rollbackIndex--) {
        $output = $outputs[$rollbackIndex]
        if (-not $output.Replaced) {
            continue
        }
        try {
            if ($output.Existed) {
                if (-not (Test-Path -LiteralPath $output.Backup -PathType Leaf)) {
                    throw "missing backup $($output.Backup)"
                }
                if (Test-Path -LiteralPath $output.Path -PathType Leaf) {
                    [IO.File]::Replace(
                        $output.Backup, $output.Path, $null, $true)
                } else {
                    [IO.File]::Move($output.Backup, $output.Path)
                }
            } elseif (Test-Path -LiteralPath $output.Path -PathType Leaf) {
                Remove-Item -LiteralPath $output.Path -Force
            }
        } catch {
            $rollbackFailures.Add($_.Exception.Message)
        }
    }
    if ($rollbackFailures.Count -ne 0) {
        throw (
            "Wallpaper generation failed: $generationFailure; " +
            "rollback failed: $($rollbackFailures -join '; ')")
    }
    throw $generationFailure
} finally {
    foreach ($output in $outputs) {
        foreach ($residue in @($output.Temp, $output.Backup)) {
            if (Test-Path -LiteralPath $residue) {
                Remove-Item -LiteralPath $residue -Force
            }
        }
    }
}

Write-Output (
    "EEBADGE_WALLPAPER_ASSET_OK width=$width height=$height " +
    "bytes=$byteCount normalized_sha256=$normalizedHash " +
    "rgb565_sha256=$rgb565Hash")
