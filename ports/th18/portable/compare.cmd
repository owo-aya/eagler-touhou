@echo off
setlocal
set "ROOT=%~dp0..\..\.."
set "NATIVE=%ROOT%\ports\th18\build\native"
rem Initialize separate user directories from the same existing native profile.
rem Existing comparison profiles are retained; original game files are not written.
for %%D in (compare-original compare-candidate) do (
    if not exist "%NATIVE%\%%D" mkdir "%NATIVE%\%%D"
    if not exist "%NATIVE%\%%D\replay" mkdir "%NATIVE%\%%D\replay"
    for %%F in (th18.cfg scoreth18.dat scoreth18bak.dat) do (
        if not exist "%NATIVE%\%%D\%%F" if exist "%NATIVE%\%%F" copy /y "%NATIVE%\%%F" "%NATIVE%\%%D\%%F" >nul
    )
)
pushd "%ROOT%"
"%ROOT%\toolchains\re\compare18.exe" %*
set "RESULT=%ERRORLEVEL%"
popd
echo compare18 exit=%RESULT%
pause
exit /b %RESULT%
