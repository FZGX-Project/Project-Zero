# 0.5.0, the assets' tests: the start-up logo and the synthesized sound waves read from the disc's sys/main.dol
# (docs/AUDIO.md "sasnd", docs/ARCHITECTURE.md). Included by tests/CMakeLists.txt after the test tiers' list and the
# 0.4.0 files, so its quick tests are appended to fzgx_quick_tests here; the labels (full, quick) are given by the
# deferred call at the end of tests/CMakeLists.txt, also to tests registered in the subdirectories (tests/app,
# tests/audio, tests/port: their targets can be used here with if(TARGET ...)).
#
# The tests this file adds (each under 20 s, quick tier):
# - app_dol_assets (tests/app/test_dol_assets.cpp): the DOL header's sections, an object's address -> file offset, the
#   refusal of an object across a section or past the end of the file and of a wrong SHA-1 (the black / silent
#   fallback); with FZGX_DATA (else exit code 77 = skipped for that part) the logo and the waves are main.dol's bytes,
#   their pointer slots hold their addresses. Only hashes, addresses and sizes in the repository, never disc bytes.
#   Always: the start-up logo's hold rule (src/app/boot_logo_hold.h).
# - app_boot_logo: the first frames of a headless virtual-time run show the Nintendo / SEGA logo in its two bands.
# - app_boot_logo_hold: --boot-logo-hold N keeps the logo the measured span (port span + N), then the AV logo, and no
#   "stall:" line; the session log names the hold and its reason; an input script's "0 !boot-logo-hold=N" alone (the
#   first line of a problem report's input.txt) keeps it as long.
# - audio_synth_waves_unused (tests/audio/test_synth_waves.cpp): no tone, sound effect or sequence note of PACK0-3
#   reaches a synthesized wave but the unused program-0 tone.
# - vi (existing, tests/port): VIHoldBootLogo presents the last picture N times; 0 returns at once.

# app_dol_assets (tests/app/test_dol_assets.cpp, under 1 s): the made-up DOL part always runs; the main.dol part needs
# FZGX_DATA (exit code 77 = skipped without it). Not in the build of the extractor only (-DFZGX_BUILD_GAME=OFF), which
# has no port layer.
if(TARGET fzgx_port)
  add_executable(test_dol_assets ${CMAKE_CURRENT_SOURCE_DIR}/app/test_dol_assets.cpp
                                 ${PROJECT_SOURCE_DIR}/src/app/dol_assets.cpp)
  target_include_directories(test_dol_assets PRIVATE ${PROJECT_SOURCE_DIR}/src/app)
  target_link_libraries(test_dol_assets PRIVATE fzgx_extract fzgx_port)
  add_test(NAME app_dol_assets COMMAND test_dol_assets)
  set_tests_properties(app_dol_assets PROPERTIES SKIP_RETURN_CODE 77)
  list(APPEND fzgx_quick_tests app_dol_assets)
endif()

# audio_synth_waves_unused (tests/audio/test_synth_waves.cpp, under 1 s): needs FZGX_DATA (exit code 77 = skipped).
add_executable(test_synth_waves ${CMAKE_CURRENT_SOURCE_DIR}/audio/test_synth_waves.cpp)
target_include_directories(test_synth_waves PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/audio)
target_compile_features(test_synth_waves PRIVATE cxx_std_20)
add_test(NAME audio_synth_waves_unused COMMAND test_synth_waves)
set_tests_properties(audio_synth_waves_unused PROPERTIES SKIP_RETURN_CODE 77)
list(APPEND fzgx_quick_tests audio_synth_waves_unused)

# app_boot_logo (about 3 s) and app_boot_logo_hold (about 12 s: a headless run, a real-time run in a hidden window and a
# headless run with the script line):
# tests/app/check_boot_logo.py (needs FZGX_DATA: "boot logo test skipped" without it).
find_package(Python3 COMPONENTS Interpreter QUIET)
if(TARGET fzgx AND Python3_FOUND)
  foreach(mode IN ITEMS logo hold)
    set(name app_boot_logo)
    if(mode STREQUAL "hold")
      set(name app_boot_logo_hold)
    endif()
    add_test(NAME ${name}
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/app/check_boot_logo.py $<TARGET_FILE:fzgx>
                     ${PROJECT_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR}/boot_logo_${mode} ${mode})
    set_tests_properties(${name} PROPERTIES TIMEOUT 240 SKIP_REGULAR_EXPRESSION "boot logo test skipped")
    list(APPEND fzgx_quick_tests ${name})
  endforeach()
endif()
