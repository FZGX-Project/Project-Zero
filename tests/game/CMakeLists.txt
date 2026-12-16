# Game-code tests: the file converters of src/game (linked from the fzgx_game library). The data tests need
# FZGX_DATA=<extracted data folder>.

# course collision files (main/coli_file.c)
add_executable(test_coli_file test_coli_file.c)
target_link_libraries(test_coli_file PRIVATE fzgx_game)
add_test(NAME game_coli_file COMMAND test_coli_file)
if(WIN32)
  # the game library brings in the port's SDL3 imports: the SDL3 DLL next to the test (build directory only)
  add_custom_command(TARGET test_coli_file POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_RUNTIME_DLLS:test_coli_file> $<TARGET_FILE_DIR:test_coli_file>
    COMMAND_EXPAND_LISTS)
endif()

# ".mta" motion files (main/mta_file.c); exits with 77 (skipped) after its synthetic part without FZGX_DATA
add_executable(test_mta test_mta.cpp)
target_link_libraries(test_mta PRIVATE fzgx_game fzgx_extract)
add_test(NAME game_mta COMMAND test_mta)
set_tests_properties(game_mta PROPERTIES SKIP_RETURN_CODE 77)

# ".fmi" machine information files (main/fmi_file.c); exits with 77 (skipped) after its synthetic part without
# FZGX_DATA
add_executable(test_fmi test_fmi.cpp)
target_link_libraries(test_fmi PRIVATE fzgx_game fzgx_extract)
add_test(NAME game_fmi COMMAND test_fmi)
set_tests_properties(game_fmi PROPERTIES SKIP_RETURN_CODE 77)

# custom machines in the replay bit stream (main/replay.c)
add_executable(test_replay_machine test_replay_machine.c)
target_link_libraries(test_replay_machine PRIVATE fzgx_game)
add_test(NAME game_replay_machine COMMAND test_replay_machine)

# the race sound updates with a sound slot without a machine (main/sound.c: the timers of machine 255 on the
# console's bytes, flags and speed 0)
add_executable(test_sound_no_car test_sound_no_car.c)
target_link_libraries(test_sound_no_car PRIVATE fzgx_game)
add_test(NAME game_sound_no_car COMMAND test_sound_no_car)

# fresh data of the menu modules on every load (src/game/dol/modules.c, module_sections.h): test_module_data_title.c is
# compiled as part of the title module's data; exits with 77 (skipped) in a build without FZGX_MODULE_SECTIONS
add_executable(test_module_data test_module_data.c test_module_data_title.c)
target_link_libraries(test_module_data PRIVATE fzgx_game)
fzgx_module_sources(title test_module_data_title.c)
add_test(NAME game_module_data COMMAND test_module_data)
set_tests_properties(game_module_data PROPERTIES SKIP_RETURN_CODE 77)

# the module sections of the executable: no other data in them, no module static outside them
# (tools/check_module_sections.py; needs Python 3, llvm-nm and llvm-objdump)
find_package(Python3 COMPONENTS Interpreter QUIET)
if(FZGX_MODULE_SECTIONS AND TARGET fzgx AND Python3_Interpreter_FOUND AND CMAKE_NM AND CMAKE_OBJDUMP)
  file(GENERATE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/fzgx_game_objects.txt
       CONTENT "$<JOIN:$<TARGET_OBJECTS:fzgx_game>,\n>\n")
  set(fzgx_module_sections_options "")
  if(FZGX_SANITIZE STREQUAL "address")
    set(fzgx_module_sections_options --sanitizer-data)  # the checking build's own data (tools/check_module_sections.py)
  endif()
  add_test(NAME game_module_sections
           COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/check_module_sections.py --nm ${CMAKE_NM}
                   --objdump ${CMAKE_OBJDUMP} --objects ${CMAKE_CURRENT_BINARY_DIR}/fzgx_game_objects.txt
                   --exe $<TARGET_FILE:fzgx> ${fzgx_module_sections_options})
endif()

# machine state files of the arcade controls explanation (main/fzc_file.c); synthetic files always, the disc's
# operation/op_fzc_*.bin with FZGX_DATA (GFZE01 has none)
add_executable(test_fzc_file test_fzc_file.c)
target_link_libraries(test_fzc_file PRIVATE fzgx_game)
add_test(NAME game_fzc_file COMMAND test_fzc_file)

# the console's float details (game.h ppc_frsqrte & co., third_party/gekko_estimates, dol/mathutil.c's reciprocal
# square root; docs/FLOATS.md); compiled with the game code's float flags
add_executable(test_gekko_float test_gekko_float.c)
target_link_libraries(test_gekko_float PRIVATE fzgx_game fzgx_game_floats)
add_test(NAME game_gekko_float COMMAND test_gekko_float)

# main.dol's C library math (dol/msl_math.c: MSL's fdlibm acos, sin, cos, pow, log, log10): special values and
# agreement with the host's C library within one unit in the last place; compiled with the game code's float flags
add_executable(test_msl_math test_msl_math.c)
target_link_libraries(test_msl_math PRIVATE fzgx_game fzgx_game_floats)
add_test(NAME game_msl_math COMMAND test_msl_math)
