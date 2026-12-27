@echo off
call "%~dp0runtime\start-day.cmd" --level 1-8 %*
exit /b %errorlevel%
