@echo off
rem Loads IW4iris into a running IW4x (iw4x.exe, the 64-bit game of IW4x r5444 and later). Start the game first and wait at its main menu.
rem Private matches you host, demos and the menu only: never join a public lobby with it loaded.
title IW4iris loader
"%~dp0..\tools\bin\x64\Release\iw4-injector.exe"
if errorlevel 1 (
    echo.
    echo IW4iris was NOT loaded. The reason is above.
)
echo.
pause
