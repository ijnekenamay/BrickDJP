add_executable(djplayer_audio_format_tests audio_format_tests.cpp)
target_link_libraries(
    djplayer_audio_format_tests
    PRIVATE
    djplayer_core
)

add_test(
    NAME audio_format
    COMMAND djplayer_audio_format_tests
)

add_executable(djplayer_input_tests input_tests.cpp)
target_link_libraries(
    djplayer_input_tests
    PRIVATE
    djplayer_core
)

add_test(
    NAME input
    COMMAND djplayer_input_tests
)

configure_file(
    ${CMAKE_SOURCE_DIR}/config/defaults.json
    ${CMAKE_CURRENT_BINARY_DIR}/defaults.json
    COPYONLY
)

add_executable(djplayer_json_tests json_tests.cpp)
target_link_libraries(
    djplayer_json_tests
    PRIVATE
    djplayer_core
)

add_test(
    NAME json
    COMMAND djplayer_json_tests
)

add_executable(djplayer_settings_tests settings_tests.cpp)
target_link_libraries(
    djplayer_settings_tests
    PRIVATE
    djplayer_core
)
target_compile_definitions(
    djplayer_settings_tests
    PRIVATE
    DJPLAYER_DEFAULTS_PATH="${CMAKE_CURRENT_BINARY_DIR}/defaults.json"
)

add_test(
    NAME settings
    COMMAND djplayer_settings_tests
)

add_executable(djplayer_queue_ring_buffer_tests queue_ring_buffer_tests.cpp)
target_link_libraries(
    djplayer_queue_ring_buffer_tests
    PRIVATE
    djplayer_core
)

add_test(
    NAME queue_ring_buffer
    COMMAND djplayer_queue_ring_buffer_tests
)

add_executable(djplayer_wav_decoder_tests wav_decoder_tests.cpp)
target_link_libraries(
    djplayer_wav_decoder_tests
    PRIVATE
    djplayer_core
)

add_test(
    NAME wav_decoder
    COMMAND djplayer_wav_decoder_tests
)

add_executable(djplayer_audio_resampler_tests audio_resampler_tests.cpp)
target_link_libraries(
    djplayer_audio_resampler_tests
    PRIVATE
    djplayer_core
)

add_test(
    NAME audio_resampler
    COMMAND djplayer_audio_resampler_tests
)

add_executable(djplayer_deck_controller_tests deck_controller_tests.cpp)
target_link_libraries(
    djplayer_deck_controller_tests
    PRIVATE
    djplayer_core
)

add_test(
    NAME deck_controller
    COMMAND djplayer_deck_controller_tests
)

add_executable(djplayer_audio_engine_tests audio_engine_tests.cpp)
target_link_libraries(
    djplayer_audio_engine_tests
    PRIVATE
    djplayer_core
)

add_test(
    NAME audio_engine
    COMMAND djplayer_audio_engine_tests
)

add_executable(djplayer_waveform_pyramid_tests waveform_pyramid_tests.cpp)
target_link_libraries(
    djplayer_waveform_pyramid_tests
    PRIVATE
    djplayer_core
)

add_test(
    NAME waveform_pyramid
    COMMAND djplayer_waveform_pyramid_tests
)

add_executable(djplayer_file_browser_tests file_browser_tests.cpp)
target_link_libraries(
    djplayer_file_browser_tests
    PRIVATE
    djplayer_core
)

add_test(
    NAME file_browser
    COMMAND djplayer_file_browser_tests
)

if(DJPLAYER_SDL2_AVAILABLE)
    add_test(
        NAME host_simulator_smoke
        COMMAND djplayer_host --smoke-test
    )

    add_executable(
        djplayer_audio_output_tests
        audio_output_tests.cpp
    )
    target_link_libraries(
        djplayer_audio_output_tests
        PRIVATE
        djplayer_platform
    )
    add_test(
        NAME audio_output
        COMMAND djplayer_audio_output_tests
    )
endif()
