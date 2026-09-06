$ErrorActionPreference = 'Stop'
$repoRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../../..'))
$build = Join-Path $repoRoot 'esp32/.cache/eegf-bank-tests'
$cmake = 'C:/Program Files/CMake/bin/cmake.exe'
$ctest = 'C:/Program Files/CMake/bin/ctest.exe'
$env:PATH = 'C:/MinGW/mingw64/bin;' + $env:PATH
& $cmake -S (Join-Path $PSScriptRoot 'eegf') -B $build -G 'MinGW Makefiles' '-DCMAKE_C_COMPILER=C:/MinGW/mingw64/bin/gcc.exe'
if ($LASTEXITCODE -ne 0) { throw 'EEGF host configure failed' }
& $cmake --build $build
if ($LASTEXITCODE -ne 0) { throw 'EEGF host build failed' }
& $ctest --test-dir $build --output-on-failure
if ($LASTEXITCODE -ne 0) { throw 'EEGF host tests failed' }
