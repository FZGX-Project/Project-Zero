# 0.11.0: the checking build (docs/OUT_OF_BOUNDS.md): -DFZGX_SANITIZE=address builds the program and its tests with
# the address sanitizer and array-bounds checks, and the heap guard reports reads and writes past the end of the game's
# heap blocks. Included by tests/CMakeLists.txt after v0110_p1000.cmake. The release build (FZGX_SANITIZE off) is not
# changed by anything in this file.
#
# In the checking build only:
# - sanitizer_heap_selftest (quick; tests/port/test_heap_guard.c, check_heap_guard.cmake): the heap guard's reports;
# - the label no_sanitizer on the tests that cannot pass there (run the others with ctest -LE "^no_sanitizer$"):
#   the crash reports (the sanitizer takes the deliberate crash itself), the play folder (the program needs the
#   sanitizer's DLL, which is no part of a release) and the Silver Rat heap tests at two arena addresses (the
#   sanitizer's shadow memory takes those addresses);
# - for every test: its time limit times 3 (the checked program runs about 2.7 times slower) and the sanitizers'
#   options: go on after a report, no leak check, both sanitizers' reports into <build>/sanitizer_logs/<test>.<process
#   id> (one file per program run), read by tools/audit/triage.py;
# - game_module_sections leaves the sanitizers' own data in the module objects out (tests/game/CMakeLists.txt; the
#   game's statics stay checked).
if(NOT FZGX_SANITIZE STREQUAL "address")
  return()
endif()

if(TARGET fzgx_port)
  add_executable(test_heap_guard ${CMAKE_CURRENT_SOURCE_DIR}/port/test_heap_guard.c
                                 ${PROJECT_SOURCE_DIR}/src/game/dol/osalloc.c)
  target_include_directories(test_heap_guard PRIVATE ${PROJECT_SOURCE_DIR}/include ${PROJECT_SOURCE_DIR}/src/game)
  target_link_libraries(test_heap_guard PRIVATE fzgx_port)
  add_test(NAME sanitizer_heap_selftest
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:test_heap_guard>
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/port/check_heap_guard.cmake)
  set_tests_properties(sanitizer_heap_selftest PROPERTIES TIMEOUT 60)
  list(APPEND fzgx_quick_tests sanitizer_heap_selftest)
endif()

set(fzgx_no_sanitizer_tests scenario_crash_report scenario_crash_report_hidden package_play_folder
    package_play_folder_update scenario_gp_ending_35_silver_rat_heap_30000000000
    scenario_gp_ending_35_silver_rat_heap_300E0000000 scenario_gp_ending_35_silver_rat_heap_same)
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/sanitizer_logs)

# after every directory added its tests (a deferred call of this directory, like fzgx_label_test_tiers)
function(fzgx_sanitize_tests dir)
  get_property(tests DIRECTORY "${dir}" PROPERTY TESTS)
  foreach(test IN LISTS tests)
    if(test IN_LIST fzgx_no_sanitizer_tests)
      set_property(TEST "${test}" DIRECTORY "${dir}" APPEND PROPERTY LABELS no_sanitizer)
    endif()
    get_property(seconds TEST "${test}" DIRECTORY "${dir}" PROPERTY TIMEOUT)
    if(seconds)
      math(EXPR seconds "${seconds} * 3")
      set_property(TEST "${test}" DIRECTORY "${dir}" PROPERTY TIMEOUT ${seconds})
    endif()
    set(log "${CMAKE_BINARY_DIR}/sanitizer_logs/${test}")
    set_property(TEST "${test}" DIRECTORY "${dir}" APPEND PROPERTY ENVIRONMENT
                 "ASAN_OPTIONS=halt_on_error=0 detect_leaks=0 symbolize=1 log_path='${log}'"
                 "UBSAN_OPTIONS=halt_on_error=0 print_stacktrace=1 log_path='${log}'")
  endforeach()
  get_property(subdirs DIRECTORY "${dir}" PROPERTY SUBDIRECTORIES)
  foreach(sub IN LISTS subdirs)
    fzgx_sanitize_tests("${sub}")
  endforeach()
endfunction()
cmake_language(DEFER CALL fzgx_sanitize_tests "${CMAKE_CURRENT_SOURCE_DIR}")
