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
    src/core/drift.cpp
    src/core/engine.cpp
    src/core/files.cpp
    src/core/kits.cpp
    src/core/log.cpp
    src/core/project.cpp
    src/core/settings.cpp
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
endif()

if(SIU_BUILD_TESTS)
    enable_testing()
    # The input handling has no SDL in it, so it is tested here as well.
    add_executable(siu-tests tests/tests.cpp src/app/input.cpp)
    target_link_libraries(siu-tests PRIVATE siu_core siu_options)
    add_test(NAME unit COMMAND siu-tests)
endif()
