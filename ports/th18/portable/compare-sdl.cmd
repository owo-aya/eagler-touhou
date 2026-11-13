@echo off
setlocal
set "ROOT=%~dp0..\..\.."
for /f "delims=" %%G in ('git -C "%ROOT%" rev-parse --path-format^=absolute --git-common-dir') do set "COMMON_GIT=%%G"
set "PROFILE=%COMMON_GIT%\..\ports\th18\build\native\compare-original"
for %%D in (compare-original compare-candidate) do (
    if not exist "%ROOT%\ports\th18\build\control\%%D" mkdir "%ROOT%\ports\th18\build\control\%%D"
    for %%F in (th18.cfg scoreth18.dat scoreth18bak.dat) do copy /y "%PROFILE%\%%F" "%ROOT%\ports\th18\build\control\%%D\%%F" >nul
)
"%ROOT%\ports\th18\build\native\compare18.exe" --original "%COMMON_GIT%\..\toolchains\game18\th18.exe" --candidate "%ROOT%\ports\th18\build\sdl\th18.exe" --original-user-dir "%ROOT%\ports\th18\build\control\compare-original" --candidate-user-dir "%ROOT%\ports\th18\build\control\compare-candidate" --fast --batch --limit 1800 --compare-load "%ROOT%\ports\th18\portable\compare18-reimu-normal.input"
set "RESULT=%ERRORLEVEL%"
echo compare18 exit=%RESULT%
pause
exit /b %RESULT%
