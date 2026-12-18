# 0.12.0: clean code (docs/CODING.md "Clean code"): the checks of the clean-code rules and of the proof that cleaning
# leaves the program the same. Included by tests/CMakeLists.txt after v0110_fixes.cmake, so its quick tests are appended
# to fzgx_quick_tests here; the labels (full, quick) are given by the deferred call at the end of tests/CMakeLists.txt.
#
# - clean_check (python -I tools/decomp/clean_check.py, a few seconds): the files of tools/decomp/clean_files.txt pass
#   every clean-code rule a tool can see, and no file of src/game uses __LINE__ or __FILE__ outside GAME_ASSERT_LINE.
# - clean_check_selftest (clean_check.py --self-test): the checker on a made-up tree written into the build folder:
#   each rule fires exactly where it must.
# - same_code_selftest (tools/test/same_code.py selftest): tiny programs built with the project's compiler: a renamed
#   function, global and static and an added comment give the same code (with the renames listed), a changed constant
#   and a shifted __LINE__ do not, a table moved into another file is the same only when compared by symbol. Windows
#   only: same_code.py reads COFF objects and a PE program (the Windows build's formats).
# - header_lines (tools/decomp/header_lines.py check, phase 8): every src/game file has its "Subsystem document" line
#   right after its header comment, naming the document whose file map (docs/game/README.md) lists the file, and
#   every relative link of docs/game resolves; header_lines_selftest: the checker on a made-up tree in the build folder.
# - line_lengths (tools/decomp/line_lengths.py check, phase 8): no comment line of src/game is longer than 120
#   columns (the port notes kept byte for byte and the code lines are counted, docs/CODING.md); line_lengths_selftest:
#   the checker and its re-wrap on made-up lines.

if(Python3_FOUND)
  add_test(NAME clean_check COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/decomp/clean_check.py
                                    --repo ${PROJECT_SOURCE_DIR})
  add_test(NAME clean_check_selftest
           COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/decomp/clean_check.py
                   --self-test ${CMAKE_CURRENT_BINARY_DIR}/clean_check_selftest)
  if(WIN32)
    add_test(NAME same_code_selftest
             COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/test/same_code.py
                     selftest ${CMAKE_CURRENT_BINARY_DIR}/same_code_selftest)
    set_tests_properties(same_code_selftest PROPERTIES ENVIRONMENT "FZGX_CLANG=${CMAKE_C_COMPILER}" TIMEOUT 120)
  endif()
  add_test(NAME header_lines COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/decomp/header_lines.py
                                     check ${PROJECT_SOURCE_DIR})
  add_test(NAME header_lines_selftest
           COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/decomp/header_lines.py
                   selftest ${CMAKE_CURRENT_BINARY_DIR}/header_lines_selftest)
  add_test(NAME line_lengths COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/decomp/line_lengths.py
                                     check ${PROJECT_SOURCE_DIR})
  add_test(NAME line_lengths_selftest
           COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/decomp/line_lengths.py selftest)
  set_tests_properties(clean_check clean_check_selftest header_lines header_lines_selftest line_lengths
                       line_lengths_selftest PROPERTIES TIMEOUT 120)
  list(APPEND fzgx_quick_tests clean_check clean_check_selftest)
  if(WIN32)
    list(APPEND fzgx_quick_tests same_code_selftest)
  endif()
  list(APPEND fzgx_quick_tests header_lines header_lines_selftest line_lengths line_lengths_selftest)
endif()
