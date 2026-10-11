@echo off
setlocal
set PYTHONUTF8=1
chcp 65001 >nul
for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "UI_TEST_VS=%%i"
if not defined UI_TEST_VS exit /b 1
call "%UI_TEST_VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
cd /d "%~dp0\..\.."
if not defined HOST_TEST_PYTHON set "HOST_TEST_PYTHON=C:/Espressif/tools/python/v6.1/venv/Scripts/python.exe"
"%HOST_TEST_PYTHON%" components/ui/i18n/gen_i18n.py components/ui/i18n/strings.csv components/ui/common
if errorlevel 1 exit /b 1
cmake -S tests/host -B build/host-tests -G "NMake Makefiles" -DPython3_EXECUTABLE="%HOST_TEST_PYTHON%" -DCMAKE_BUILD_TYPE=Debug -DCMAKE_C_FLAGS_DEBUG="/Od /Z7 /RTC1" -DCMAKE_CXX_FLAGS_DEBUG="/Od /Z7 /RTC1"
if errorlevel 1 exit /b 1
cmake --build build/host-tests
if errorlevel 1 exit /b 1
ctest --test-dir build/host-tests --output-on-failure
exit /b %errorlevel%
