@echo off
rem RC status screen: double-click in Explorer. Shows the board state from the
rem serial log (COM7). In this window press S or Enter for a screen capture
rem (development build on the board); screenshot.cmd also works while it runs.
rem Close this window before uploading firmware (same port).
title RC status (COM7)
"%USERPROFILE%\.platformio\penv\Scripts\python.exe" "%~dp0rc_status.py" %*
if errorlevel 1 pause
