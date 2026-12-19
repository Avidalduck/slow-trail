@echo off
setlocal
set "BASH=%DEVKITPRO%\msys2\usr\bin\bash.exe"
if not exist "%BASH%" set "BASH=%USERPROFILE%\devkitPro\msys2\usr\bin\bash.exe"
if not exist "%BASH%" set "BASH=C:\devkitPro\msys2\usr\bin\bash.exe"
if not exist "%BASH%" (
    echo Install devkitPro with 3ds-dev, or run make in a devkitPro shell.
    exit /b 1
)
set "CHERE_INVOKING=1"
pushd "%~dp0"
"%BASH%" -lc "make"
set "RESULT=%ERRORLEVEL%"
popd
exit /b %RESULT%
