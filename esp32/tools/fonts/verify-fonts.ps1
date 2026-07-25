[CmdletBinding()]
param()

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$esp32Root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
& (Join-Path $esp32Root 'tests/porting/ui-assets.test.ps1')
if ($LASTEXITCODE -ne 0) {
    exit $LASTEXITCODE
}
