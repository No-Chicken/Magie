[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$Port,
    [ValidateSet('eebadge_v1', 'eebadge_s3')]
    [string]$Board = 'eebadge_v1',
    [int]$Baud = 460800
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'common.ps1')

$projectRoot = Get-EEBadgeProjectRoot
$lock = Read-EEBadgeEnvironmentLock -ProjectRoot $projectRoot
$layout = Get-EEBadgeEnvironmentLayout -ProjectRoot $projectRoot
$profile = Get-EEBadgeBoardProfile -ProjectRoot $projectRoot -Board $Board
$commit = Get-EEBadgeGitCommit -ProjectRoot $projectRoot
$sourceDigest = Get-EEBadgeSourceDigest -ProjectRoot $projectRoot
$manifest = Get-ValidatedEEBadgeBuildManifest `
    -ManifestPath $profile.ManifestPath -ExpectedProjectRoot $projectRoot `
    -ExpectedBuildRoot $profile.BuildRoot `
    -ExpectedGitCommit $commit -ExpectedSourceDigest $sourceDigest

$device = Resolve-EEBadgeSerialPort -RequestedPort $Port `
    -Candidates @(Get-EEBadgeSerialCandidates)
Enter-EEBadgeIdfEnvironment -ProjectRoot $projectRoot `
    -Lock $lock -Layout $layout
$python = (Get-Command python.exe -ErrorAction Stop).Source

$flasherPath = @(
    $manifest.artifacts |
        Where-Object { [string]$_.path -like '*\flasher_args.json' }
).path
if (@($flasherPath).Count -ne 1) {
    throw 'Build manifest does not identify one flasher_args.json'
}
$flasher = [IO.File]::ReadAllText(
    [string]$flasherPath, [Text.Encoding]::UTF8) | ConvertFrom-Json

$chip = if ($flasher.extra_esptool_args.chip) {
    [string]$flasher.extra_esptool_args.chip
} else {
    'esp32s3'
}
$before = if ($flasher.extra_esptool_args.before) {
    [string]$flasher.extra_esptool_args.before
} else {
    'default_reset'
}
$after = if ($flasher.extra_esptool_args.after) {
    [string]$flasher.extra_esptool_args.after
} else {
    'hard_reset'
}
$arguments = [Collections.Generic.List[string]]::new()
foreach ($value in @(
    '--chip', $chip,
    '--port', [string]$device.Port,
    '--baud', [string]$Baud,
    '--before', $before,
    '--after', $after,
    'write_flash',
    '--flash_mode', [string]$flasher.flash_settings.flash_mode,
    '--flash_freq', [string]$flasher.flash_settings.flash_freq,
    '--flash_size', [string]$flasher.flash_settings.flash_size
)) {
    $arguments.Add($value)
}

$flashEntries = @(
    $flasher.flash_files.PSObject.Properties |
        Sort-Object {
            [Convert]::ToInt64($_.Name.Substring(2), 16)
        }
)
if ($flashEntries.Count -ne 3) {
    throw "Expected exactly three flash images, found $($flashEntries.Count)"
}
foreach ($entry in $flashEntries) {
    $image = Assert-EEBadgeWorkspacePath -ProjectRoot $projectRoot `
        -Path (Join-Path $profile.BuildRoot ([string]$entry.Value))
    if (-not (Test-Path -LiteralPath $image -PathType Leaf)) {
        throw "Missing flash image: $image"
    }
    $arguments.Add([string]$entry.Name)
    $arguments.Add($image)
}

Invoke-EEBadgeExternal -Name 'esptool flash' -Command {
    & $python -m esptool @arguments
}
Write-Output "EEBADGE_FLASH_OK board=$Board port=$($device.Port) commit=$commit"
