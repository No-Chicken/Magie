[CmdletBinding()]
param(
    [string]$Port
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'common.ps1')

$projectRoot = Get-EEBadgeProjectRoot
$lock = Read-EEBadgeEnvironmentLock -ProjectRoot $projectRoot
$layout = Get-EEBadgeEnvironmentLayout -ProjectRoot $projectRoot
Assert-EEBadgeIdfCheckout -Lock $lock -Layout $layout
Enter-EEBadgeIdfEnvironment -ProjectRoot $projectRoot `
    -Lock $lock -Layout $layout

$python = (Get-Command python.exe -ErrorAction Stop).Source
$idfPy = Join-Path $layout.IdfPath 'tools/idf.py'
$version = (& $python $idfPy --version)
if ($LASTEXITCODE -ne 0) {
    throw 'Project-local ESP-IDF is not executable'
}

$device = $null
if (-not [string]::IsNullOrWhiteSpace($Port)) {
    $device = Resolve-EEBadgeSerialPort -RequestedPort $Port `
        -Candidates @(Get-EEBadgeSerialCandidates)
}

Write-Output "EEBADGE_DOCTOR_OK target=$($lock.target) idf=$($version.Trim())"
if ($null -ne $device) {
    Write-Output "EEBADGE_DEVICE_OK port=$($device.Port) instance=$($device.InstanceId)"
}
