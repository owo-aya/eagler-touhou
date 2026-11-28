cmake_minimum_required(VERSION 3.24)
project(th18 LANGUAGES CXX)
if(MSVC)
    set(CMAKE_CXX_CL_SHOWINCLUDES_PREFIX "注意: 包含文件:")
    set(CMAKE_CL_SHOWINCLUDES_PREFIX "注意: 包含文件:")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(TH18_PLATFORM "win32" CACHE STRING "Platform implementation: win32, sdl, or web")

# 原版对象布局保存 32 位指针，桌面使用 x86，浏览器使用 wasm32。
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "需要 x86 或 wasm32 工具链")
endif()

if(TH18_PLATFORM STREQUAL "web")
    add_compile_options(-pthread)
    enable_language(C)
    set(SDL3_SOURCE_DIR "" CACHE PATH "SDL3 source used by the Web target")
    set(SDL_PTHREADS ON)
    add_subdirectory("${SDL3_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/sdl" EXCLUDE_FROM_ALL)
endif()

set(TH18_SOURCES
    src/core/app.cpp
    src/core/frame.cpp
    src/core/input.cpp
    src/core/rng.cpp
    src/core/thread.cpp
    src/platform/gfx_common.cpp
    src/platform/texture_pixels.cpp
    src/resources/dat.cpp
    src/resources/anm_file.cpp
    src/projectiles/laser.cpp
    src/presentation/anm.cpp
    src/presentation/title.cpp
    src/presentation/achievement_menu.cpp
    src/presentation/music_room.cpp
    src/presentation/ending.cpp
    src/presentation/text.cpp
    src/presentation/sound.cpp
    src/storage/storage.cpp
    src/cards/card_select.cpp
    src/cards/card_menu.cpp
    src/cards/card_profile.cpp
    src/cards/card_manager.cpp
    src/cards/card_table.cpp
    src/cards/card_passive.cpp
    src/cards/card_options.cpp
    src/cards/card_active.cpp
    src/replay/replay.cpp
    src/presentation/msg.cpp
    src/presentation/ingame_menu.cpp
    src/presentation/practice_menu.cpp
    src/presentation/pause_help.cpp
    src/presentation/pause_options.cpp
    src/replay/replay_menu.cpp
    src/presentation/trophy.cpp
    src/gameplay/shop.cpp
    src/gameplay/spell.cpp
    src/gameplay/pickups.cpp
    src/player/player.cpp
    src/player/bomb.cpp
    src/stage/ecl_vm.cpp
    src/stage/extra_effects.cpp
    src/stage/distortion_mesh.cpp
    src/stage/stage.cpp
    src/stage/hud.cpp
    src/stage/background.cpp
)

if(TH18_PLATFORM STREQUAL "web")
    list(APPEND TH18_SOURCES src/dev/compare_web.cpp src/platform/web_state.cpp src/platform/web_bgm.cpp)
    set_source_files_properties(src/platform/web_bgm.cpp PROPERTIES COMPILE_OPTIONS "--use-port=vorbis")
else()
    list(APPEND TH18_SOURCES src/dev/compare.cpp)
endif()

if(TH18_PLATFORM STREQUAL "sdl" OR TH18_PLATFORM STREQUAL "web")
    if(TH18_PLATFORM STREQUAL "sdl")
        find_package(SDL3 CONFIG REQUIRED)
        enable_language(C)
        set(CMAKE_C_CL_SHOWINCLUDES_PREFIX "注意: 包含文件:")
        set(CMAKE_CL_SHOWINCLUDES_PREFIX "注意: 包含文件:")
    endif()
    set(FREETYPE_SOURCE_DIR "" CACHE PATH "FreeType source used by the SDL text renderer")
    set(FT_DISABLE_ZLIB ON)
    set(FT_DISABLE_BZIP2 ON)
    set(FT_DISABLE_PNG ON)
    set(FT_DISABLE_HARFBUZZ ON)
    set(FT_DISABLE_BROTLI ON)
    set(FT_DISABLE_HVF ON)
    add_subdirectory("${FREETYPE_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/freetype" EXCLUDE_FROM_ALL)
    target_compile_options(freetype PRIVATE "$<$<C_COMPILER_ID:MSVC>:/utf-8>")
    list(APPEND TH18_SOURCES src/platform/sdl_main.cpp src/platform/sdl_app.cpp
        src/platform/sdl_input.cpp src/platform/gfx_sdl.cpp src/platform/audio_sdl.cpp src/platform/text_freetype.cpp)
