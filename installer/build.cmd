@echo off
rem Builds installer\A3D-STEP-Preview-<version>-setup.exe
rem Needs NSIS 3 (makensis.exe) in PATH, or set MAKENSIS=<full path to makensis.exe>.
rem Binaries must be built first: build-win\ (build.sh) and build-msvc\ (scripts\windows\build-all.cmd).
setlocal
cd /d "%~dp0"
if not defined MAKENSIS set "MAKENSIS=makensis"
set /p VERSION=<..\VERSION

powershell -NoProfile -ExecutionPolicy Bypass -File collect-payload.ps1 %*
if errorlevel 1 exit /b 1

"%MAKENSIS%" /INPUTCHARSET UTF8 /DVERSION=%VERSION% installer.nsi
