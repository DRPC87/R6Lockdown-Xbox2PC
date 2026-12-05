@echo off
rem Lays out the player's folder (C:\R6Lockdown, or the folder given) from this work folder's last build:
rem   R6Lockdown.exe, compiler\ (without its work folder), textures\replacement\buttons\, an empty assets\ for the
rem   game, play_debug.bat, build.bat, README.md, THIRD_PARTY.txt and the Visual C++ runtime.
rem Nothing of the game goes in: the player's own copy goes in assets, and the first start builds the game code.
rem Run again after a rebuild to update the folder: what the player made there (assets, settings.toml, hdd, saves,
rem logs, compiler\work) is left as it is.
setlocal
set "GAME_EXE=R6Lockdown"
cd /d "%~dp0"
set "OUT=out\build\release"
set "DEST=%~1"
if not defined DEST set "DEST=C:\R6Lockdown"

if not exist "%OUT%\%GAME_EXE%.exe" (echo %OUT%\%GAME_EXE%.exe is missing: run build.bat first & goto :fail)
if not exist "%OUT%\sdk_dir.txt" (echo %OUT%\sdk_dir.txt is missing: run build.bat first & goto :fail)
set /p SDK=<"%OUT%\sdk_dir.txt"

rem the Visual C++ runtime, so a fresh Windows install needs nothing more
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -property installationPath`) do set "VSDIR=%%i"
for /d %%v in ("%VSDIR%\VC\Redist\MSVC\1*") do for /d %%c in ("%%v\x64\Microsoft.VC*.CRT") do set "VCRUNTIME=%%c"
if not exist "%VCRUNTIME%\vcruntime140.dll" (echo Visual C++ runtime not found: install Visual Studio with the C++ workload & goto :fail)

echo.
echo   Rainbow Six Lockdown - release folder
echo   %DEST%
echo.
if not exist "%DEST%" mkdir "%DEST%" || goto :fail
for %%d in (assets compiler textures\replacement\buttons) do if not exist "%DEST%\%%d" mkdir "%DEST%\%%d"

rem the executable and its runtime
copy /y "%OUT%\%GAME_EXE%.exe" "%DEST%\" >nul || goto :fail
for %%f in (msvcp140 vcruntime140 vcruntime140_1) do copy /y "%VCRUNTIME%\%%f.dll" "%DEST%\" >nul || goto :fail

rem the compiler that builds the game code on the first start; its work folder (the player's build) stays as it is.
rem xbe_recomp.exe needs its own copy of the runtime: Windows only looks beside the exe it starts
robocopy "%OUT%\compiler" "%DEST%\compiler" /e /xd work /xf *.dll /njh /njs /nfl /ndl /np >nul
if errorlevel 8 goto :fail
for %%f in (msvcp140 vcruntime140) do copy /y "%VCRUNTIME%\%%f.dll" "%DEST%\compiler\" >nul || goto :fail

rem the port's own images (button icons, the keyboard controls picture): drawn for the port, none of the game's.
robocopy "%OUT%\textures\replacement\buttons" "%DEST%\textures\replacement\buttons" *.png /njh /njs /nfl /ndl /np >nul
if errorlevel 8 goto :fail

rem the scripts and notes
copy /y release\play_debug.bat "%DEST%\" >nul || goto :fail
copy /y release\build.bat "%DEST%\" >nul || goto :fail
copy /y release\README.md "%DEST%\" >nul || goto :fail
copy /y release\assets_README.txt "%DEST%\assets\README.txt" >nul || goto :fail
if exist "%SDK%\THIRD_PARTY.txt" copy /y "%SDK%\THIRD_PARTY.txt" "%DEST%\" >nul

echo   Done. Put the game (an .iso, or its extracted files) in
echo   %DEST%\assets
echo   then start %GAME_EXE%.exe: the first start builds the game code.
echo.
exit /b 0

:fail
echo.
echo   MAKING THE RELEASE FOLDER FAILED. Read the last message above.
echo.
pause
exit /b 1
