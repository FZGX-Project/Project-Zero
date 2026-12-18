# The `ci` label (included by tests/CMakeLists.txt): the tests GitHub Actions runs (.github/workflows/windows.yml,
# through tools/ci/build_and_test.sh). A ci test needs no game data, no graphics card and no setting of this PC: it
# passes on a fresh clone with only the toolchain, the Vulkan SDK and Python 3 (no FZGX_DATA, no FZGX_* at all):
#   ctest -L "^ci$" -j 4 --timeout 300 --output-on-failure --output-junit <file>
#   python -I tools/test/check_ci_results.py <build> <file>
# The second line fails when a ci test was skipped, did not run or is missing from the results (a test that skips
# without its data would otherwise still give "100% tests passed").
#
# Rules for the list (the configure step checks them in the full development build, where every test exists):
#   - every name is a test of this build;
#   - a ci test cannot skip: no SKIP_REGULAR_EXPRESSION and no SKIP_RETURN_CODE (those are the tests that need the
#     game data, a graphics card or another device);
#   - a ci test is not long and not a sweep test;
#   - the setup tests of the fixtures a ci test requires are ci tests too (ctest runs them anyway).
# Left out on purpose: every test that opens the launcher or the game in a window (they need a graphics card:
# app_launcher_audio_notice, app_launcher_focus, app_launcher_gamepad, app_launcher_without_console,
# package_folder_launcher_smoke, package_folder_detached_smoke). A test that fails only because of GitHub's machine
# leaves the list with a comment saying why.
# The configure step writes the names to <build>/fzgx_ci_tests.txt (check_ci_results.py reads it).
#
# The checks of GitHub Actions' own steps, tested here (seconds each, also quick):
# - ci_results_selftest (tools/test/check_ci_results.py --self-test): made-up ctest results (JUnit) in the build folder:
#   all passed is ok; a skipped, failed, missing or extra test, no tests and an empty list fail;
# - ci_artifacts_selftest (tools/ci/check_artifacts.sh --self-test, Git Bash; on Linux the system's bash): made-up
#   results folders: only *.xml, *.log and *.txt directly in the folder pass; a program, library, archive, debug file,
#   save, other file or subfolder fails.
#
# On Linux (docs/BUILDING.md "Linux") the list leaves out the tests of Windows' own parts, which a Linux build does not
# have (the end of this file).
if(Python3_FOUND)
  add_test(NAME ci_results_selftest
           COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/test/check_ci_results.py
                   --self-test ${CMAKE_CURRENT_BINARY_DIR}/ci_results_selftest)
  set_tests_properties(ci_results_selftest PROPERTIES TIMEOUT 60
                       PASS_REGULAR_EXPRESSION "check_ci_results self-test: ok")
  list(APPEND fzgx_quick_tests ci_results_selftest)
endif()
set(fzgx_ci_bash "${fzgx_package_bash}")
if(NOT WIN32)
  find_program(FZGX_BASH bash)
  if(FZGX_BASH)
    set(fzgx_ci_bash "${FZGX_BASH}")
  endif()
endif()
if(fzgx_ci_bash)
  add_test(NAME ci_artifacts_selftest
           COMMAND ${fzgx_ci_bash} ${PROJECT_SOURCE_DIR}/tools/ci/check_artifacts.sh
                   --self-test ${CMAKE_CURRENT_BINARY_DIR}/ci_artifacts_selftest)
  set_tests_properties(ci_artifacts_selftest PROPERTIES TIMEOUT 60
                       PASS_REGULAR_EXPRESSION "check_artifacts self-test: ok")
  list(APPEND fzgx_quick_tests ci_artifacts_selftest)
endif()

set(fzgx_ci_tests
  # the checks of GitHub Actions' own steps
  ci_results_selftest ci_artifacts_selftest
  # the program's options, output and files without a window (seconds each)
  app_bad_option_console app_bad_option_detached app_console_switch_pipes app_cpu_check app_help_pipe app_import_saves
  app_log_without_console app_manifest app_menu_combo app_message_box_buttons app_settings app_settings_focus
  app_unattended_crt_errors app_version_resource app_version_suffix app_version_text app_version_text_selftest
  app_window_subsystem box_probe_selftest crash_helpers diag stall_capture
  # the platform layer, formats and the console's maths
  audio card dvd extract float_mode float_mode_daz float_mode_ieee jpeg mwsfd mwsfd_device pad pad_host sched vi
  render_gl_embed_includes render_gl_shader_sync render_pipeline_list render_texdecode render_texencode
  save_import save_import_layout
  # the game's converters and guards
  game_coli_file game_fzc_file game_gekko_float game_libc_guard game_libc_guard_selftest game_module_sections
  game_msl_math game_msl_stdlib game_replay_machine game_sound_no_car
  # the repository's checks (docs, headers, lines, the clean-code rules, the layouts of the game's structures)
  clean_check clean_check_selftest docs_check docs_check_selftest header_lines header_lines_selftest line_lengths
  line_lengths_selftest parity_layout_lint problems_list problems_list_selftest public_text public_text_selftest
  repo_port_todos same_code_selftest
  # the test tools' own self-tests
  compare_runs_selftest contact_sheet_selftest ending_sweep_scripts endings_selftest longplay_report_selftest
  longplay_selftest report_drive_selftest rewards_selftest scenario_check_captures_selftest sweep_tier_check
  # the play folder (Git Bash and Python 3; the release layout, the licences, updating a player's folder)
  package_licenses_table package_play_folder package_play_folder_update
)
if(NOT WIN32)
  # Windows' own parts (tests/cmake/v090_window.cmake, v091_boxes.cmake, v0100_import.cmake): the console and window
  # subsystems, the program's resource and manifest, message boxes and the box probe that reads them (also the save
  # import's questions), the C runtime's error boxes; and the play folder (tests/cmake/v090_package.cmake), until a
  # Linux play folder exists; and same_code_selftest (tests/cmake/v0120_clean.cmake: the Windows build's object
  # formats).
  list(REMOVE_ITEM fzgx_ci_tests
    app_bad_option_console app_bad_option_detached app_console_switch_pipes app_import_saves app_log_without_console
    app_manifest app_message_box_buttons app_unattended_crt_errors app_version_resource app_window_subsystem
    box_probe_selftest package_licenses_table package_play_folder package_play_folder_update
    same_code_selftest)
