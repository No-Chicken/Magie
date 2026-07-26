Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$sourceRoot = Join-Path $projectRoot 'tests/host'
$buildRoot = Join-Path $projectRoot '.cache/host-tests/weather-scene-mapping'

& cmake -S $sourceRoot -B $buildRoot -G 'MinGW Makefiles' `
    "-DEEBADGE_PROJECT_ROOT=$projectRoot"
if ($LASTEXITCODE -ne 0) {
    throw "Weather scene mapping configure failed with exit code $LASTEXITCODE"
}
& cmake --build $buildRoot --target weather_scene_mapping_test
if ($LASTEXITCODE -ne 0) {
    throw "Weather scene mapping build failed with exit code $LASTEXITCODE"
}

$executable = Join-Path $buildRoot 'weather_scene_mapping_test.exe'
& $executable
if ($LASTEXITCODE -ne 0) {
    throw "Weather scene mapping test failed with exit code $LASTEXITCODE"
}
