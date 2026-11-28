@echo off
rem Live input comes from the original window; save the minimal input for a later strict replay.
call "%~dp0compare.cmd" --live --observe --compare-save "ports/th18/build/native/compare18-live.input" %*
exit /b %ERRORLEVEL%
