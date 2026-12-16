@echo off
setlocal
set TARGET=%1
if "%TARGET%"=="" set TARGET=all
for %%I in ("%~dp0.") do set "WIN_DIR=%%~fI"
wsl -d Ubuntu --cd "%WIN_DIR%" bash -c "tr -d '\r' < build.sh | bash -s -- %TARGET%"
exit /b %ERRORLEVEL%
