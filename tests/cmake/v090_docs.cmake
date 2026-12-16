# 0.9.0: the documentation's check (tools/test/check_docs.py): the settings, development switches, command-line options
# and the decompilation progress table named in the docs, no outdated wording, every relative link resolves. Included by
# tests/CMakeLists.txt after v090_focus.cmake, so its quick tests are appended to fzgx_quick_tests here; the labels
# (full, quick) are given by the deferred call at the end of tests/CMakeLists.txt.
#
# - docs_check (python -I tools/test/check_docs.py, under a second): the settings.ini keys of src/app/settings.cpp in
#   README.md's and docs/SETTINGS.md's tables, every FZGX_* name the program reads in docs/SETTINGS.md "Development
#   switches (environment variables)", every option parse() accepts listed by --help, docs/progress.csv complete and
#   backed by the @orig markers, no retired wording, every relative link and anchor of the Markdown files.
# - docs_check_selftest (check_docs.py --self-test): the checker on a made-up tree written into the build folder: each
#   rule fires exactly where it must (a phrase split over two lines too) and nowhere else.

if(Python3_FOUND)
  add_test(NAME docs_check COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/test/check_docs.py
                                   --repo ${PROJECT_SOURCE_DIR})
  add_test(NAME docs_check_selftest
           COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/test/check_docs.py
                   --self-test ${CMAKE_CURRENT_BINARY_DIR}/docs_check_selftest)
  set_tests_properties(docs_check docs_check_selftest PROPERTIES TIMEOUT 60)
  list(APPEND fzgx_quick_tests docs_check docs_check_selftest)
endif()
