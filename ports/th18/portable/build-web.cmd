@echo off
setlocal
for %%D in ("%~dp0..") do set "ROOT=%%~fD"
for /f "delims=" %%G in ('git -C "%ROOT%" rev-parse --path-format^=absolute --git-common-dir') do set "COMMON_GIT=%%G"
for %%D in ("%COMMON_GIT%\..\toolchains") do set "TOOLCHAINS=%%~fD"

set "BUILD=%ROOT%\build\web"
set "TEMP=%BUILD%\temp"
set "TMP=%TEMP%"
if not exist "%TEMP%\" mkdir "%TEMP%"

set "EMSDK_QUIET=1"
call "%TOOLCHAINS%\emsdk\emsdk_env.bat"
if errorlevel 1 exit /b 1
emcmake cmake -S "%ROOT%" -B "%BUILD%" -G Ninja -DCMAKE_BUILD_TYPE=Release -DTH18_PLATFORM=web "-DSDL3_SOURCE_DIR=%TOOLCHAINS%\sdl\SDL3-3.4.2-src" "-DFREETYPE_SOURCE_DIR=%TOOLCHAINS%\freetype\freetype-2.15.0"
if errorlevel 1 exit /b 1
cmake --build "%BUILD%" %*
