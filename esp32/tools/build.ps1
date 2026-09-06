[CmdletBinding()]
param(
    [ValidateSet('eebadge_v1', 'eebadge_s3')]
    [string]$Board = 'eebadge_v1',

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

$profile = Get-EEBadgeBoardProfile -ProjectRoot $projectRoot -Board $Board
$sdkconfigDefaults = @(
    (Join-Path $projectRoot 'sdkconfig.defaults'),
    (Join-Path $projectRoot 'sdkconfig.defaults.esp32s3'),
    $profile.Overlay
) -join ';'

$buildExisted = Test-Path -LiteralPath $profile.BuildRoot
New-EEBadgeWorkspaceDirectory `
    -ProjectRoot $projectRoot -Path $profile.BuildRoot | Out-Null
New-EEBadgeWorkspaceDirectory `
    -ProjectRoot $projectRoot -Path $layout.ArtifactsRoot | Out-Null
Enter-EEBadgeIdfEnvironment -ProjectRoot $projectRoot `
    -Lock $lock -Layout $layout

$python = (Get-Command python.exe -ErrorAction Stop).Source
$idfPy = Join-Path $layout.IdfPath 'tools/idf.py'
if ($Clean -and $buildExisted) {
    Invoke-EEBadgeExternal -Name 'ESP-IDF fullclean' -Command {
        & $python $idfPy -C $projectRoot -B $profile.BuildRoot `
            -D "EEBADGE_BOARD_PROFILE=$Board" `
            -D "SDKCONFIG=$($profile.Sdkconfig)" `
            -D "SDKCONFIG_DEFAULTS=$sdkconfigDefaults" fullclean
    }
}
Invoke-EEBadgeExternal -Name 'ESP-IDF build' -Command {
    & $python $idfPy -C $projectRoot -B $profile.BuildRoot `
        -D "EEBADGE_BOARD_PROFILE=$Board" `
        -D "SDKCONFIG=$($profile.Sdkconfig)" `
        -D "SDKCONFIG_DEFAULTS=$sdkconfigDefaults" build
}

$sourceAfter = Get-EEBadgeSourceDigest -ProjectRoot $projectRoot
if ($sourceBefore -cne $sourceAfter) {
    throw 'Source changed while the firmware was building; refusing to publish a manifest'
}

$otaPlan = Get-EEBadgeValidatedOtaFlashPlan -ProjectRoot $projectRoot -BuildRoot $profile.BuildRoot

New-EEBadgeBuildManifest -ProjectRoot $projectRoot `
    -BuildRoot $profile.BuildRoot -GitCommit $commit `
    -SourceDigest $sourceAfter -OutputPath $profile.ManifestPath | Out-Null
$validated = Get-ValidatedEEBadgeBuildManifest `
    -ManifestPath $profile.ManifestPath -ExpectedProjectRoot $projectRoot `
    -ExpectedBuildRoot $profile.BuildRoot `
    -ExpectedGitCommit $commit -ExpectedSourceDigest $sourceAfter
$application = @(
    $validated.artifacts |
        Where-Object { [string]$_.path -like '*\eebadge.bin' }
)
if ($application.Count -ne 1) {
    throw 'Could not identify the application image in the build manifest'
}

Write-Output (
    "EEBADGE_BUILD_OK board=$Board app=$($application[0].path) " +
    "size=$($application[0].size) slot_capacity=$($otaPlan.SlotCapacity) app_offset=$($otaPlan.ApplicationOffset) sha256=$($application[0].sha256)")
