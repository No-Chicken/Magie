$ErrorActionPreference = 'Stop'
$repoRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../../..'))
& python (Join-Path $PSScriptRoot 'eegf_conformance.py')
if ($LASTEXITCODE -ne 0) { throw 'APP/FW EEGF byte conformance failed (requires existing Pillow and NumPy)' }
$build = Join-Path $repoRoot 'esp32/.cache/eegf-conformance-tests'
$cmake = 'C:/Program Files/CMake/bin/cmake.exe'
$ctest = 'C:/Program Files/CMake/bin/ctest.exe'
$savedPath = $env:PATH
try {
    $env:PATH = 'C:/MinGW/mingw64/bin;' + $env:PATH
    & $cmake -S (Join-Path $PSScriptRoot 'eegf') -B $build -G 'MinGW Makefiles' '-DCMAKE_C_COMPILER=C:/MinGW/mingw64/bin/gcc.exe'
    if ($LASTEXITCODE -ne 0) { throw 'EEGF conformance configure failed' }
    & $cmake --build $build --target eegf-fixture-reader
    if ($LASTEXITCODE -ne 0) { throw 'EEGF fixture reader build failed' }
    & $ctest --test-dir $build -R '^fixture-' --output-on-failure
    if ($LASTEXITCODE -ne 0) { throw 'Production gif_bank rejected shared positive fixture' }
} finally { $env:PATH = $savedPath }
Write-Output 'EEGF_SHARED_FIXTURES_OK native_positive=5 device_access=0'
