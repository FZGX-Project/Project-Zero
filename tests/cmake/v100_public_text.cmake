# 1.0.0: the public text's check (tools/test/check_public_text.py). Included by tests/CMakeLists.txt after
# v090_docs.cmake, so its quick tests are appended to fzgx_quick_tests here; both are also ci tests
# (tests/ci_tests.cmake).
#
# - public_text (python -I tools/test/check_public_text.py, a few seconds): every file git tracks (third_party only
#   with our own README files) holds no path of a developer's PC, no home folder, no word for the person who runs the
#   project, no development-notes wording, no numbered decision, no machine's model name and no name of the private
#   comparison tool; generic patterns, with the examples and code identifiers the script lists.
# - public_text_selftest (check_public_text.py --self-test): the checker on a made-up tree written into the build
#   folder: every rule fires on its planted line and nowhere else, and an unused entry of its pending list fails.

if(Python3_FOUND)
  add_test(NAME public_text COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/test/check_public_text.py
                                    --repo ${PROJECT_SOURCE_DIR})
  add_test(NAME public_text_selftest
           COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/test/check_public_text.py
                   --self-test ${CMAKE_CURRENT_BINARY_DIR}/public_text_selftest)
  set_tests_properties(public_text public_text_selftest PROPERTIES TIMEOUT 60)
  set_tests_properties(public_text PROPERTIES PASS_REGULAR_EXPRESSION "public_text: ok")
  set_tests_properties(public_text_selftest PROPERTIES PASS_REGULAR_EXPRESSION "check_public_text self-test: ok")
  list(APPEND fzgx_quick_tests public_text public_text_selftest)
endif()
