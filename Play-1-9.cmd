@echo off
call "%~dp0runtime\start-day.cmd" --level 1-9 %*
exit /b %errorlevel%
