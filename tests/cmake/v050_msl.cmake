# 0.5.0, the C library's tests: main.dol's own rand and qsort (src/game/dol/msl_stdlib.c; docs/CODING.md, docs/DECOMP.md)
# for the voice detune and every sort of the game. Included by tests/CMakeLists.txt after the test tiers' list and the
# 0.4.0 files, so its quick tests are appended to fzgx_quick_tests here; the labels (full, quick) are given by the
# deferred call at the end of tests/CMakeLists.txt, also to tests registered in the subdirectories (tests/game: its
# targets can be used here with if(TARGET ...)).
#
# The tests this file adds (quick tier, each under a second):
# - game_msl_stdlib (tests/game/test_msl_stdlib.c, linked as game_msl_math is): msl_rand's sequence from the console's
#   seed 1 (the first ten values, the value and state after 1,000,000 calls), msl_qsort's order for equal keys, the
#   sprite queue's z values, 2000 seeded cases against a recorded hash (made with an independent transliteration of
#   main.dol 0x8008279C, a development tool that is not published), a comparator that answers 1 both ways and one
#   case's compare calls.
# - game_libc_guard (python -I tools/check_game_libc.py): no use of the host's qsort, rand or srand in src/game outside
#   dol/msl_stdlib.c (comments and strings left out), and the host C library calls whose results could differ between
#   C libraries (float parsing, bsearch) only where the script lists them with a reason.
# - game_libc_guard_selftest (check_game_libc.py --self-test): the guard on a made-up tree written into the
#   build folder: it finds the C libraries' variants (qsort_s, qsort_r, rand_s, rand_r) and uses in an .inc file, and
#   nothing in comments, strings or longer names (rand_seed, msl_rand, p->qsort_s).

if(TARGET fzgx_game)
  add_executable(test_msl_stdlib ${PROJECT_SOURCE_DIR}/tests/game/test_msl_stdlib.c)
  target_link_libraries(test_msl_stdlib PRIVATE fzgx_game)
  add_test(NAME game_msl_stdlib COMMAND test_msl_stdlib)
  list(APPEND fzgx_quick_tests game_msl_stdlib)
endif()

if(Python3_FOUND)
  add_test(NAME game_libc_guard COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/check_game_libc.py)
  add_test(NAME game_libc_guard_selftest
           COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/check_game_libc.py
                   --self-test ${CMAKE_CURRENT_BINARY_DIR}/game_libc_selftest)
  list(APPEND fzgx_quick_tests game_libc_guard game_libc_guard_selftest)
endif()
