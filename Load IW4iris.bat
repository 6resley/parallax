@echo off
rem Loads IW4iris into a running IW4x (the 64-bit iw4x.exe). Start the game first and wait at its main menu.
rem Demos, private matches you host and the menu only: never join a public lobby with it loaded.
title IW4iris loader
"%~dp0iw4-injector.exe" "%~dp0IW4iris.dll"
if errorlevel 1 (
    echo.
    echo IW4iris was NOT loaded. The reason is above.
)
echo.
pause
