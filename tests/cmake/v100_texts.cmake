# 1.0.0: the long texts read from the player's data folder (docs/ARCHITECTURE.md "Data"): the pilots' biographies, the
# story chapters' texts and the interview's lines are no part of the program; the application reads one window of each
# module's .data from fze.profile.rel, fze.story.rel and fze.interview.rel at start (src/app/disc_texts.h,
# tools/extract/rel.h, tools/extract/text_windows.h). Included by tests/CMakeLists.txt after v0120_clean.cmake, so its
# quick tests are appended to fzgx_quick_tests here; the labels are given by the deferred call at the end of
# tests/CMakeLists.txt.
#
# - app_disc_texts (tests/app/test_disc_texts.cpp made-up, under 1 s, no disc bytes): made-up REL files (the section
#   table, windows inside a section, refused across its end, past the end of the file, in .bss, with a damaged header);
#   a window with other bytes and a missing file refused; a made-up data folder without the right files is not ready;
#   loading from it fails and the game's buffers stay zero.
# - app_disc_texts_data (the same program, data; needs FZGX_DATA, else exit code 77 = skipped): the data folder's
#   windows have their SHA-1 and are copied exactly; a copy with one changed byte or one missing file is not ready.
# Both write into the build folder only (tests/disc_texts).

if(TARGET fzgx_game AND TARGET fzgx_extract)
  add_executable(test_disc_texts ${CMAKE_CURRENT_SOURCE_DIR}/app/test_disc_texts.cpp
                                 ${PROJECT_SOURCE_DIR}/src/app/disc_texts.cpp
                                 ${PROJECT_SOURCE_DIR}/src/app/disc_texts_game.c)
  target_include_directories(test_disc_texts PRIVATE ${PROJECT_SOURCE_DIR}/src/app)
  target_link_libraries(test_disc_texts PRIVATE fzgx_game fzgx_extract fzgx_port)
  add_test(NAME app_disc_texts COMMAND test_disc_texts made-up ${CMAKE_CURRENT_BINARY_DIR}/disc_texts)
  add_test(NAME app_disc_texts_data COMMAND test_disc_texts data ${CMAKE_CURRENT_BINARY_DIR}/disc_texts)
  set_tests_properties(app_disc_texts_data PROPERTIES SKIP_RETURN_CODE 77)
  list(APPEND fzgx_quick_tests app_disc_texts app_disc_texts_data)
endif()
