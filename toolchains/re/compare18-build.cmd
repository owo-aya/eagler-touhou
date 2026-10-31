@echo off
rem Build the TH18 comparison launcher (Win32/x86).
setlocal
set "NATIVE=%~dp0..\..\ports\th18\build\native"
if not exist "%NATIVE%" mkdir "%NATIVE%"
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" x86 >nul
cl /nologo /std:c++20 /EHsc /W3 /utf-8 "%~dp0compare18.cpp" /Fe:"%NATIVE%\compare18.exe" /Fo:"%NATIVE%\compare18.obj"
exit /b %errorlevel%