endif()

# Gives every test of fzgx_ci_tests the label ci and checks the rules above; writes <build>/fzgx_ci_tests.txt.
function(fzgx_label_ci_tests)
  set(found "")
  set(stack "${CMAKE_CURRENT_SOURCE_DIR}")
  while(stack)
    list(POP_FRONT stack dir)
    get_property(tests DIRECTORY "${dir}" PROPERTY TESTS)
    foreach(test IN LISTS tests)
      get_property(provides TEST "${test}" DIRECTORY "${dir}" PROPERTY FIXTURES_SETUP)
      foreach(fixture IN LISTS provides)
        set_property(GLOBAL APPEND PROPERTY "FZGX_CI_FIXTURE_${fixture}" "${test}")
      endforeach()
      if(test IN_LIST fzgx_ci_tests)
        list(APPEND found "${test}")
        set_property(GLOBAL PROPERTY "FZGX_CI_DIR_${test}" "${dir}")
        set_property(TEST "${test}" DIRECTORY "${dir}" APPEND PROPERTY LABELS ci)
      endif()
    endforeach()
    get_property(subdirs DIRECTORY "${dir}" PROPERTY SUBDIRECTORIES)
    list(APPEND stack ${subdirs})
  endwhile()
  # the full development build (the game, the renderer, Python 3) has every test of the list: there a broken rule
  # stops the configure step; a reduced build only says so
  if(TARGET fzgx AND TARGET fzgx_render AND Python3_FOUND)
    set(kind FATAL_ERROR)
  else()
    set(kind STATUS)
  endif()
  set(problems "")
  foreach(test IN LISTS fzgx_ci_tests)
    if(NOT test IN_LIST found)
      list(APPEND problems "${test} is not a test of this build")
    endif()
  endforeach()
  get_property(sweep_tests GLOBAL PROPERTY FZGX_SWEEP_TEST_NAMES)
  foreach(test IN LISTS found)
    get_property(dir GLOBAL PROPERTY "FZGX_CI_DIR_${test}")
    get_property(skip_re TEST "${test}" DIRECTORY "${dir}" PROPERTY SKIP_REGULAR_EXPRESSION)
    get_property(skip_rc TEST "${test}" DIRECTORY "${dir}" PROPERTY SKIP_RETURN_CODE)
    if(NOT "${skip_re}" STREQUAL "" OR NOT "${skip_rc}" STREQUAL "")
      list(APPEND problems "${test} can skip (SKIP_REGULAR_EXPRESSION / SKIP_RETURN_CODE)")
    endif()
    get_property(labels TEST "${test}" DIRECTORY "${dir}" PROPERTY LABELS)
    if("long" IN_LIST labels OR test IN_LIST sweep_tests)
      list(APPEND problems "${test} is a long or sweep test")
    endif()
    get_property(required TEST "${test}" DIRECTORY "${dir}" PROPERTY FIXTURES_REQUIRED)
    foreach(fixture IN LISTS required)
      get_property(setups GLOBAL PROPERTY "FZGX_CI_FIXTURE_${fixture}")
      foreach(setup IN LISTS setups)
        if(NOT setup IN_LIST fzgx_ci_tests)
          list(APPEND problems "${test} requires the fixture ${fixture}, whose setup test ${setup} is not a ci test")
        endif()
      endforeach()
    endforeach()
  endforeach()
  foreach(problem IN LISTS problems)
    message(${kind} "ci tests (tests/ci_tests.cmake): ${problem}")
  endforeach()
  list(LENGTH found n_found)
  list(SORT found)
  string(REPLACE ";" "\n" listing "${found}")
  file(WRITE "${CMAKE_BINARY_DIR}/fzgx_ci_tests.txt"
       "# the tests of the label ci (tests/ci_tests.cmake; written by the configure step)\n${listing}\n")
  message(STATUS "ci tests: ${n_found} (label ci, tests/ci_tests.cmake)")
endfunction()
cmake_language(DEFER CALL fzgx_label_ci_tests)
