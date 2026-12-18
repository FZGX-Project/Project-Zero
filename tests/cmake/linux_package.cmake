# Linux: the play folder (tools/package/make_play_folder_linux.sh; the Windows folder's tests are v090_package.cmake).
# Included by tests/CMakeLists.txt after v100_texts.cmake, so its quick test is appended to fzgx_quick_tests here.
#   package_linux_play_folder (quick, a few seconds): a new folder holds exactly its files and licences, its program
#     has no debug information but its symbol table and finds SDL 3 in lib/ ($ORIGIN/lib), its menu entry script
#     adds and removes the entry, a copy of the folder elsewhere starts, an update keeps a player's data, saves
#     and older symbols, and a release's .tar.gz holds the folder under ProjectZero/ with its programs executable
#     (tests/package/check_play_folder_linux.cmake).
# It needs bash and readelf (binutils); without them the test is left out and the configure step says so.
if(LINUX AND TARGET fzgx)
  find_program(FZGX_LINUX_BASH bash)
  find_program(FZGX_LINUX_READELF NAMES readelf llvm-readelf)
  if(FZGX_LINUX_BASH AND FZGX_LINUX_READELF)
    add_test(NAME package_linux_play_folder
             COMMAND ${CMAKE_COMMAND} -DBASH=${FZGX_LINUX_BASH} -DSOURCE=${PROJECT_SOURCE_DIR}
                     -DBUILD=${PROJECT_BINARY_DIR} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/package_linux_play_folder
                     -DREADELF=${FZGX_LINUX_READELF}
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/package/check_play_folder_linux.cmake)
    set_tests_properties(package_linux_play_folder PROPERTIES TIMEOUT 300)
    list(APPEND fzgx_quick_tests package_linux_play_folder)
  else()
    message(STATUS "package_linux_play_folder left out: bash or readelf not found")
  endif()
endif()
