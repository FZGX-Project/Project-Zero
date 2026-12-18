# The version text of a release candidate (FZGX_VERSION_SUFFIX, src/app/CMakeLists.txt) and the program's own version
# text (included by tests/CMakeLists.txt; all three seconds, ci and quick):
# - app_version_suffix (tests/app/check_version_suffix.cmake): the suffix's rule (-rc<N> or nothing; a bad suffix stops
#   the configure step) and version.cmake's text with a suffix, without one and pinned, without building a program;
# - app_version_text (tools/package/check_version_text.py): the program names the version text of this build
#   (FZGX_VERSION_TEXT) in its data and in its version information, and no release candidate's version besides it;
#   so a release built after a candidate cannot keep the candidate's version information (--any-commit: a build of a
#   tree with changes passes too; the release check runs it without; on Linux --no-resource: the program has no
#   version information);
# - app_version_text_selftest (check_version_text.py --self-test): its rules on made-up bytes.
add_test(NAME app_version_suffix
         COMMAND ${CMAKE_COMMAND} -DSRC=${PROJECT_SOURCE_DIR} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/app_version_suffix
                 -P ${CMAKE_CURRENT_SOURCE_DIR}/app/check_version_suffix.cmake)
set_tests_properties(app_version_suffix PROPERTIES TIMEOUT 60 PASS_REGULAR_EXPRESSION "check_version_suffix: ok")
list(APPEND fzgx_quick_tests app_version_suffix)
if(Python3_FOUND)
  add_test(NAME app_version_text_selftest
           COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/package/check_version_text.py --self-test)
  set_tests_properties(app_version_text_selftest PROPERTIES TIMEOUT 60
                       PASS_REGULAR_EXPRESSION "check_version_text self-test: ok")
  list(APPEND fzgx_quick_tests app_version_text_selftest)
  if(TARGET fzgx)
    set(fzgx_version_text_options --any-commit)
    if(NOT WIN32)
      list(APPEND fzgx_version_text_options --no-resource)  # (version information is Windows' own)
    endif()
    add_test(NAME app_version_text
             COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/package/check_version_text.py
                     ${fzgx_version_text_options} $<TARGET_FILE:fzgx> ${FZGX_VERSION_TEXT})
    set_tests_properties(app_version_text PROPERTIES TIMEOUT 60)
    list(APPEND fzgx_quick_tests app_version_text)
  endif()
endif()
