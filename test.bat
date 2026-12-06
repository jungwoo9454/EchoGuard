@echo off
chcp 65001 >nul
cd /d "%~dp0build"
EchoGuardCli.exe test %*
pause
