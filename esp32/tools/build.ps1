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

$profile = switch ($Board) {
    'eebadge_v1' {
        [pscustomobject]@{
            BuildRoot = Join-Path $projectRoot 'build-v1'
            Sdkconfig = Join-Path $projectRoot 'sdkconfig.v1'
            Overlay = Join-Path $projectRoot 'sdkconfig.defaults.eebadge_v1'
            Manifest = Join-Path $layout.ArtifactsRoot 'build-manifest-v1.json'
        }
    }
    'eebadge_s3' {
        [pscustomobject]@{
            BuildRoot = Join-Path $projectRoot 'build-s3'
            Sdkconfig = Join-Path $projectRoot 'sdkconfig.s3'
            Overlay = Join-Path $projectRoot 'sdkconfig.defaults.eebadge_s3'
            Manifest = Join-Path $layout.ArtifactsRoot 'build-manifest-s3.json'
        }
    }
}
$profile.BuildRoot = Assert-EEBadgeWorkspacePath `
    -ProjectRoot $projectRoot -Path $profile.BuildRoot
$profile.Sdkconfig = Assert-EEBadgeWorkspacePath `
    -ProjectRoot $projectRoot -Path $profile.Sdkconfig
$profile.Overlay = Assert-EEBadgeWorkspacePath `
    -ProjectRoot $projectRoot -Path $profile.Overlay
$profile.Manifest = Assert-EEBadgeWorkspacePath `
    -ProjectRoot $projectRoot -Path $profile.Manifest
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

New-EEBadgeBuildManifest -ProjectRoot $projectRoot `
    -BuildRoot $profile.BuildRoot -GitCommit $commit `
    -SourceDigest $sourceAfter -OutputPath $profile.Manifest | Out-Null
$validated = Get-ValidatedEEBadgeBuildManifest `
    -ManifestPath $profile.Manifest -ExpectedProjectRoot $projectRoot `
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
    "size=$($application[0].size) sha256=$($application[0].sha256)")
