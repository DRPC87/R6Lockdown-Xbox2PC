@echo off
rem Builds the game code again: R6Lockdown.exe builds it on its first start, and on its own after an update, so this
rem is only for when something went wrong with it.
rem   build.bat         links it again from what is built already (seconds)
rem   build.bat clean   builds all of it from the game files in assets again (as long as the first start)
setlocal
cd /d "%~dp0"
tasklist /fi "imagename eq R6Lockdown.exe" | find /i "R6Lockdown.exe" >nul && (echo   Close the game first. & pause & exit /b 1)
del /q R6Lockdown.dll R6Lockdown_built.txt 2>nul
if /i "%~1"=="clean" (
    echo   Removing the built game code ...
    rd /s /q compiler\work 2>nul
)
echo   Starting the game, which builds its code first ...
start "" "%~dp0R6Lockdown.exe"
