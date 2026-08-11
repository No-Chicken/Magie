[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$Port,
    [int]$Baud = 115200
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'common.ps1')

$projectRoot = Get-EEBadgeProjectRoot
$lock = Read-EEBadgeEnvironmentLock -ProjectRoot $projectRoot
$layout = Get-EEBadgeEnvironmentLayout -ProjectRoot $projectRoot
$commit = Get-EEBadgeGitCommit -ProjectRoot $projectRoot
$sourceDigest = Get-EEBadgeSourceDigest -ProjectRoot $projectRoot
$manifest = Get-ValidatedEEBadgeBuildManifest `
    -ManifestPath $layout.ManifestPath -ExpectedProjectRoot $projectRoot `
    -ExpectedGitCommit $commit -ExpectedSourceDigest $sourceDigest
$device = Resolve-EEBadgeSerialPort -RequestedPort $Port `
    -Candidates @(Get-EEBadgeSerialCandidates)
Enter-EEBadgeIdfEnvironment -ProjectRoot $projectRoot `
    -Lock $lock -Layout $layout

$elf = @(
    $manifest.artifacts |
        Where-Object { [string]$_.path -like '*\eebadge.elf' }
).path
if (@($elf).Count -ne 1) {
    throw 'Build manifest does not identify one application ELF'
}
$elfPath = [string]$elf
$python = (Get-Command python.exe -ErrorAction Stop).Source
$monitor = Join-Path $layout.IdfPath 'tools/idf_monitor.py'
Invoke-EEBadgeExternal -Name 'serial monitor' -Command {
    & $python $monitor -p $device.Port -b $Baud $elfPath
}
