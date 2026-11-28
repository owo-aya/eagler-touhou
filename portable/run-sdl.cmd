@echo off
setlocal
set "ROOT=%~dp0.."
for /f "delims=" %%G in ('git -C "%ROOT%" rev-parse --path-format^=absolute --git-common-dir') do set "COMMON_GIT=%%G"
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0prepare-fonts.ps1"
start "" "%ROOT%\build\sdl\th18.exe" --game-dir "%COMMON_GIT%\..\toolchains\game18" --user-dir "%ROOT%\build\sdl"
