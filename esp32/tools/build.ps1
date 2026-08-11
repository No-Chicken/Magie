[CmdletBinding()]
param(
    [switch]$Clean
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'common.ps1')

$projectRoot = Get-EEBadgeProjectRoot
$lock = Read-EEBadgeEnvironmentLock -ProjectRoot $projectRoot
$layout = Get-EEBadgeEnvironmentLayout -ProjectRoot $projectRoot
$commit = Get-EEBadgeGitCommit -ProjectRoot $projectRoot
$sourceBefore = Get-EEBadgeSourceDigest -ProjectRoot $projectRoot

New-EEBadgeWorkspaceDirectory `
    -ProjectRoot $projectRoot -Path $layout.BuildRoot | Out-Null
New-EEBadgeWorkspaceDirectory `
    -ProjectRoot $projectRoot -Path $layout.ArtifactsRoot | Out-Null
Enter-EEBadgeIdfEnvironment -ProjectRoot $projectRoot `
    -Lock $lock -Layout $layout

$python = (Get-Command python.exe -ErrorAction Stop).Source
$idfPy = Join-Path $layout.IdfPath 'tools/idf.py'
if ($Clean -and (Test-Path -LiteralPath $layout.BuildRoot)) {
    Invoke-EEBadgeExternal -Name 'ESP-IDF fullclean' -Command {
        & $python $idfPy -B $layout.BuildRoot fullclean
    }
}
Invoke-EEBadgeExternal -Name 'ESP-IDF build' -Command {
    & $python $idfPy -B $layout.BuildRoot build
}

$sourceAfter = Get-EEBadgeSourceDigest -ProjectRoot $projectRoot
if ($sourceBefore -cne $sourceAfter) {
    throw 'Source changed while the firmware was building; refusing to publish a manifest'
}

New-EEBadgeBuildManifest -ProjectRoot $projectRoot `
    -BuildRoot $layout.BuildRoot -GitCommit $commit `
    -SourceDigest $sourceAfter -OutputPath $layout.ManifestPath | Out-Null
$validated = Get-ValidatedEEBadgeBuildManifest `
    -ManifestPath $layout.ManifestPath -ExpectedProjectRoot $projectRoot `
    -ExpectedGitCommit $commit -ExpectedSourceDigest $sourceAfter
$application = @(
    $validated.artifacts |
        Where-Object { [string]$_.path -like '*\eebadge.bin' }
)
if ($application.Count -ne 1) {
    throw 'Could not identify the application image in the build manifest'
}

Write-Output (
    "EEBADGE_BUILD_OK app=$($application[0].path) " +
    "size=$($application[0].size) sha256=$($application[0].sha256)")
