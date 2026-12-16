# A play folder's own program started as a player starts it (ctest package_folder_launcher_smoke,
# package_folder_detached_smoke; tests/cmake/v090_package.cmake): no --save, so it writes the folder's own save\, with
# only Windows' folders on PATH (it must find everything it needs in the folder), the launcher in a window that is never
# shown (FZGX_LAUNCHER_TEST=quit:30: no game data needed):
#   cmake -DFOLDER=<play folder> [-DCOPY=<scratch folder> -DBUILD=<build folder>] [-DHELPER=<start_detached>]
#         [-DEXPECT=<regex;...>] -P check_folder_smoke.cmake
# COPY: the folder is copied into COPY/ProjectZero first, without its save\ and data\ (a folder fresh from the zip), and
#   that copy's program runs: the run has a save\ of its own, so it never reads the session log of another test that
#   starts the same folder. COPY is this test's own output: it is made again at every run, so it must lie inside the
#   build folder BUILD (anything else is refused before anything is touched).
# HELPER (tests/app/start_detached.c): the program is started the way Explorer or a shortcut starts it (no standard
#   handles, nothing inherited, no console), on a desktop nobody sees, in a job object that ends it after 90 s. EXPECT
#   then defaults to the command line, the graphics API and "output: stdout none, stderr none" (the session log kept
#   what the program printed although it had nowhere to print).
# Pass: exit 0, and exactly one session log is new in the folder's save\logs after the run (without COPY, the other runs
# of the same folder hold the ctest resource lock package_play_folder_save; the logs of earlier runs are left out),
# with a line matching every regular expression of EXPECT (default: the graphics API line the launcher's Quit writes).
if(DEFINED COPY AND NOT COPY STREQUAL "")  # (first: COPY is emptied below)
  if(NOT DEFINED BUILD OR BUILD STREQUAL "")
    message(FATAL_ERROR "check_folder_smoke.cmake: COPY (${COPY}) must be a folder inside the build folder: -DBUILD=... "
                        "missing")
  endif()
  cmake_path(IS_PREFIX BUILD "${COPY}" NORMALIZE copy_inside)
  cmake_path(COMPARE "${COPY}" EQUAL "${BUILD}" copy_is_build)
  if(NOT copy_inside OR copy_is_build)
    message(FATAL_ERROR "check_folder_smoke.cmake: COPY (${COPY}) must be a folder inside the build folder (${BUILD})")
  endif()
endif()
if(NOT DEFINED FOLDER OR NOT EXISTS "${FOLDER}/ProjectZero.exe")
  message(FATAL_ERROR "check_folder_smoke.cmake: -DFOLDER=<play folder with ProjectZero.exe> missing")
endif()
if(DEFINED COPY AND NOT COPY STREQUAL "")
  file(REMOVE_RECURSE "${COPY}")
  file(MAKE_DIRECTORY "${COPY}/ProjectZero")
  file(GLOB entries LIST_DIRECTORIES true "${FOLDER}/*")
  foreach(entry IN LISTS entries)
    get_filename_component(name "${entry}" NAME)
    if(NOT name STREQUAL "save" AND NOT name STREQUAL "data")
      file(COPY "${entry}" DESTINATION "${COPY}/ProjectZero")
    endif()
  endforeach()
  set(FOLDER "${COPY}/ProjectZero")
endif()
set(runner "")
if(DEFINED HELPER AND NOT HELPER STREQUAL "")
  set(runner "${HELPER}" --desktop --timeout 90)
  if(NOT DEFINED EXPECT)
    set(EXPECT " \\| command line: " "graphics API: (Vulkan|OpenGL) " " \\| output: stdout none, stderr none")
  endif()
endif()
if(NOT DEFINED EXPECT)
  set(EXPECT "graphics API: (Vulkan|OpenGL) ")
endif()
file(GLOB before "${FOLDER}/save/logs/ProjectZero-*.log")
set(saved_path "$ENV{PATH}")
set(ENV{PATH} "C:\\Windows\\System32;C:\\Windows")
set(ENV{FZGX_LAUNCHER_TEST} "quit:30")
execute_process(COMMAND ${runner} "${FOLDER}/ProjectZero.exe" --null-audio
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 120)
set(ENV{PATH} "${saved_path}")
unset(ENV{FZGX_LAUNCHER_TEST})
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "folder smoke: ${FOLDER}/ProjectZero.exe ended with ${rc} (0 expected):\n${out}\n${err}")
endif()
file(GLOB after "${FOLDER}/save/logs/ProjectZero-*.log")
if(before)
  list(REMOVE_ITEM after ${before})
endif()
list(LENGTH after n)
if(NOT n EQUAL 1)
  message(FATAL_ERROR
          "folder smoke: ${n} new session logs in ${FOLDER}/save/logs (1 expected): ${after}\n${out}\n${err}")
endif()
file(READ "${after}" log)
foreach(re IN LISTS EXPECT)
  if(NOT log MATCHES "${re}")
    message(FATAL_ERROR "folder smoke: the session log ${after} has no line matching \"${re}\":\n${log}")
  endif()
endforeach()
message("folder smoke passed (${after})")
