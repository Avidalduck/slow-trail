@echo off
REM Builds slow-trail.3dsx with the devkitPro 3DS toolchain.
set "BASH=C:\Users\legop\devkitPro\msys2\usr\bin\bash.exe"
if not exist "%BASH%" set "BASH=C:\devkitPro\msys2\usr\bin\bash.exe"
if not exist "%BASH%" (
    echo devkitPro MSYS was not found.
    echo Install devkitPro with the 3DS development package, then run this again.
    exit /b 1
)
"%BASH%" -lc "export DEVKITPRO=/opt/devkitpro DEVKITARM=/opt/devkitpro/devkitARM && cd '/c/Users/legop/Documents/3ds-mods/slow-trail' && make"
exit /b %ERRORLEVEL%
