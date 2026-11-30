@echo off
setlocal
set "ROOT=%~dp0.."
for /f "delims=" %%G in ('git -C "%ROOT%" rev-parse --path-format^=absolute --git-common-dir') do set "COMMON_GIT=%%G"
start "" "%ROOT%\build\native\th18.exe" --game-dir "%COMMON_GIT%\..\toolchains\game18" --user-dir "%ROOT%\build\native" %*
