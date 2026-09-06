@echo off
setlocal
call "C:\Program Files\Microsoft Visual Studio\18\Insiders\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
set "PATH=C:\Espressif\tools\cmake\4.0.3\bin;C:\Espressif\tools\ninja\1.12.1;%PATH%"
cd /d "%~dp0\..\.."
cmake -S tools/ui_tests -B build/ui_tests -G Ninja -DCMAKE_BUILD_TYPE=Debug
if errorlevel 1 exit /b 1
cmake --build build/ui_tests -j 8
if errorlevel 1 exit /b 1
build\ui_tests\ble_stop_tests.exe
if errorlevel 1 exit /b 1
build\ui_tests\settings_tests.exe
if errorlevel 1 exit /b 1
build\ui_tests\menu_service_tests.exe
if errorlevel 1 exit /b 1
build\ui_tests\ui_tests.exe
if errorlevel 1 exit /b 1
build\ui_tests\asset_picker_tests.exe
if errorlevel 1 exit /b 1
build\ui_tests\assets_service_tests.exe
exit /b %errorlevel%
