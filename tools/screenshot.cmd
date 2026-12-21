@echo off
rem RC screen capture: double-click in Explorer (development build on the board,
rem serial monitor closed). The PNG is saved in screenshots\ and opened.
rem Same as the PlatformIO sidebar button esp32-s3-dev > Custom > Screen capture.
"%USERPROFILE%\.platformio\penv\Scripts\python.exe" "%~dp0screenshot.py" %*
if errorlevel 1 pause
