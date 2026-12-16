# 0.9.0: the play folder in its release layout (tools/package/make_play_folder.sh) and the launcher's About and
# Controls pages. Included by tests/CMakeLists.txt after v090_window.cmake, so its quick tests are appended to
# fzgx_quick_tests here; the labels (full, quick) are given by the deferred call at the end of tests/CMakeLists.txt.
#
# The tests of the folder's files and licences, the release zip, the update of an existing folder and the program
# started from the folder:
#   package_licenses_table (quick, Python only, under 1 s): tools/package/check_play_folder.py --table-only: the About
#     page's licence table (src/app/ui/licenses_table.h) has a row for every folder of third_party/, every row's
#     source exists, its licence file names are unique and plain.
#   package_play_folder (quick, about 15 s): make_play_folder.sh --release with the symbols archive and the zip into a
#     folder of its own (tests/package/check_package.cmake MODE release): the folder holds exactly the release files
#     and the table's licences, its program has its application manifest (Common Controls 6), no debug information but
#     its symbol table and imports only what every Windows has, the archive holds the full program by build id, the
#     zip is the folder under ProjectZero\, the folder's program starts with only Windows' own folders on PATH; the
#     refusals (a folder that is not empty, a zip whose top folder would not be ProjectZero, a version text that is not
#     a release's, the archive's build id with another program in it or with an incomplete entry, an archive inside the
#     folder, a build of another source tree, a build whose compiler is nowhere) leave everything as it was.
#   package_play_folder_update (quick, about 10 s): a made-up player's folder updated (MODE update): its data, saves
#     and old symbols are untouched (also the symbols of 10 older versions in the folder's own symbols\), the old
#     program file fzgx.exe and old licence files are gone.
#   package_folder_launcher_smoke (full; the GPU, about 5 s): the release folder's own program started as a player
#     starts it (no --save: the folder's own save\, only Windows' folders on PATH), the launcher in a window that is
#     never shown, then Quit: exit 0 and the session log that is new in the folder names the graphics API
#     (tests/package/check_folder_smoke.cmake). Every test that starts the folder's program requires the fixture
#     package_release_folder (package_play_folder makes the folder); the ones that run it in place take the resource
#     lock package_play_folder_save.
#   package_folder_detached_smoke (full; the GPU, about 5 s): the closest automatic start on a fresh PC: a copy of the
#     release folder without save\ (its own saves and logs) whose program tests/app/start_detached.c starts the way
#     Explorer or a shortcut does (no standard handles, no console, on a desktop nobody sees, in a job that ends it
#     after 90 s), only Windows' folders on PATH, the launcher's test mode, then Quit: exit 0, and the copy's one
#     session log has the command line, the graphics API and "output: stdout none, stderr none"
#     (check_folder_smoke.cmake COPY, HELPER).
# They need Git Bash (the script is a bash script): Git's own bash.exe first, then one on PATH, taken only when
# `uname -s` says MINGW or MSYS (Windows' bash.exe of the Windows Subsystem for Linux runs Linux, not this script; one
# in the Windows folder is that one and is not even started: a Linux never started before would wait for a user name).
# The check runs at most 20 s with no input. Without Git Bash or Python 3 the tests are left out and the configure
# step says so.
if(WIN32 AND TARGET fzgx)
  find_program(FZGX_BASH bash HINTS "$ENV{ProgramW6432}/Git/bin" "$ENV{ProgramFiles}/Git/bin" NO_DEFAULT_PATH)
  if(NOT FZGX_BASH)
    find_program(FZGX_BASH bash)
  endif()
  set(fzgx_package_bash "")
  set(fzgx_package_uname "")
  set(fzgx_package_windows_bash FALSE)
  if(FZGX_BASH AND DEFINED ENV{SystemRoot})
    file(TO_CMAKE_PATH "$ENV{SystemRoot}" fzgx_package_sysroot)
    string(TOLOWER "${fzgx_package_sysroot}/" fzgx_package_sysroot)
    string(TOLOWER "${FZGX_BASH}" fzgx_package_bash_lower)
    string(FIND "${fzgx_package_bash_lower}" "${fzgx_package_sysroot}" fzgx_package_at)
    if(fzgx_package_at EQUAL 0)
      set(fzgx_package_windows_bash TRUE)
      set(fzgx_package_uname "(not started: the Windows Subsystem for Linux's bash)")
    endif()
  endif()
  if(FZGX_BASH AND NOT fzgx_package_windows_bash)
    execute_process(COMMAND "${FZGX_BASH}" -c "uname -s" OUTPUT_VARIABLE fzgx_package_uname ERROR_QUIET
                    RESULT_VARIABLE fzgx_package_rc OUTPUT_STRIP_TRAILING_WHITESPACE TIMEOUT 20 INPUT_FILE NUL)
    if(fzgx_package_rc EQUAL 0 AND fzgx_package_uname MATCHES "^(MINGW|MSYS)")
      set(fzgx_package_bash "${FZGX_BASH}")
    endif()
  endif()
  if(Python3_FOUND)
    add_test(NAME package_licenses_table
             COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/package/check_play_folder.py --table-only
                     --source ${PROJECT_SOURCE_DIR})
    list(APPEND fzgx_quick_tests package_licenses_table)
  endif()
  if(Python3_FOUND AND fzgx_package_bash)
    set(fzgx_package_out ${CMAKE_CURRENT_BINARY_DIR}/package)
    foreach(fzgx_package_mode IN ITEMS release update)
      if(fzgx_package_mode STREQUAL "release")
        set(fzgx_package_test package_play_folder)
      else()
        set(fzgx_package_test package_play_folder_update)
      endif()
      add_test(NAME ${fzgx_package_test}
               COMMAND ${CMAKE_COMMAND} -DMODE=${fzgx_package_mode} -DBASH=${fzgx_package_bash}
                       -DPYTHON=${Python3_EXECUTABLE} -DSOURCE=${PROJECT_SOURCE_DIR} -DBUILD=${CMAKE_BINARY_DIR}
                       -DOUT=${fzgx_package_out}/${fzgx_package_mode} -DVERSION=${FZGX_VERSION_TEXT}
                       -DSDL3=$<TARGET_FILE:SDL3::SDL3>
                       -P ${CMAKE_CURRENT_SOURCE_DIR}/package/check_package.cmake)
      set_tests_properties(${fzgx_package_test} PROPERTIES TIMEOUT 600)
    endforeach()
    set_tests_properties(package_play_folder PROPERTIES FIXTURES_SETUP package_release_folder
                                                        RESOURCE_LOCK package_play_folder_save)
    list(APPEND fzgx_quick_tests package_play_folder package_play_folder_update)
    add_test(NAME package_folder_launcher_smoke
             COMMAND ${CMAKE_COMMAND} -DFOLDER=${fzgx_package_out}/release/pkg/ProjectZero
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/package/check_folder_smoke.cmake)
    set_tests_properties(package_folder_launcher_smoke PROPERTIES FIXTURES_REQUIRED package_release_folder
                                                                  RESOURCE_LOCK package_play_folder_save TIMEOUT 180)
    if(TARGET start_detached)
      add_test(NAME package_folder_detached_smoke
               COMMAND ${CMAKE_COMMAND} -DFOLDER=${fzgx_package_out}/release/pkg/ProjectZero
                       -DCOPY=${fzgx_package_out}/detached -DBUILD=${CMAKE_BINARY_DIR}
                       -DHELPER=$<TARGET_FILE:start_detached>
                       -P ${CMAKE_CURRENT_SOURCE_DIR}/package/check_folder_smoke.cmake)
      set_tests_properties(package_folder_detached_smoke PROPERTIES FIXTURES_REQUIRED package_release_folder
                                                                    TIMEOUT 180)
    endif()
  else()
    message(STATUS "Package tests: package_play_folder, package_play_folder_update, package_folder_launcher_smoke and "
                   "package_folder_detached_smoke left out (they need Git Bash and Python 3; bash: '${FZGX_BASH}', "
                   "uname -s: '${fzgx_package_uname}')")
  endif()
endif()
