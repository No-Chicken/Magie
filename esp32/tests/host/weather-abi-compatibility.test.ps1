Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$sourceRoot = Join-Path $projectRoot 'tests/host'
$buildRoot = Join-Path $projectRoot '.cache/host-tests/weather-abi'

& cmake -S $sourceRoot -B $buildRoot -G 'MinGW Makefiles' `
    "-DEEBADGE_PROJECT_ROOT=$projectRoot"
if ($LASTEXITCODE -ne 0) {
    throw "Weather ABI host configure failed with exit code $LASTEXITCODE"
}
& cmake --build $buildRoot --target weather_abi_compatibility_test
if ($LASTEXITCODE -ne 0) {
    throw "Weather ABI host build failed with exit code $LASTEXITCODE"
}

$executable = Join-Path $buildRoot 'weather_abi_compatibility_test.exe'
& $executable
if ($LASTEXITCODE -ne 0) {
    throw "Weather ABI host test failed with exit code $LASTEXITCODE"
}
