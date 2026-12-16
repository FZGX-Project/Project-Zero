add_executable(test_audio test_audio.cpp)
target_link_libraries(test_audio PRIVATE fzgx_port)
add_test(NAME audio COMMAND test_audio)
# The sound card chosen by name follows the devices that come and go (0.9.1; tests/cmake/v091_audio.cmake), on SDL's
# silent dummy driver: the test program asks SDL for it and the environment too (never a real sound card).
add_test(NAME audio_device_switch COMMAND test_audio device-switch)
set_tests_properties(audio_device_switch PROPERTIES TIMEOUT 60 SKIP_REGULAR_EXPRESSION "device switch test skipped"
                                                    ENVIRONMENT "SDL_AUDIO_DRIVER=dummy")

# development tool: decodes the disc's ADX/AHX files to WAV
add_executable(sndplay sndplay.cpp)
target_link_libraries(sndplay PRIVATE fzgx_port)
