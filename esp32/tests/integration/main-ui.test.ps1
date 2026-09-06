Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$buildRoot = Join-Path $projectRoot '.cache/main-ui-tests'
$cmake = (Get-Command cmake -ErrorAction Stop).Source
$python = (Get-Command python -ErrorAction Stop).Source
$generator = if ($env:CMAKE_GENERATOR) { $env:CMAKE_GENERATOR } else { 'MinGW Makefiles' }

& $python (Join-Path $projectRoot 'components/ui/i18n/gen_i18n.py') `
    (Join-Path $projectRoot 'components/ui/i18n/strings.csv') `
    (Join-Path $projectRoot 'components/ui/common')
if ($LASTEXITCODE -ne 0) { throw 'Main UI translation generation failed' }
& $cmake -S (Join-Path $projectRoot 'tools/ui_tests') -B $buildRoot `
    -G $generator -DCMAKE_BUILD_TYPE=Debug
if ($LASTEXITCODE -ne 0) { throw 'Main UI test configuration failed' }
& $cmake --build $buildRoot --parallel 8
if ($LASTEXITCODE -ne 0) { throw 'Main UI test build failed' }

# These run the production main page/sheet/menu code against real LVGL, and
# production service bodies against explicit platform fakes.
$executables = @(
    'ble_stop_tests', 'settings_tests', 'ui_tests',
    'asset_picker_tests', 'assets_service_tests'
)
foreach ($name in $executables) {
    $executable = Join-Path $buildRoot ($name + '.exe')
    if (-not (Test-Path -LiteralPath $executable)) {
        throw "Missing main regression executable: $executable"
    }
    & $executable
    if ($LASTEXITCODE -ne 0) { throw "Main regression failed: $name" }
}
Write-Output "EEBADGE_MAIN_UI_OK executables=$($executables.Count) lvgl=real"