else()
    list(APPEND TH18_SOURCES src/main.cpp src/platform/win32_app.cpp src/platform/d3dx_native.cpp
        src/platform/input.cpp src/platform/gfx.cpp src/platform/texture.cpp src/platform/audio_native.cpp src/platform/text_native.cpp)
endif()

add_executable(th18 WIN32 ${TH18_SOURCES})
add_subdirectory(src/numeric)
target_link_libraries(th18 PRIVATE th18_x87)
target_include_directories(th18 PRIVATE src)
if(WIN32)
    target_compile_definitions(th18 PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_compile_options(th18 PRIVATE /utf-8)
    target_link_libraries(th18 PRIVATE winmm user32 shell32)
endif()

if(TH18_PLATFORM STREQUAL "web")
    set_target_properties(th18 PROPERTIES SUFFIX ".mjs")
    target_compile_definitions(th18 PRIVATE TH18_SDL)
    target_link_libraries(th18 PRIVATE SDL3::SDL3 freetype)
    target_link_options(th18 PRIVATE
        --use-port=vorbis
        -pthread
        -sPTHREAD_POOL_SIZE=6
        -sINITIAL_MEMORY=268435456
        -sMAXIMUM_MEMORY=2147483648
        -sALLOW_MEMORY_GROWTH=1
        # DAT compression keeps its 104 KiB LZSS dictionary on the stack.
        -sSTACK_SIZE=1048576
        -sMIN_WEBGL_VERSION=2
        -sMAX_WEBGL_VERSION=2
        -sMODULARIZE=1
        -sEXPORT_ES6=1
        -sEXPORT_NAME=createTH18
        -sINVOKE_RUN=0
        -sFORCE_FILESYSTEM=1
        -sEXPORTED_RUNTIME_METHODS=FS,callMain,UTF8ToString
        -sENVIRONMENT=web,worker)
elseif(TH18_PLATFORM STREQUAL "sdl")
    target_compile_definitions(th18 PRIVATE TH18_SDL)
    target_link_libraries(th18 PRIVATE SDL3::SDL3 opengl32 freetype)
    add_custom_command(TARGET th18 POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:SDL3::SDL3>" "$<TARGET_FILE_DIR:th18>"
        VERBATIM)
else()
# The original imports XINPUT1_3.dll ordinal 2; the current SDK's xinput.lib uses 1_4.
set(TH18_XINPUT_IMPORT_LIB "${CMAKE_CURRENT_BINARY_DIR}/xinput1_3.lib")
add_custom_command(
    OUTPUT "${TH18_XINPUT_IMPORT_LIB}"
    BYPRODUCTS "${CMAKE_CURRENT_BINARY_DIR}/xinput1_3.exp"
    COMMAND "${CMAKE_AR}" /nologo /machine:x86
        "/def:${CMAKE_CURRENT_SOURCE_DIR}/src/platform/xinput1_3.def"
        "/out:${TH18_XINPUT_IMPORT_LIB}"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/xinput1_3.def"
    VERBATIM
)
add_custom_target(th18_xinput_import DEPENDS "${TH18_XINPUT_IMPORT_LIB}")
add_dependencies(th18 th18_xinput_import)
target_link_libraries(th18 PRIVATE d3d9 dsound dinput8 dxguid gdi32
    "${TH18_XINPUT_IMPORT_LIB}" wbemuuid ole32 oleaut32)
endif()
