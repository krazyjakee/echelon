@echo off
rem Sets STEM to the mod's name: the name of the one INI in folder %1 with a ;@mod line in it
rem (SCCHello.ini gives SCCHello). Used by build.bat and tests\run.bat:
rem     call "%ROOT%\tools\stem.bat" "%ROOT%" || goto :fail
rem The variable must reach the caller, so there is no setlocal here.

set "STEM="
set "STEM_COUNT=0"
for /f "delims=" %%F in ('findstr /m /b /c:";@mod " "%~1\*.ini" 2^>nul') do (
    set "STEM=%%~nF"
    set /a STEM_COUNT+=1 >nul
)
if "%STEM_COUNT%"=="1" (
    set "STEM_COUNT="
    exit /b 0
)
if "%STEM_COUNT%"=="0" (
    echo error: no INI with a ;@mod line in %~1 ^(it names the mod: ^<stem^>.ini^). 1>&2
) else (
    echo error: %STEM_COUNT% INIs with a ;@mod line in %~1; keep only the mod's own. 1>&2
)
set "STEM="
set "STEM_COUNT="
exit /b 1
