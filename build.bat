@echo off
rem Builds SCCOnline and everything an SCC Mod Manager release needs.
rem <stem> is the name of the one INI beside this file with a ;@mod line (SCCOnline.ini -> SCCOnline).
rem
rem   out\<stem>.asi, .ini, .lang    what goes into the game's src\system\scripts\ folder
rem   out\release\<stem>.zip         those three files at the zip root (the release asset)
rem   out\release\mods.json          the mod list SCC Mod Manager reads from a release
rem
rem Needs Visual Studio 2022 (or its Build Tools) with the C++ x86/x64 tools, and Python 3.
rem The BLAKE3 hash in mods.json needs "python -m pip install blake3".
rem Exits non-zero on the first failure.

setlocal EnableExtensions

set "REPO=krazyjakee/scc-online"
if defined GITHUB_REPOSITORY set "REPO=%GITHUB_REPOSITORY%"

set "ROOT=%~dp0"
set "ROOT=%ROOT:~0,-1%"
set "OUT=%ROOT%\out"
set "OBJ=%OUT%\obj"
set "REL=%OUT%\release"
pushd "%ROOT%" || exit /b 1

call "%ROOT%\tools\stem.bat" "%ROOT%" || goto :fail
call "%ROOT%\tools\vsenv.bat" || goto :fail
where python.exe >nul 2>nul || goto :no_python

set "VERSION="
if exist "%ROOT%\VERSION" for /f "usebackq tokens=1" %%V in ("%ROOT%\VERSION") do if not defined VERSION set "VERSION=%%V"
if not defined VERSION (
    echo error: VERSION is missing or empty. 1>&2
    goto :fail
)
echo === %STEM% %VERSION% for %REPO%

rem ---- Clean -------------------------------------------------------------------------------------
if exist "%OBJ%" rd /s /q "%OBJ%"
if exist "%REL%" rd /s /q "%REL%"
for %%E in (asi ini lang) do if exist "%OUT%\%STEM%.%%E" del /q "%OUT%\%STEM%.%%E"
mkdir "%OBJ%" || goto :fail
mkdir "%REL%" || goto :fail

rem ---- Compile MinHook (C, x86) ------------------------------------------------------------------
cl /nologo /c /O1 /Oi /GL /Gy /Gw /GS- /MT /Brepro /DNDEBUG ^
   /DWIN32_LEAN_AND_MEAN /DNOMINMAX /D_WIN32_WINNT=0x0601 ^
   /I"third_party\minhook\include" ^
   third_party\minhook\src\buffer.c ^
   third_party\minhook\src\hook.c ^
   third_party\minhook\src\trampoline.c ^
   third_party\minhook\src\hde\hde32.c ^
   /Fo"%OBJ%\\"
if errorlevel 1 goto :fail

rem ---- Compile SCCOnline (C++20, x86 DLL renamed .asi) -------------------------------------------
cl /nologo /std:c++20 /utf-8 /permissive- /W4 /wd4100 /O1 /Oi /GL /Gy /Gw /GR- /EHsc /MT ^
   /Brepro /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX /D_WIN32_WINNT=0x0601 ^
   /DSCCONLINE_VERSION=\"%VERSION%\" ^
   /I"src" /I"third_party\minhook\include" ^
   /LD ^
   src\dllmain.cpp ^
   src\core\config.cpp ^
   src\core\log.cpp ^
   src\platform\instances.cpp ^
   src\menu\native.cpp ^
   src\net\raw_ws2.cpp ^
   src\net\lines.cpp ^
   src\net\noray.cpp ^
   src\net\nohub.cpp ^
   src\net\matchmaking.cpp ^
   src\net\winsock_hook.cpp ^
   src\net\session.cpp ^
   "%OBJ%\buffer.obj" "%OBJ%\hook.obj" "%OBJ%\trampoline.obj" "%OBJ%\hde32.obj" ^
   /Fo"%OBJ%\\" /Fe"%OUT%\%STEM%.asi" ^
   /link /DLL /MACHINE:X86 /LTCG /OPT:REF /OPT:ICF /INCREMENTAL:NO /MANIFEST:NO /DEBUG:NONE /Brepro ^
   /IMPLIB:"%OBJ%\%STEM%.lib" kernel32.lib user32.lib ws2_32.lib bcrypt.lib
if errorlevel 1 goto :fail
if not exist "%OUT%\%STEM%.asi" goto :fail

rem ---- Verify system-only imports and required exports -------------------------------------------
dumpbin /nologo /dependents "%OUT%\%STEM%.asi" > "%OBJ%\dependents.txt" || goto :fail
for /f "tokens=1" %%D in ('findstr /i /r /c:"\.dll$" "%OBJ%\dependents.txt"') do (
    if /i not "%%D"=="KERNEL32.dll" if /i not "%%D"=="USER32.dll" if /i not "%%D"=="WS2_32.dll" if /i not "%%D"=="BCRYPT.dll" (
        echo error: %STEM%.asi needs %%D; only KERNEL32.dll, USER32.dll, WS2_32.dll and BCRYPT.dll are allowed. 1>&2
        goto :fail
    )
)
dumpbin /nologo /exports "%OUT%\%STEM%.asi" > "%OBJ%\exports.txt" || goto :fail
findstr /r /c:" ConvictionReload$" "%OBJ%\exports.txt" >nul || goto :no_reload
findstr /r /c:" InitializeASI$" "%OBJ%\exports.txt" >nul || goto :no_init

rem ---- Package -----------------------------------------------------------------------------------
copy /y "%ROOT%\%STEM%.ini" "%OUT%\" >nul || goto :fail
copy /y "%ROOT%\%STEM%.lang" "%OUT%\" >nul || goto :fail
powershell -NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command ^
  "$ErrorActionPreference = 'Stop'; Compress-Archive -Force -DestinationPath '%REL%\%STEM%.zip' -Path '%OUT%\%STEM%.asi', '%OUT%\%STEM%.ini', '%OUT%\%STEM%.lang'"
if errorlevel 1 goto :fail
python -I "%ROOT%\tools\manifest.py" "%OUT%" "%REL%\mods.json" "%REPO%"
if errorlevel 1 goto :fail

echo.
for %%F in ("%OUT%\%STEM%.asi") do echo %STEM%.asi: %%~zF bytes
echo Built out\%STEM%.asi, out\release\%STEM%.zip and out\release\mods.json
popd
exit /b 0

:no_python
echo error: python.exe not found on PATH ^(Python 3 is needed for mods.json^). 1>&2
goto :fail

:no_reload
echo error: %STEM%.asi does not export ConvictionReload. 1>&2
goto :fail

:no_init
echo error: %STEM%.asi does not export InitializeASI. 1>&2
goto :fail

:fail
popd
exit /b 1
