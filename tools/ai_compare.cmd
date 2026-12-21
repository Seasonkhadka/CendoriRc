@echo off
rem AI accuracy: current firmware vs tools/ai_tuned.json on an ailog dump.
rem Edit ai_tuned.json and save; this window reruns. Ctrl+C to stop.
title AI compare (current vs tuned)
"%USERPROFILE%\.platformio\penv\Scripts\python.exe" "%~dp0ai_compare.py" --watch %*
if errorlevel 1 pause
