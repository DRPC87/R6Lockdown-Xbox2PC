@echo off
rem Starts the game with its full log and frame capture on, for tracking down a bug:
rem   logs\r6lockdown.log  everything the game and the port do, more than a normal start writes
rem   F3                   saves the frame on screen, every draw of it, to a folder in capture\
rem Send the log (and the capture folder, if asked) along with what happened.
setlocal
cd /d "%~dp0"
set "XBE_VERBOSE=1"
set "XBE_CAPTURE_DIR=%~dp0capture"
if not exist capture mkdir capture
echo.
echo   Rainbow Six Lockdown - debug start
echo   log:      %~dp0logs\r6lockdown.log
echo   captures: %~dp0capture  (F3 in the game)
echo.
start "" /wait "%~dp0R6Lockdown.exe"
echo   The game has closed. The log is in the logs folder.
pause
