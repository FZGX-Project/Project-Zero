# The self-test of compare_runs.cmake's two-build mode (ctest compare_runs_selftest, tests/cmake/v070_scenarios.cmake):
# two made-up build folders under WORK (a ctest list of their own, CTestTestfile.cmake, and OUT folders with a few
# small files; no game material), compared as the check step compares a build with its twin:
# - the tests labelled long: t_same passes (identical; its out.txt and session log differ, which are not compared),
#   t_noout has no OUT folder (not compared), t_diff fails (its audio differs), t_missing fails (it did not run in the
#   second build), t_short is not long (not selected); the comparison fails naming t_diff and t_missing only; build a's
#   ctest log (Testing/Temporary/LastTest.log) is the same after the comparison (0.8.0);
# - TESTS=^t_same$: passes; the one-pair mode (A / B) on t_same's folders passes, on t_diff's fails.
#   cmake -DCOMPARE=<compare_runs.cmake> -DCTEST=<ctest> -DWORK=<scratch folder> -P compare_runs_selftest.cmake
file(REMOVE_RECURSE "${WORK}")  # (its own scratch folder of the last run)
foreach(build IN ITEMS a b)
  set(list "")
  foreach(entry IN ITEMS t_same:long t_diff:long t_missing:long t_noout:long t_short:full)
    string(REPLACE ":" ";" parts "${entry}")
    list(GET parts 0 test)
    list(GET parts 1 label)
    if(test STREQUAL "t_noout")
      string(APPEND list "add_test(${test} \"${CMAKE_COMMAND}\" \"-E\" \"true\")\n")
    else()
      string(APPEND list "add_test(${test} \"${CMAKE_COMMAND}\" \"-DOUT=${WORK}/${build}/tests/${test}\" "
                         "\"-P\" \"run.cmake\")\n")
    endif()
    string(APPEND list "set_tests_properties(${test} PROPERTIES LABELS \"${label}\")\n")
    if(test STREQUAL "t_noout" OR (test STREQUAL "t_missing" AND build STREQUAL "b"))
      continue()
    endif()
    set(out "${WORK}/${build}/tests/${test}")
    file(WRITE "${out}/save/card_a/8P-GFZE-f_zero.dat.gci" "card of ${test}")
    file(WRITE "${out}/save/logs/ProjectZero-${build}.log" "a session log with the wall-clock time of build ${build}")
    file(WRITE "${out}/out.txt" "the output of build ${build}")
    set(audio "audio of ${test}")
    if(test STREQUAL "t_diff" AND build STREQUAL "b")
      set(audio "other audio")
    endif()
    file(WRITE "${out}/audio.wav" "${audio}")
  endforeach()
  file(WRITE "${WORK}/${build}/CTestTestfile.cmake" "${list}")
endforeach()

function(selftest_compare what expect_ok expect_re)
  execute_process(COMMAND "${CMAKE_COMMAND}" -E env FZGX_DATA=selftest "${CMAKE_COMMAND}" ${ARGN} -P "${COMPARE}"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  set(text "${out}${err}")
  if(expect_ok AND NOT rc EQUAL 0)
    message(FATAL_ERROR "compare_runs self-test, ${what}: failed (exit ${rc}), expected to pass:\n${text}")
  elseif(NOT expect_ok AND rc EQUAL 0)
    message(FATAL_ERROR "compare_runs self-test, ${what}: passed, expected to fail:\n${text}")
  endif()
  if(NOT text MATCHES "${expect_re}")
    message(FATAL_ERROR "compare_runs self-test, ${what}: the output does not match \"${expect_re}\":\n${text}")
  endif()
  message("compare_runs self-test, ${what}: ok")
  set(selftest_text "${text}" PARENT_SCOPE)
endfunction()

set(two -DBUILD_A=${WORK}/a -DBUILD_B=${WORK}/b -DCTEST=${CTEST})
# build a's ctest log of its own run (0.8.0): the comparison's test listing must leave it as it was
set(selftest_last_log "${WORK}/a/Testing/Temporary/LastTest.log")
set(selftest_last_text "the test log of build a's run: known problem P-000 still there\n")
file(WRITE "${selftest_last_log}" "${selftest_last_text}")
string(CONCAT long_re "t_same: identical \\(2 files\\).*t_diff: the runs differ in: audio.wav.*t_missing: not run in "
       "both builds.*t_noout: not compared: no OUT folder.*two builds: 1 tests identical, 2 not: t_diff t_missing")
selftest_compare("the long tests" FALSE "${long_re}" ${two})
if(selftest_text MATCHES "t_short")
  message(FATAL_ERROR "compare_runs self-test: t_short (not long) was compared")
endif()
file(READ "${selftest_last_log}" selftest_last_after)
if(NOT selftest_last_after STREQUAL selftest_last_text)
  message(FATAL_ERROR "compare_runs self-test: build a's LastTest.log was changed by the comparison:\n"
                      "${selftest_last_after}")
endif()
message("compare_runs self-test, build a's LastTest.log kept: ok")
selftest_compare("TESTS=^t_same$" TRUE "two builds: 1 tests identical" ${two} "-DTESTS=^t_same$")
selftest_compare("one pair, identical" TRUE "runs identical \\(2 files\\)"
                 -DA=${WORK}/a/tests/t_same -DB=${WORK}/b/tests/t_same)
selftest_compare("one pair, different" FALSE "the runs differ in: audio.wav"
                 -DA=${WORK}/a/tests/t_diff -DB=${WORK}/b/tests/t_diff)
message("compare_runs self-test: ok")
