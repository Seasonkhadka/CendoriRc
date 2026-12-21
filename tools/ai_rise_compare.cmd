@echo off
rem Indoor real / device AI / rise-0.3 overlay from an ailog dump. PC only.
title AI rise compare
"%USERPROFILE%\.platformio\penv\Scripts\python.exe" "%~dp0ai_rise_compare.py" %*
if errorlevel 1 pause
