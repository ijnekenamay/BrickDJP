cmake_minimum_required(VERSION 3.24)

project(
    DJPlayer
    VERSION 0.1.0
    DESCRIPTION "CDJ-style player for the TrimUI Brick Pro"
    LANGUAGES CXX
)

include(CTest)

option(DJPLAYER_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(DJPLAYER_ENABLE_SDL2 "Build the SDL2 host simulator when SDL2 is available" ON)
option(DJPLAYER_ENABLE_DRM "Enable DRM/KMS display backend for target" OFF)
option(DJPLAYER_ENABLE_ALSA "Enable ALSA audio backend for target" OFF)
option(DJPLAYER_ENABLE_EVDEV "Enable evdev input backend for target" OFF)
option(TRIMUI_BRICK_PRO "Build for TrimUI Brick Pro target" OFF)

set(DJPLAYER_SDL2_AVAILABLE OFF)
if(DJPLAYER_ENABLE_SDL2)
    find_package(SDL2 2.32 CONFIG QUIET)
    if(SDL2_FOUND)
        set(DJPLAYER_SDL2_AVAILABLE ON)
        message(STATUS "SDL2 ${SDL2_VERSION} found: host simulator enabled")
    else()
        message(STATUS "SDL2 2.32 not found: host simulator disabled")
    endif()
endif()

# Target platform backends
set(DJPLAYER_DRM_AVAILABLE OFF)
if(DJPLAYER_ENABLE_DRM)
    find_path(DRM_INCLUDE_DIR xf86drm.h)
    find_path(DRM_FOURCC_INCLUDE_DIR drm_fourcc.h PATH_SUFFIXES libdrm)
    find_library(DRM_LIBRARY drm)
    if(DRM_LIBRARY AND DRM_INCLUDE_DIR AND DRM_FOURCC_INCLUDE_DIR)
        set(DJPLAYER_DRM_AVAILABLE ON)
        message(STATUS "DRM found: display backend enabled (headers: ${DRM_INCLUDE_DIR}, ${DRM_FOURCC_INCLUDE_DIR})")
    else()
        message(STATUS "DRM not found: display backend disabled (lib=${DRM_LIBRARY}, include=${DRM_INCLUDE_DIR}, fourcc=${DRM_FOURCC_INCLUDE_DIR})")
    endif()
endif()

set(DJPLAYER_ALSA_AVAILABLE OFF)
if(DJPLAYER_ENABLE_ALSA)
    find_library(ASOUND_LIBRARY asound)
    if(ASOUND_LIBRARY)
        set(DJPLAYER_ALSA_AVAILABLE ON)
        message(STATUS "ALSA found: audio backend enabled")
    else()
        message(STATUS "ALSA not found: audio backend disabled")
    endif()
endif()

set(DJPLAYER_EVDEV_AVAILABLE OFF)
if(DJPLAYER_ENABLE_EVDEV)
    # evdev is part of Linux kernel headers, no library needed
    set(DJPLAYER_EVDEV_AVAILABLE ON)
    message(STATUS "evdev: input backend enabled")
endif()

add_library(djplayer_compiler_options INTERFACE)
target_compile_features(djplayer_compiler_options INTERFACE cxx_std_17)

if(MSVC)
    target_compile_options(
        djplayer_compiler_options
        INTERFACE
        /W4
        $<$<BOOL:${DJPLAYER_WARNINGS_AS_ERRORS}>:/WX>
        /permissive-
    )
else()
    target_compile_options(
        djplayer_compiler_options
        INTERFACE
        -Wall
        -Wextra
        -Wpedantic
        $<$<BOOL:${DJPLAYER_WARNINGS_AS_ERRORS}>:-Werror>
    )
endif()

add_library(
    djplayer_core
    STATIC
    src/core/analysis/WaveformPyramid.cpp
    src/core/analysis/BeatGrid.cpp
    src/core/audio/AudioEngine.cpp
    src/core/audio/AudioFormat.cpp
    src/core/audio/AudioResampler.cpp
    src/core/audio/PcmRingBuffer.cpp
    src/core/audio/PitchShifter.cpp
    src/core/codec/DecoderWorker.cpp
    src/core/codec/WavDecoder.cpp
    src/core/codec/Mp3Decoder.cpp
    src/core/codec/FlacDecoder.cpp
    src/core/domain/DeckController.cpp
    src/core/domain/HotCue.cpp
    src/core/domain/Loop.cpp
    src/core/input/InputMapper.cpp
    src/core/input/InputProcessor.cpp
    src/core/input/InputTypes.cpp
    src/core/input/StickFilter.cpp
    src/core/library/FileBrowser.cpp
    src/core/settings/Settings.cpp
    src/core/settings/SettingsStore.cpp
    src/core/util/Json.cpp
    src/ui/BitmapFont.cpp
)
target_include_directories(
    djplayer_core
    PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/third_party>
)
target_link_libraries(djplayer_core PUBLIC djplayer_compiler_options)

add_library(djplayer_platform STATIC)
target_link_libraries(djplayer_platform PUBLIC djplayer_core)

if(DJPLAYER_SDL2_AVAILABLE)
    target_sources(
        djplayer_platform
        PRIVATE
        src/platform/sdl/SdlAudioOutput.cpp
        src/platform/sdl/SdlInputBackend.cpp
    )
    target_link_libraries(djplayer_platform PUBLIC SDL2::SDL2)
    target_compile_definitions(djplayer_platform PUBLIC DJPLAYER_HAS_SDL2=1)
endif()

if(DJPLAYER_DRM_AVAILABLE)
    target_sources(
        djplayer_platform
        PRIVATE
        src/platform/drm/DrmDisplay.cpp
    )
    target_include_directories(
        djplayer_platform
        PUBLIC
        ${DRM_INCLUDE_DIR}
        ${DRM_FOURCC_INCLUDE_DIR}
    )
    target_link_libraries(djplayer_platform PUBLIC ${DRM_LIBRARY})
    target_compile_definitions(djplayer_platform PUBLIC DJPLAYER_HAS_DRM=1)
endif()

if(DJPLAYER_ALSA_AVAILABLE)
    target_sources(
        djplayer_platform
        PRIVATE
        src/platform/alsa/AlsaAudioOutput.cpp
    )
    target_link_libraries(djplayer_platform PUBLIC ${ASOUND_LIBRARY})
    target_compile_definitions(djplayer_platform PUBLIC DJPLAYER_HAS_ALSA=1)
endif()

if(DJPLAYER_EVDEV_AVAILABLE)
    target_sources(
        djplayer_platform
        PRIVATE
        src/platform/evdev/EvdevInput.cpp
    )
    target_compile_definitions(djplayer_platform PUBLIC DJPLAYER_HAS_EVDEV=1)
endif()

add_library(djplayer_ui INTERFACE)
target_link_libraries(djplayer_ui INTERFACE djplayer_core)

# Host simulator (SDL2)
add_executable(djplayer_host src/app/main.cpp)
target_link_libraries(
    djplayer_host
    PRIVATE
    djplayer_core
    djplayer_platform
    djplayer_ui
)
target_compile_definitions(
    djplayer_host
    PRIVATE
    DJPLAYER_VERSION="${PROJECT_VERSION}"
)

# Target executable (TrimUI Brick Pro)
if(TRIMUI_BRICK_PRO OR (DJPLAYER_DRM_AVAILABLE AND DJPLAYER_ALSA_AVAILABLE AND DJPLAYER_EVDEV_AVAILABLE))
    add_executable(djplayer_target src/app/target_main.cpp)
    target_link_libraries(
        djplayer_target
        PRIVATE
        djplayer_core
        djplayer_platform
        djplayer_ui
    )
    target_compile_definitions(
        djplayer_target
        PRIVATE
        DJPLAYER_VERSION="${PROJECT_VERSION}"
        DJPLAYER_TARGET=1
    )
    # Only define platform backends that are actually available
    if(DJPLAYER_DRM_AVAILABLE)
        target_compile_definitions(djplayer_target PRIVATE DJPLAYER_HAS_DRM=1)
    endif()
    if(DJPLAYER_ALSA_AVAILABLE)
        target_compile_definitions(djplayer_target PRIVATE DJPLAYER_HAS_ALSA=1)
    endif()
    if(DJPLAYER_EVDEV_AVAILABLE)
        target_compile_definitions(djplayer_target PRIVATE DJPLAYER_HAS_EVDEV=1)
    endif()
    # Strip symbols for smaller binary
    set_target_properties(djplayer_target PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON
        LINK_FLAGS "-Wl,--as-needed -Wl,-z,relro,-z,now -s"
    )
endif()

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
