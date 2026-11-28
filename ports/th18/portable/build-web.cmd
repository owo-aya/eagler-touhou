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
set "SDL_SOURCE=%TOOLCHAINS%\sdl\SDL3-3.4.2-src"
set "FT_SOURCE=%TOOLCHAINS%\freetype\freetype-2.15.0"
if not exist "%SDL_SOURCE%\CMakeLists.txt" set "SDL_SOURCE="
if not exist "%FT_SOURCE%\CMakeLists.txt" set "FT_SOURCE="
emcmake cmake -S "%ROOT%" -B "%BUILD%" -G Ninja -DCMAKE_BUILD_TYPE=Release -DTH18_PLATFORM=web "-DSDL3_SOURCE_DIR:PATH=%SDL_SOURCE%" "-DFREETYPE_SOURCE_DIR:PATH=%FT_SOURCE%"
if errorlevel 1 exit /b 1
cmake --build "%BUILD%" %*
