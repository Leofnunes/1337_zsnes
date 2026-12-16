@echo off
setlocal
set TARGET=%1
if "%TARGET%"=="" set TARGET=all
wsl -d Ubuntu bash -c "cd '/mnt/c/Users/Leandro/.gemini/antigravity/scratch/1337_zsnes' && tr -d '\r' < build.sh | bash -s -- %TARGET%"
exit /b %ERRORLEVEL%
