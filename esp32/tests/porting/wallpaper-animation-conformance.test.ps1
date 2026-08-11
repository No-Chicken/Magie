Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$testPath = Join-Path $projectRoot 'tests/host/eepa_conformance_test.py'
& python $testPath
if ($LASTEXITCODE -ne 0) {
    throw "EEPA conformance tests failed with exit code $LASTEXITCODE"
}

Write-Output 'EEBADGE_EEPA_CONFORMANCE_OK canonical_packbits=firmware-aligned'
