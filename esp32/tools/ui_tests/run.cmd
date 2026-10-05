@echo off
setlocal
set PYTHONUTF8=1
for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "UI_TEST_VS=%%i"
if not defined UI_TEST_VS exit /b 1
call "%UI_TEST_VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
cd /d "%~dp0\..\.."
python components/ui/i18n/gen_i18n.py components/ui/i18n/strings.csv components/ui/common
if errorlevel 1 exit /b 1
cmake -S tools/ui_tests -B build/ui_tests -G "NMake Makefiles" -DCMAKE_BUILD_TYPE=Debug
if errorlevel 1 exit /b 1
cmake --build build/ui_tests
if errorlevel 1 exit /b 1
build\ui_tests\startup_anim_tests.exe
if errorlevel 1 exit /b 1
build\ui_tests\ble_stop_tests.exe
if errorlevel 1 exit /b 1
build\ui_tests\ble_management_tests.exe
if errorlevel 1 exit /b 1
build\ui_tests\settings_tests.exe
if errorlevel 1 exit /b 1
build\ui_tests\ota_session_tests.exe
if errorlevel 1 exit /b 1
build\ui_tests\ota_wire_tests.exe
if errorlevel 1 exit /b 1
build\ui_tests\device_info_tests.exe
if errorlevel 1 exit /b 1
build\ui_tests\power_service_tests.exe
if errorlevel 1 exit /b 1
build\ui_tests\low_power_tests.exe
if errorlevel 1 exit /b 1
build\ui_tests\app_draw_tests.exe
if errorlevel 1 exit /b 1
build\ui_tests\draw_prefix_tests.exe
if errorlevel 1 exit /b 1
build\ui_tests\ui_tests.exe
if errorlevel 1 exit /b 1
build\ui_tests\asset_picker_tests.exe
if errorlevel 1 exit /b 1
build\ui_tests\assets_service_tests.exe
exit /b %errorlevel%
