@echo off
setlocal
set "OUTPUT=%~dp0..\..\ports\th18\build\control"
if not exist "%OUTPUT%" mkdir "%OUTPUT%"
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" x86 >nul
cl /nologo /std:c++20 /EHsc /W3 /utf-8 "%~dp0control18.cpp" /Fe:"%OUTPUT%\control18.exe" /Fo:"%OUTPUT%\control18.obj"
exit /b %errorlevel%
