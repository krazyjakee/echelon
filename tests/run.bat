@echo off
rem Builds and runs the self-contained MSVC test suite for SCCOnline.
rem Expects out\SCCOnline.asi, .ini, .lang from build.bat.

setlocal EnableExtensions

set "ROOT=%~dp0.."
set "OUT=%ROOT%\out"
set "TOBJ=%OUT%\test"
pushd "%ROOT%" || exit /b 1

call "%ROOT%\tools\stem.bat" "%ROOT%" || goto :fail
call "%ROOT%\tools\vsenv.bat" || goto :fail

if not exist "%OUT%\%STEM%.asi" (
    echo error: run build.bat first; out\%STEM%.asi is missing. 1>&2
    goto :fail
)

if exist "%TOBJ%" rd /s /q "%TOBJ%"
mkdir "%TOBJ%" || goto :fail

cl /nologo /std:c++20 /utf-8 /permissive- /W4 /wd4100 /EHsc /MT ^
   /DWIN32_LEAN_AND_MEAN /DNOMINMAX /D_WIN32_WINNT=0x0601 /D_WINSOCK_DEPRECATED_NO_WARNINGS ^
   /I"src" tests\online_test.cpp ^
   /Fo"%TOBJ%\\" /Fe"%TOBJ%\online_test.exe" ^
   /link /MACHINE:X86 ws2_32.lib user32.lib
if errorlevel 1 goto :fail

copy /y "%OUT%\%STEM%.asi" "%TOBJ%\" >nul || goto :fail
copy /y "%OUT%\%STEM%.ini" "%TOBJ%\" >nul || goto :fail
copy /y "%OUT%\%STEM%.lang" "%TOBJ%\" >nul || goto :fail

echo === Running online_test.exe
"%TOBJ%\online_test.exe"
if errorlevel 1 goto :fail

echo === Running manifest validation
python -I "%ROOT%\tools\manifest.py" "%OUT%" "%TOBJ%\mods.json" "krazyjakee/scc-online"
if errorlevel 1 goto :fail

echo PASS all Windows tests
popd
exit /b 0

:fail
popd
exit /b 1
