@echo off
setlocal EnableExtensions
pushd "%~dp0"
set "CMD=%~1"
if "%CMD%"=="" goto help
if /i "%CMD%"=="-h" goto help
if /i "%CMD%"=="--help" goto help
if /i "%CMD%"=="--tools" goto tools
for %%c in (--get --boot --android --status) do if /i "%CMD%"=="%%c" goto native
if /i "%CMD%"=="--build" goto linux
echo hackios: unknown command %CMD%
goto help

:native
call :python || goto fail
call :platformtools || goto fail
%PY% scripts\hackios_tool.py %*
set "RC=%ERRORLEVEL%"
popd & exit /b %RC%

:linux
where wsl >nul 2>nul || (
  echo hackios: building needs WSL 2 with Ubuntu: wsl --install -d Ubuntu. You do not need it for --get and --boot.
  goto fail
)
set "LINUXDIR="
for /f "usebackq delims=" %%p in (`wsl -e wslpath -a "%~dp0."`) do set "LINUXDIR=%%p"
wsl --cd "%LINUXDIR%" -e bash ./hackios %*
set "RC=%ERRORLEVEL%"
popd & exit /b %RC%

:tools
call :download_platformtools || goto fail
popd & exit /b 0

:python
set "PY="
where py >nul 2>nul && set "PY=py -3"
if not defined PY (
  python -c "import sys" >nul 2>nul && set "PY=python"
)
if not defined PY (
  echo hackios: Python 3 is not installed: winget install -e --id Python.Python.3.12
  exit /b 1
)
exit /b 0

:platformtools
where fastboot >nul 2>nul && where adb >nul 2>nul && exit /b 0
if exist "work\platform-tools\fastboot.exe" exit /b 0
echo hackios: adb and fastboot not found, downloading Google's platform-tools...
call :download_platformtools
exit /b %ERRORLEVEL%

:download_platformtools
if not exist work mkdir work
powershell -NoProfile -ExecutionPolicy Bypass -Command "$ProgressPreference='SilentlyContinue'; Invoke-WebRequest -UseBasicParsing 'https://dl.google.com/android/repository/platform-tools-latest-windows.zip' -OutFile 'work\platform-tools.zip'; Expand-Archive -Force 'work\platform-tools.zip' 'work'; Remove-Item 'work\platform-tools.zip'"
if not exist "work\platform-tools\fastboot.exe" (
  echo hackios: the download failed; get platform-tools from https://developer.android.com/tools/releases/platform-tools
  exit /b 1
)
exit /b 0

:help
echo.
echo   iPadOS-nabu - Xiaomi Pad 5, Windows 10 / 11
echo.
echo   hackios.bat --get       the UEFI image from the latest release
echo   hackios.bat --boot      the tablet into the UEFI image, from RAM
echo   hackios.bat --android   back to Android
echo   hackios.bat --status    what is connected and what is ready
echo   hackios.bat --build     build the UEFI image yourself (needs WSL)
echo.
popd & exit /b 0

:fail
echo hackios: stopped.
popd & exit /b 1
