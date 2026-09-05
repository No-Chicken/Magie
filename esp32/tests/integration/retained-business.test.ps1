Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$sourceRoot = Join-Path $projectRoot 'tests/host'
$buildRoot = Join-Path $projectRoot '.cache/main-business-tests'

# Reuse the unchanged domain/typed-event assertions. The other targets in
# this historical CMake project exercise the retired Launcher/EEPA runtime.
& cmake -S $sourceRoot -B $buildRoot -G 'MinGW Makefiles' `
    "-DEEBADGE_PROJECT_ROOT=$projectRoot"
if ($LASTEXITCODE -ne 0) { throw 'Business test configuration failed' }
& cmake --build $buildRoot --target app_bridge_test domain_models_test --parallel 8
if ($LASTEXITCODE -ne 0) { throw 'Business test build failed' }
foreach ($target in @('app_bridge_test', 'domain_models_test')) {
    & (Join-Path $buildRoot ($target + '.exe'))
    if ($LASTEXITCODE -ne 0) { throw "Business test failed: $target" }
}
Write-Output 'EEBADGE_RETAINED_BUSINESS_OK targets=2'
