Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
. (Join-Path $projectRoot 'tools/common.ps1')

$architecturePath = Join-Path (
    Split-Path -Parent $projectRoot) 'docs/architecture/firmware-architecture.md'
$architectureText = [IO.File]::ReadAllText(
    $architecturePath, [Text.Encoding]::UTF8)
if (-not $architectureText.Contains(
        'Normal build and flash workflows never invoke erase_flash; ' +
        'normal upgrades preserve NVS and SPIFFS')) {
    throw 'Missing normal-upgrade erase_flash architecture contract'
}

$candidates = @(
    [pscustomobject]@{
        Port = 'COM3'
        Supported = $true
        InstanceId = 'USB\VID_303A&PID_1001\A'
    },
    [pscustomobject]@{
        Port = 'COM8'
        Supported = $false
        InstanceId = 'USB\VID_1234&PID_5678\B'
    }
)
$resolved = Resolve-EEBadgeSerialPort -RequestedPort 'COM3' -Candidates $candidates
if ($resolved.Port -cne 'COM3') {
    throw 'Explicit supported port was not resolved'
}

$rejectedUnsupported = $false
try {
    Resolve-EEBadgeSerialPort -RequestedPort 'COM8' -Candidates $candidates |
        Out-Null
} catch {
    $rejectedUnsupported = $true
}
if (-not $rejectedUnsupported) {
    throw 'Unsupported explicit port was accepted'
}

$ambiguous = @(
    $candidates[0],
    [pscustomobject]@{
        Port = 'COM4'
        Supported = $true
        InstanceId = 'USB\VID_303A&PID_1001\C'
    }
)
$rejectedAmbiguous = $false
try {
    Resolve-EEBadgeSerialPort -Candidates $ambiguous | Out-Null
} catch {
    $rejectedAmbiguous = $true
}
if (-not $rejectedAmbiguous) {
    throw 'Automatic port selection accepted multiple supported devices'
}

foreach ($scriptName in @('flash.ps1', 'monitor.ps1', 'debug.ps1')) {
    $path = Join-Path $projectRoot "tools/$scriptName"
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
        throw "Missing device workflow: $scriptName"
    }
    $text = [IO.File]::ReadAllText($path, [Text.Encoding]::UTF8)
    if ($text -match '(?i)idf\.py[^\r\n]*(?:build|flash)') {
        throw "$scriptName contains an implicit build or idf.py flash path"
    }
    if (-not $text.Contains('Get-ValidatedEEBadgeBuildManifest')) {
        throw "$scriptName must validate the content-addressed manifest"
    }
    if ($text -match '(?i)\berase_flash\b') {
        throw "$scriptName must preserve NVS and SPIFFS during normal upgrades"
    }
    foreach ($required in @(
        '[ValidateSet(''eebadge_v1'', ''eebadge_s3'')]',
        'Get-EEBadgeBoardProfile',
        '-Board $Board',
        '$profile.ManifestPath',
        '-ExpectedBuildRoot $profile.BuildRoot'
    )) {
        if (-not $text.Contains($required)) {
            throw "$scriptName must select profile artifacts through $required"
        }
    }
    if ($text.Contains('$layout.ManifestPath')) {
        throw "$scriptName still consumes the obsolete single-profile manifest"
    }
}

$flashText = [IO.File]::ReadAllText(
    (Join-Path $projectRoot 'tools/flash.ps1'), [Text.Encoding]::UTF8)
if (-not $flashText.Contains('$profile.BuildRoot') -or
    $flashText.Contains('$layout.BuildRoot')) {
    throw 'flash.ps1 must resolve relative flash entries from the selected profile build'
}

foreach ($scriptName in @(
    'build.ps1', 'flash.ps1', 'monitor.ps1', 'debug.ps1'
)) {
    $text = [IO.File]::ReadAllText(
        (Join-Path $projectRoot "tools/$scriptName"),
        [Text.Encoding]::UTF8)
    if ($text -match '(?i)\berase_flash\b') {
        throw "$scriptName may not erase persistence in a normal workflow"
    }
}

$monitorText = [IO.File]::ReadAllText(
    (Join-Path $projectRoot 'tools/monitor.ps1'),
    [Text.Encoding]::UTF8)
if ($monitorText -match '-b\s+\$Baud\s+\[string\]\$elf') {
    throw 'monitor.ps1 passes a PowerShell cast expression as a literal ELF argument'
}

Write-Output 'EEBADGE_DEVICE_SAFETY_OK implicit_build=0 ambiguous_rejected=1'
