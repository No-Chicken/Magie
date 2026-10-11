@echo off
REM ESP-IDF 6.1 build entry: activates the EIM environment, forces a UTF-8 console,
REM then passes all arguments to idf.py.
REM Usage (from esp32\): tools\dev\idf.cmd -B build-s31-v2 build
REM If EIM is installed elsewhere, set EEBADGE_IDF_PROFILE to Microsoft.v6.1_profile.bat.
REM UTF-8: idf.py writes compiler output in the console code page; on a GBK console a
REM stray non-GBK character in third-party sources aborts an otherwise good build.
setlocal
chcp 65001 >nul
set PYTHONIOENCODING=utf-8
set MSYSTEM=
if not defined EEBADGE_IDF_PROFILE set "EEBADGE_IDF_PROFILE=C:\Espressif\tools\Microsoft.v6.1_profile.bat"
if not exist "%EEBADGE_IDF_PROFILE%" (
    echo ESP-IDF v6.1 EIM activation script not found: %EEBADGE_IDF_PROFILE%
    exit /b 1
)
call "%EEBADGE_IDF_PROFILE%" >nul
REM EIM mixes path separators; normalize before checking the venv.
set "IDF_PYTHON_ENV_PATH=%IDF_PYTHON_ENV_PATH:/=\%"
if not exist "%IDF_PYTHON_ENV_PATH%\Scripts\python.exe" (
    echo ESP-IDF Python environment is missing: %IDF_PYTHON_ENV_PATH%
    exit /b 1
)
cd /d "%~dp0..\.."
"%IDF_PYTHON_ENV_PATH%\Scripts\python.exe" "%IDF_PATH%\tools\idf.py" %*
exit /b %errorlevel%
