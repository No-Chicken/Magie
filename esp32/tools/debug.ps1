[CmdletBinding()]
param(
    [ValidateSet('eebadge_v1', 'eebadge_s3')]
    [string]$Board = 'eebadge_v1',
    [switch]$StartGdb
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
Enter-EEBadgeIdfEnvironment -ProjectRoot $projectRoot `
    -Lock $lock -Layout $layout

$elf = @(
    $manifest.artifacts |
        Where-Object { [string]$_.path -like '*\eebadge.elf' }
).path
if (@($elf).Count -ne 1) {
    throw 'Build manifest does not identify one application ELF'
}
$openocd = (Get-Command openocd.exe -ErrorAction Stop).Source
$openocdProcess = Start-Process -FilePath $openocd `
    -ArgumentList @(
        '-f', 'board/esp32s3-builtin.cfg'
    ) -PassThru -WindowStyle Hidden
try {
    if ($StartGdb) {
        $gdb = (Get-Command xtensa-esp32s3-elf-gdb.exe -ErrorAction Stop).Source
        & $gdb -ex 'target remote :3333' -ex 'monitor reset halt' [string]$elf
        if ($LASTEXITCODE -ne 0) {
            throw "GDB failed with exit code $LASTEXITCODE"
        }
    } else {
        Write-Output "EEBADGE_OPENOCD_OK pid=$($openocdProcess.Id) port=3333"
        $openocdProcess.WaitForExit()
    }
} finally {
    if (-not $openocdProcess.HasExited) {
        Stop-Process -Id $openocdProcess.Id -Force
        $openocdProcess.WaitForExit()
    }
    $openocdProcess.Dispose()
}
