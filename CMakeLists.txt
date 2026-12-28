cmake_minimum_required(VERSION 3.16)
project(BrickDJP VERSION 0.1.0 LANGUAGES CXX)
include(CTest)
find_package(Threads REQUIRED)

option(BRICKDJP_ENABLE_ASAN_UBSAN "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(BRICKDJP_ENABLE_TSAN "Enable ThreadSanitizer" OFF)
if(BRICKDJP_ENABLE_ASAN_UBSAN AND BRICKDJP_ENABLE_TSAN)
    message(FATAL_ERROR "ASan/UBSan and TSan must use separate build directories")
endif()
if(BRICKDJP_ENABLE_ASAN_UBSAN OR BRICKDJP_ENABLE_TSAN)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        message(FATAL_ERROR "Requested sanitizers require a GNU- or Clang-compatible compiler")
    endif()
    if(BRICKDJP_ENABLE_ASAN_UBSAN)
        add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
        add_link_options(-fsanitize=address,undefined)
    else()
        add_compile_options(-fsanitize=thread -fno-omit-frame-pointer)
        add_link_options(-fsanitize=thread)
    endif()
endif()

# Signalsmith Stretch + Linear: header-only spectral time-stretch (MIT).
include_directories(SYSTEM third_party/signalsmith-stretch
    third_party/signalsmith-linear)

# FDK AAC (non-GPL Fraunhofer license) is always a shared library so it can be
# replaced independently and bundled as libs.aarch64/libfdk-aac.so.2.
set(BRICKDJP_SAVED_SHARED ${BUILD_SHARED_LIBS})
set(BUILD_SHARED_LIBS ON CACHE BOOL "" FORCE)
set(BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
set(FDK_AAC_INSTALL_CMAKE_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
set(FDK_AAC_INSTALL_PKGCONFIG_MODULE OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/fdk-aac EXCLUDE_FROM_ALL)
set(BUILD_SHARED_LIBS ${BRICKDJP_SAVED_SHARED} CACHE BOOL "" FORCE)
link_libraries(fdk-aac)
include_directories(SYSTEM third_party/minimp4)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(brickdjp
    src/audio/AudioEngine.cpp
    src/core/SessionPersistence.cpp
    src/core/BpmStore.cpp
    src/core/CueStore.cpp
    src/core/Browser.cpp
    src/core/Playlist.cpp
    src/core/TrackLoader.cpp
    src/core/MemoryBudget.cpp
    src/decode/DecodeThread.cpp
    src/decode/DecoderFactory.cpp
    src/decode/DetailAnalyzer.cpp
    src/decode/FlacDecoder.cpp
    src/decode/Mp3Decoder.cpp
    src/decode/M4aDecoder.cpp
    src/decode/AiffDecoder.cpp
    src/decode/WavDecoder.cpp
    src/input/Input.cpp
    src/main.cpp
    src/ui/Renderer.cpp src/ui/RendererScreens.cpp
)
target_include_directories(brickdjp PRIVATE src third_party/dr_libs)
find_package(SDL2 CONFIG QUIET)
set(BRICKDJP_SDL2_MAIN_TARGET "")
if(TARGET SDL2::SDL2main)
    set(BRICKDJP_SDL2_MAIN_TARGET SDL2::SDL2main)
endif()
if(TARGET SDL2::SDL2)
    target_link_libraries(brickdjp PRIVATE ${BRICKDJP_SDL2_MAIN_TARGET}
        SDL2::SDL2 Threads::Threads)
    set(BRICKDJP_SDL2_TARGET SDL2::SDL2)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
    target_link_libraries(brickdjp PRIVATE ${BRICKDJP_SDL2_MAIN_TARGET}
        PkgConfig::SDL2 Threads::Threads)
    set(BRICKDJP_SDL2_TARGET PkgConfig::SDL2)
endif()
find_package(SDL2_ttf CONFIG QUIET)
if(TARGET SDL2_ttf::SDL2_ttf)
    target_link_libraries(brickdjp PRIVATE SDL2_ttf::SDL2_ttf)
    set(BRICKDJP_SDL2_TTF_TARGET SDL2_ttf::SDL2_ttf)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(SDL2_TTF REQUIRED IMPORTED_TARGET SDL2_ttf)
    target_link_libraries(brickdjp PRIVATE PkgConfig::SDL2_TTF)
    set(BRICKDJP_SDL2_TTF_TARGET PkgConfig::SDL2_TTF)
endif()
target_compile_options(brickdjp PRIVATE -Wall -Wextra -Wpedantic)
file(GLOB_RECURSE BRICKDJP_ASSETS CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/assets/*")
set_property(TARGET brickdjp APPEND PROPERTY LINK_DEPENDS ${BRICKDJP_ASSETS})
add_custom_command(TARGET brickdjp POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_SOURCE_DIR}/assets"
            "$<TARGET_FILE_DIR:brickdjp>/assets"
)

if(BUILD_TESTING)
    add_executable(brickdjp_input_map_doc tests/InputMapDocumentation.cpp)
    target_include_directories(brickdjp_input_map_doc PRIVATE src)
    add_test(NAME brickdjp_input_map_documentation
        COMMAND brickdjp_input_map_doc --check "${CMAKE_SOURCE_DIR}/README.md")
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/test-fixtures")
    configure_file(tests/fixtures/tone.mp3
        "${CMAKE_CURRENT_BINARY_DIR}/test-fixtures/tone.mp3" COPYONLY)
    configure_file(tests/fixtures/tone.flac
        "${CMAKE_CURRENT_BINARY_DIR}/test-fixtures/tone.flac" COPYONLY)

    add_executable(brickdjp_ui_capture
        tests/UiScreenshotCapture.cpp
        src/core/Browser.cpp
        src/core/Playlist.cpp
        src/audio/AudioEngine.cpp
        src/core/MemoryBudget.cpp
        src/decode/DecodeThread.cpp
        src/decode/DecoderFactory.cpp
        src/decode/DetailAnalyzer.cpp
        src/decode/FlacDecoder.cpp
        src/decode/Mp3Decoder.cpp
        src/decode/M4aDecoder.cpp
        src/decode/AiffDecoder.cpp
        src/decode/WavDecoder.cpp
        src/ui/Renderer.cpp src/ui/RendererScreens.cpp
    )
    target_include_directories(brickdjp_ui_capture PRIVATE src third_party/dr_libs)
    target_link_libraries(brickdjp_ui_capture PRIVATE ${BRICKDJP_SDL2_MAIN_TARGET}
        ${BRICKDJP_SDL2_TARGET}
        ${BRICKDJP_SDL2_TTF_TARGET} Threads::Threads)
    add_dependencies(brickdjp_ui_capture brickdjp)
    target_compile_options(brickdjp_ui_capture PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME brickdjp_loop_icon
        COMMAND brickdjp_ui_capture "${CMAKE_CURRENT_BINARY_DIR}/test-fixtures/ui-check" loop-icon-check)
    set_tests_properties(brickdjp_loop_icon PROPERTIES
        ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy")

    add_executable(brickdjp_audio_test
        tests/AudioStreamingTest.cpp
        src/audio/AudioEngine.cpp
        src/core/MemoryBudget.cpp
        src/decode/DecodeThread.cpp
        src/decode/DecoderFactory.cpp
        src/decode/FlacDecoder.cpp
        src/decode/Mp3Decoder.cpp
        src/decode/M4aDecoder.cpp
        src/decode/AiffDecoder.cpp
        src/decode/WavDecoder.cpp
    )
    target_include_directories(brickdjp_audio_test PRIVATE src third_party/dr_libs)
    target_link_libraries(brickdjp_audio_test PRIVATE ${BRICKDJP_SDL2_MAIN_TARGET}
        ${BRICKDJP_SDL2_TARGET}
        Threads::Threads)
    target_compile_options(brickdjp_audio_test PRIVATE -Wall -Wextra -Wpedantic)
    add_executable(brickdjp_memory_probe
        tests/MemoryLoadProbe.cpp
        src/audio/AudioEngine.cpp
        src/core/MemoryBudget.cpp
        src/decode/DecodeThread.cpp
        src/decode/DecoderFactory.cpp
        src/decode/FlacDecoder.cpp
        src/decode/Mp3Decoder.cpp
        src/decode/M4aDecoder.cpp
        src/decode/AiffDecoder.cpp
        src/decode/WavDecoder.cpp
    )
    target_include_directories(brickdjp_memory_probe PRIVATE src third_party/dr_libs)
    target_link_libraries(brickdjp_memory_probe PRIVATE ${BRICKDJP_SDL2_MAIN_TARGET}
        ${BRICKDJP_SDL2_TARGET}
        Threads::Threads)
    add_executable(brickdjp_audio_endurance
        tests/AudioEnduranceTest.cpp
        src/audio/AudioEngine.cpp
        src/core/MemoryBudget.cpp
        src/decode/DecodeThread.cpp
        src/decode/DecoderFactory.cpp
        src/decode/FlacDecoder.cpp
        src/decode/Mp3Decoder.cpp
        src/decode/M4aDecoder.cpp
        src/decode/AiffDecoder.cpp
        src/decode/WavDecoder.cpp
    )
    target_include_directories(brickdjp_audio_endurance PRIVATE src third_party/dr_libs)
    target_link_libraries(brickdjp_audio_endurance PRIVATE ${BRICKDJP_SDL2_MAIN_TARGET}
        ${BRICKDJP_SDL2_TARGET}
        Threads::Threads)
    target_compile_options(brickdjp_audio_endurance PRIVATE -Wall -Wextra -Wpedantic)
    add_executable(brickdjp_corrupt_test
        tests/DecoderCorruptionTest.cpp
        src/decode/DecoderFactory.cpp
        src/decode/FlacDecoder.cpp
        src/decode/Mp3Decoder.cpp
        src/decode/M4aDecoder.cpp
        src/decode/AiffDecoder.cpp
        src/decode/WavDecoder.cpp
    )
    target_include_directories(brickdjp_corrupt_test PRIVATE src third_party/dr_libs)
    target_compile_options(brickdjp_corrupt_test PRIVATE -Wall -Wextra -Wpedantic)
    add_executable(brickdjp_mp3_length_test
        tests/Mp3UnknownLengthTest.cpp
        src/decode/DecoderFactory.cpp
        src/decode/FlacDecoder.cpp
        src/decode/Mp3Decoder.cpp
        src/decode/M4aDecoder.cpp
        src/decode/AiffDecoder.cpp
        src/decode/WavDecoder.cpp
    )
    target_include_directories(brickdjp_mp3_length_test PRIVATE src third_party/dr_libs)
    add_test(NAME brickdjp_mp3_unknown_length
        COMMAND brickdjp_mp3_length_test "${CMAKE_CURRENT_BINARY_DIR}/test-fixtures/tone.mp3")
    add_executable(brickdjp_abnormal_test
        tests/AbnormalValuesTest.cpp
        src/decode/DecoderFactory.cpp
        src/decode/FlacDecoder.cpp
        src/decode/Mp3Decoder.cpp
        src/decode/M4aDecoder.cpp
        src/decode/AiffDecoder.cpp
        src/decode/WavDecoder.cpp
    )
    target_include_directories(brickdjp_abnormal_test PRIVATE src third_party/dr_libs)
    add_test(NAME brickdjp_abnormal_values COMMAND brickdjp_abnormal_test)
    add_executable(brickdjp_m4a_test
        tests/M4aDecoderTest.cpp
        src/decode/DecoderFactory.cpp
        src/decode/FlacDecoder.cpp
        src/decode/M4aDecoder.cpp
        src/decode/Mp3Decoder.cpp
        src/decode/AiffDecoder.cpp
        src/decode/WavDecoder.cpp
    )
    target_include_directories(brickdjp_m4a_test PRIVATE src third_party/dr_libs)
    add_test(NAME brickdjp_m4a_decoder
        COMMAND brickdjp_m4a_test "${CMAKE_CURRENT_BINARY_DIR}/test-fixtures")
    set_tests_properties(brickdjp_m4a_decoder PROPERTIES FIXTURES_SETUP m4a_fixtures)
    add_test(NAME brickdjp_m4a_streaming
        COMMAND brickdjp_audio_test
            "test-fixtures/tone.m4a"
            "test-fixtures/tone_he.m4a"
            "test-fixtures/tone.aac"
    )
    set_tests_properties(brickdjp_m4a_streaming PROPERTIES
        ENVIRONMENT "SDL_AUDIODRIVER=dummy"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        FIXTURES_REQUIRED m4a_fixtures
    )
    add_executable(brickdjp_load_tx_test
        tests/TrackLoadTransactionTest.cpp
        src/core/Browser.cpp
        src/core/Playlist.cpp
        src/input/Input.cpp
        src/core/SessionPersistence.cpp
        src/audio/AudioEngine.cpp
        src/core/MemoryBudget.cpp
        src/core/TrackLoader.cpp
        src/core/BpmStore.cpp
        src/core/CueStore.cpp
        src/decode/DecodeThread.cpp
        src/decode/DetailAnalyzer.cpp
        src/decode/DecoderFactory.cpp
        src/decode/FlacDecoder.cpp
        src/decode/Mp3Decoder.cpp
        src/decode/M4aDecoder.cpp
        src/decode/AiffDecoder.cpp
        src/decode/WavDecoder.cpp
    )
    target_include_directories(brickdjp_load_tx_test PRIVATE src third_party/dr_libs)
    target_link_libraries(brickdjp_load_tx_test PRIVATE ${BRICKDJP_SDL2_MAIN_TARGET}
        ${BRICKDJP_SDL2_TARGET} ${BRICKDJP_SDL2_TTF_TARGET}
        Threads::Threads)
    target_compile_options(brickdjp_load_tx_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME brickdjp_load_transaction
        COMMAND brickdjp_load_tx_test "${CMAKE_CURRENT_BINARY_DIR}/test-fixtures"
                "${CMAKE_SOURCE_DIR}/tests/fixtures/session-v1.state")
    set_tests_properties(brickdjp_load_transaction PROPERTIES
        ENVIRONMENT "SDL_AUDIODRIVER=dummy"
        FIXTURES_REQUIRED m4a_fixtures
    )
    add_executable(brickdjp_eq_test tests/ParametricEqTest.cpp)
    target_include_directories(brickdjp_eq_test PRIVATE src)
    target_compile_options(brickdjp_eq_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME brickdjp_eq COMMAND brickdjp_eq_test)
    add_executable(brickdjp_timestretch_test tests/TimeStretchTest.cpp)
    target_include_directories(brickdjp_timestretch_test PRIVATE src)
    target_compile_options(brickdjp_timestretch_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME brickdjp_timestretch COMMAND brickdjp_timestretch_test)
    add_executable(brickdjp_resampler_test tests/RateResamplerTest.cpp)
    target_include_directories(brickdjp_resampler_test PRIVATE src)
    target_compile_options(brickdjp_resampler_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME brickdjp_resampler COMMAND brickdjp_resampler_test)
    add_executable(brickdjp_perf_stats_test tests/PerfStatsTest.cpp)
    target_include_directories(brickdjp_perf_stats_test PRIVATE src)
    target_compile_options(brickdjp_perf_stats_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME brickdjp_perf_stats COMMAND brickdjp_perf_stats_test)
    add_executable(brickdjp_aiff_test
        tests/AiffDecoderTest.cpp
        src/decode/AiffDecoder.cpp
        src/decode/DecoderFactory.cpp
        src/decode/FlacDecoder.cpp
        src/decode/Mp3Decoder.cpp
        src/decode/M4aDecoder.cpp
        src/decode/WavDecoder.cpp
    )
    target_include_directories(brickdjp_aiff_test PRIVATE src third_party/dr_libs)
    target_compile_options(brickdjp_aiff_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME brickdjp_aiff COMMAND brickdjp_aiff_test)
    add_executable(brickdjp_playlist_test
        tests/PlaylistTest.cpp
        src/core/Playlist.cpp
    )
    target_include_directories(brickdjp_playlist_test PRIVATE src)
    target_compile_options(brickdjp_playlist_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME brickdjp_playlist COMMAND brickdjp_playlist_test)
    add_executable(brickdjp_theme_test tests/ThemeTest.cpp)
    target_include_directories(brickdjp_theme_test PRIVATE src)
    add_test(NAME brickdjp_themes COMMAND brickdjp_theme_test)
    add_executable(brickdjp_detail_test
        tests/DetailWaveformTest.cpp
        src/decode/DetailAnalyzer.cpp
        src/decode/DecoderFactory.cpp
        src/decode/FlacDecoder.cpp
        src/decode/Mp3Decoder.cpp
        src/decode/M4aDecoder.cpp
        src/decode/AiffDecoder.cpp
        src/decode/WavDecoder.cpp
    )
    target_include_directories(brickdjp_detail_test PRIVATE src third_party/dr_libs)
    target_link_libraries(brickdjp_detail_test PRIVATE ${BRICKDJP_SDL2_TARGET} Threads::Threads)
    add_executable(brickdjp_detail_probe
        tests/DetailProbe.cpp
        src/decode/DetailAnalyzer.cpp
        src/decode/DecoderFactory.cpp
        src/decode/FlacDecoder.cpp
        src/decode/Mp3Decoder.cpp
        src/decode/M4aDecoder.cpp
        src/decode/AiffDecoder.cpp
        src/decode/WavDecoder.cpp
    )
    target_include_directories(brickdjp_detail_probe PRIVATE src third_party/dr_libs)
    target_link_libraries(brickdjp_detail_probe PRIVATE ${BRICKDJP_SDL2_TARGET} Threads::Threads)
    add_test(NAME brickdjp_detail_waveform COMMAND brickdjp_detail_test)
    add_executable(brickdjp_bpm_test
        tests/BpmTapTest.cpp
        src/core/BpmStore.cpp
        src/decode/DetailAnalyzer.cpp
        src/decode/DecoderFactory.cpp
        src/decode/FlacDecoder.cpp
        src/decode/Mp3Decoder.cpp
        src/decode/M4aDecoder.cpp
        src/decode/AiffDecoder.cpp
        src/decode/WavDecoder.cpp
    )
    target_include_directories(brickdjp_bpm_test PRIVATE src third_party/dr_libs)
    target_link_libraries(brickdjp_bpm_test PRIVATE ${BRICKDJP_SDL2_TARGET} Threads::Threads)
    add_test(NAME brickdjp_bpm_tap COMMAND brickdjp_bpm_test)
    add_executable(brickdjp_deck_feature_test
        tests/DeckFeatureTest.cpp
        src/core/CueStore.cpp
        src/decode/DetailAnalyzer.cpp
        src/decode/DecoderFactory.cpp
        src/decode/FlacDecoder.cpp
        src/decode/Mp3Decoder.cpp
        src/decode/M4aDecoder.cpp
        src/decode/AiffDecoder.cpp
        src/decode/WavDecoder.cpp
    )
    target_include_directories(brickdjp_deck_feature_test PRIVATE src third_party/dr_libs)
    target_link_libraries(brickdjp_deck_feature_test PRIVATE ${BRICKDJP_SDL2_TARGET}
        Threads::Threads)
    add_test(NAME brickdjp_deck_features COMMAND brickdjp_deck_feature_test)
    add_executable(brickdjp_warm_jump_test
        tests/WarmJumpTest.cpp
        src/audio/AudioEngine.cpp
    )
    target_include_directories(brickdjp_warm_jump_test PRIVATE src)
    target_compile_definitions(brickdjp_warm_jump_test PRIVATE SDL_MAIN_HANDLED)
    target_link_libraries(brickdjp_warm_jump_test PRIVATE ${BRICKDJP_SDL2_TARGET}
        Threads::Threads)
    add_test(NAME brickdjp_warm_jump COMMAND brickdjp_warm_jump_test)
    set_tests_properties(brickdjp_warm_jump PROPERTIES
        ENVIRONMENT "SDL_AUDIODRIVER=dummy")
    add_executable(brickdjp_input_test tests/InputRepeatTest.cpp)
    target_include_directories(brickdjp_input_test PRIVATE src)
    add_test(NAME brickdjp_input_repeat COMMAND brickdjp_input_test)
    get_target_property(BRICKDJP_INPUT_TEST_SOURCES brickdjp_load_tx_test SOURCES)
    list(REMOVE_ITEM BRICKDJP_INPUT_TEST_SOURCES tests/TrackLoadTransactionTest.cpp)
    add_executable(brickdjp_input_controller_test tests/InputControllerTest.cpp
        ${BRICKDJP_INPUT_TEST_SOURCES})
    target_include_directories(brickdjp_input_controller_test PRIVATE src third_party/dr_libs)
    target_link_libraries(brickdjp_input_controller_test PRIVATE ${BRICKDJP_SDL2_MAIN_TARGET}
        ${BRICKDJP_SDL2_TARGET} ${BRICKDJP_SDL2_TTF_TARGET} Threads::Threads)
    add_test(NAME brickdjp_input_controller COMMAND brickdjp_input_controller_test)
    set_tests_properties(brickdjp_input_controller PROPERTIES ENVIRONMENT "SDL_AUDIODRIVER=dummy")
    add_executable(brickdjp_audio_boundary_test tests/AudioBoundaryTest.cpp
        ${BRICKDJP_INPUT_TEST_SOURCES})
    target_include_directories(brickdjp_audio_boundary_test PRIVATE src third_party/dr_libs)
    target_link_libraries(brickdjp_audio_boundary_test PRIVATE ${BRICKDJP_SDL2_MAIN_TARGET}
        ${BRICKDJP_SDL2_TARGET} ${BRICKDJP_SDL2_TTF_TARGET} Threads::Threads)
    add_test(NAME brickdjp_audio_boundary COMMAND brickdjp_audio_boundary_test)
    add_executable(brickdjp_browser_test tests/BrowserTest.cpp
        src/ui/Renderer.cpp src/ui/RendererScreens.cpp ${BRICKDJP_INPUT_TEST_SOURCES})
    target_include_directories(brickdjp_browser_test PRIVATE src third_party/dr_libs)
    target_link_libraries(brickdjp_browser_test PRIVATE ${BRICKDJP_SDL2_MAIN_TARGET}
        ${BRICKDJP_SDL2_TARGET} ${BRICKDJP_SDL2_TTF_TARGET} Threads::Threads)
    add_test(NAME brickdjp_browser COMMAND brickdjp_browser_test)
    set_tests_properties(brickdjp_browser PROPERTIES
        ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy")
    add_executable(brickdjp_session_test
        tests/SessionPersistenceTest.cpp
        src/core/SessionPersistence.cpp
    )
    target_include_directories(brickdjp_session_test PRIVATE src)
    target_compile_options(brickdjp_session_test PRIVATE -Wall -Wextra -Wpedantic)
    add_executable(brickdjp_ui_layout_test tests/UiLayoutTest.cpp)
    target_include_directories(brickdjp_ui_layout_test PRIVATE src)
    target_compile_definitions(brickdjp_ui_layout_test PRIVATE SDL_MAIN_HANDLED)
    target_link_libraries(brickdjp_ui_layout_test PRIVATE ${BRICKDJP_SDL2_TARGET})
    target_compile_options(brickdjp_ui_layout_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME brickdjp_audio_streaming COMMAND brickdjp_audio_test)
    set_tests_properties(brickdjp_audio_streaming PROPERTIES
        ENVIRONMENT "SDL_AUDIODRIVER=dummy"
    )
    add_test(NAME brickdjp_codec_streaming
        COMMAND brickdjp_audio_test
            "test-fixtures/tone.mp3"
            "test-fixtures/tone.flac"
    )
    add_test(NAME brickdjp_corrupt_decoders COMMAND brickdjp_corrupt_test)
    add_test(NAME brickdjp_audio_endurance
        COMMAND brickdjp_audio_endurance --duration-seconds 5
    )
    add_test(NAME brickdjp_session_persistence COMMAND brickdjp_session_test)
    add_test(NAME brickdjp_ui_layout COMMAND brickdjp_ui_layout_test)
    if(UNIX)
        add_test(NAME brickdjp_launcher
            COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/LauncherTest.sh"
                    "${CMAKE_CURRENT_SOURCE_DIR}")
    endif()
    set_tests_properties(brickdjp_codec_streaming PROPERTIES
        ENVIRONMENT "SDL_AUDIODRIVER=dummy"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    )
    set_tests_properties(brickdjp_audio_endurance PROPERTIES
        ENVIRONMENT "SDL_AUDIODRIVER=dummy"
    )
endif()
