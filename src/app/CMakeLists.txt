find_package(PkgConfig REQUIRED)
pkg_check_modules(SIU_SDL REQUIRED IMPORTED_TARGET sdl2 SDL2_ttf)
find_package(Threads REQUIRED)

include(${PROJECT_SOURCE_DIR}/cmake/EmbedBinary.cmake)
siu_embed_binary(siu_fonts
    ${PROJECT_SOURCE_DIR}/assets/fonts/Quicksand-Bold.ttf siu_font_label
    ${PROJECT_SOURCE_DIR}/assets/fonts/JetBrainsMono-ExtraBold.ttf siu_font_number
)

if(NINTENDO_SWITCH)
    set(SIU_PLATFORM_SOURCE ${PROJECT_SOURCE_DIR}/src/platform/platform_switch.cpp)
else()
    set(SIU_PLATFORM_SOURCE ${PROJECT_SOURCE_DIR}/src/platform/platform_desktop.cpp)
endif()

add_executable(switch-it-up
    app.cpp
    audio_output.cpp
    canvas.cpp
    drift_screen.cpp
    film.cpp
    promo.cpp
    help_overlay.cpp
    http.cpp
    input.cpp
    main.cpp
    mascot.cpp
    mixer_screen.cpp
    motion.cpp
    pads_screen.cpp
    sequencer_screen.cpp
    songs_panel.cpp
    sound_bank.cpp
    sound_browser.cpp
    sound_library.cpp
    sway_player.cpp
    sway_screen.cpp
    top_bar.cpp
    ${SIU_PLATFORM_SOURCE}
)
target_compile_definitions(switch-it-up PRIVATE SIU_VERSION="${PROJECT_VERSION}")
target_link_libraries(switch-it-up PRIVATE siu_core siu_options siu_fonts PkgConfig::SIU_SDL Threads::Threads)

# The sound browser downloads with libcurl. Without it the app still builds
# and plays what is on the card.
if(SIU_NETWORK)
    # QUIET: pkg-config's own line about a missing libcurl reads like an error, and it is not one.
    pkg_check_modules(SIU_CURL QUIET IMPORTED_TARGET libcurl)
    if(SIU_CURL_FOUND)
        message(STATUS "libcurl ${SIU_CURL_VERSION} found: the app can download from the sound library")
        target_compile_definitions(switch-it-up PRIVATE SIU_HAVE_CURL)
        target_link_libraries(switch-it-up PRIVATE PkgConfig::SIU_CURL)
    elseif(NINTENDO_SWITCH)
        message(FATAL_ERROR "libcurl not found: install switch-curl (dkp-pacman -S switch-curl) or pass -DSIU_NETWORK=OFF")
    else()
        message(STATUS "")
        message(STATUS "libcurl was not found. That is fine: the app builds and plays, it only cannot")
        message(STATUS "download from the sound library. To get the downloads, install libcurl and run")
        message(STATUS "cmake again. On Debian and Ubuntu: sudo apt install libcurl4-openssl-dev")
        message(STATUS "")
    endif()
endif()
set_target_properties(switch-it-up PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

if(NINTENDO_SWITCH)
    if(SIU_NXLINK)
        target_compile_definitions(switch-it-up PRIVATE SIU_NXLINK)
    endif()
    nx_generate_nacp(
        OUTPUT switch-it-up.nacp
        NAME "Switch It Up"
        AUTHOR "baktakt and contributors"
        VERSION "${PROJECT_VERSION}"
    )
    nx_create_nro(switch-it-up
        OUTPUT ${CMAKE_BINARY_DIR}/switch-it-up.nro
        NACP switch-it-up.nacp
        ICON ${PROJECT_SOURCE_DIR}/assets/icon.jpg
    )
endif()
