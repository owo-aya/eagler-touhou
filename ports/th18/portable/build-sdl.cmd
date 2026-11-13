@echo off
setlocal
set "ROOT=%~dp0.."
for /f "delims=" %%G in ('git -C "%ROOT%" rev-parse --path-format^=absolute --git-common-dir') do set "COMMON_GIT=%%G"
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" x86 >nul
cmake -S "%ROOT%" -B "%ROOT%\build\sdl" -G Ninja -DCMAKE_BUILD_TYPE=Release -DTH18_PLATFORM=sdl "-DSDL3_DIR=%COMMON_GIT%\..\toolchains\sdl\SDL3-3.4.2\cmake" "-DFREETYPE_SOURCE_DIR=%COMMON_GIT%\..\toolchains\freetype\freetype-2.15.0"
if errorlevel 1 exit /b 1
cmake --build "%ROOT%\build\sdl" %*
