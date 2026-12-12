cmake_minimum_required(VERSION 3.16)
project(switch-it-up VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# NINTENDO_SWITCH is set by devkitPro's toolchain file.
if(NINTENDO_SWITCH)
    set(SIU_HOST_DEFAULT OFF)
else()
    set(SIU_HOST_DEFAULT ON)
endif()

option(SIU_BUILD_APP "Build the app (needs SDL2 and SDL2_ttf)" ON)
option(SIU_BUILD_TOOLS "Build the offline render tool" ${SIU_HOST_DEFAULT})
option(SIU_BUILD_TESTS "Build the unit tests" ${SIU_HOST_DEFAULT})
option(SIU_NXLINK "Switch only: send stdout to a PC running nxlink" OFF)
option(SIU_NETWORK "Download sounds from the sound library (needs libcurl)" ON)

add_library(siu_options INTERFACE)
if(MSVC)
    target_compile_options(siu_options INTERFACE /W4)
else()
    target_compile_options(siu_options INTERFACE -Wall -Wextra -Wshadow -fno-exceptions -fno-rtti)
endif()

# ---------------------------------------------------------------------------
# Core: engine, sequencer, kits and file formats. No platform dependencies.
# ---------------------------------------------------------------------------
add_library(siu_core STATIC
    src/core/audio_feed.cpp
    src/core/audio_health.cpp
    src/core/drift.cpp
    src/core/dsp.cpp
    src/core/engine.cpp
    src/core/files.cpp
    src/core/json.cpp
    src/core/keys.cpp
    src/core/kits.cpp
    src/core/library.cpp
    src/core/limiter.cpp
    src/core/log.cpp
    src/core/midi.cpp
    src/core/project.cpp
    src/core/settings.cpp
    src/core/song_starter.cpp
    src/core/songs.cpp
    src/core/sway.cpp
    src/core/wav.cpp
)
target_include_directories(siu_core PUBLIC src)
target_link_libraries(siu_core PRIVATE siu_options)

# ---------------------------------------------------------------------------
# App
# ---------------------------------------------------------------------------
if(SIU_BUILD_APP)
    add_subdirectory(src/app)
endif()

# ---------------------------------------------------------------------------
# Tools and tests (desktop only)
# ---------------------------------------------------------------------------
if(SIU_BUILD_TOOLS)
    add_executable(siu-render tools/render.cpp)
    target_link_libraries(siu-render PRIVATE siu_core siu_options)

    # Talks to a sound library the way the app does. Only with libcurl.
    if(SIU_NETWORK)
        find_package(PkgConfig)
        if(PkgConfig_FOUND)
            pkg_check_modules(SIU_TOOL_CURL QUIET IMPORTED_TARGET libcurl)
        endif()
        if(SIU_TOOL_CURL_FOUND)
            find_package(Threads REQUIRED)
            add_executable(siu-sounds tools/sounds.cpp src/app/http.cpp src/app/sound_library.cpp)
            target_compile_definitions(siu-sounds PRIVATE SIU_HAVE_CURL SIU_VERSION="${PROJECT_VERSION}")
            target_link_libraries(siu-sounds PRIVATE siu_core siu_options PkgConfig::SIU_TOOL_CURL Threads::Threads)
        endif()
    endif()
endif()

if(SIU_BUILD_TESTS)
    enable_testing()
    # The input handling, the pads that do not wait for the picture, the
    # motion sensors, the way sway is played and the sound library have no SDL
    # in them, so they are tested here as well. The library is built without a
    # network for the tests.
    find_package(Threads REQUIRED)
    add_executable(siu-tests
        tests/tests.cpp
        src/app/http.cpp
        src/app/input.cpp
        src/app/motion.cpp
        src/app/quick_pads.cpp
        src/app/sound_library.cpp
        src/app/sway_player.cpp
    )
    target_link_libraries(siu-tests PRIVATE siu_core siu_options Threads::Threads)
    add_test(NAME unit COMMAND siu-tests)
endif()
