@echo off
rem Sets up the Visual C++ compiler for 32-bit (x86) code in the current cmd session.
rem Used by build.bat and tests\run.bat:   call "%ROOT%\tools\vsenv.bat" || goto :fail
rem
rem When cl.exe can already be found (a Developer Command Prompt), there is nothing to do.
rem Otherwise vswhere.exe, which every Visual Studio 2017 or newer installs, names the newest
rem installation that has the C++ build tools, and its vcvarsall.bat is run for x86.
rem The variables it sets must reach the caller, so there is no setlocal here.

where cl.exe >nul 2>nul && exit /b 0

set "SCCHELLO_INSTALLER=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer"
if not exist "%SCCHELLO_INSTALLER%\vswhere.exe" goto :no_vs
rem With the installer folder on PATH, vswhere.exe can be run by name below (a quoted path with
rem "(x86)" in it confuses for /f), and vcvarsall.bat finds it as well.
set "PATH=%PATH%;%SCCHELLO_INSTALLER%"
set "SCCHELLO_INSTALLER="

set "SCCHELLO_VC="
for /f "usebackq delims=" %%P in (`vswhere.exe -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "SCCHELLO_VC=%%P\VC\Auxiliary\Build\vcvarsall.bat"
if not defined SCCHELLO_VC goto :no_vs
if not exist "%SCCHELLO_VC%" goto :no_vs
call "%SCCHELLO_VC%" x86 >nul
set "SCCHELLO_VC="
where cl.exe >nul 2>nul && exit /b 0
echo error: cl.exe was not set up by vcvarsall.bat x86. 1>&2
exit /b 1

:no_vs
set "SCCHELLO_INSTALLER="
set "SCCHELLO_VC="
echo error: Visual Studio with C++ build tools not found. 1>&2
echo        Install Visual Studio 2022 or its Build Tools, with "Desktop development with C++". 1>&2
exit /b 1
