# 0.11.0: P-1000 (docs/PROBLEMS.md): a GameCube / Dolphin save whose two checksum bytes are equal, copied by hand into
# a card folder, must be recognised as a console save (the card layer asks the save import's rule), and a ghost read
# from the card is raced with 3 to 1000 frames whatever its record says (1000: the game's ghost stream). Included by
# tests/CMakeLists.txt after v0100_import.cmake (its test is full only, none quick); the labels are given by the
# deferred call at the end of tests/CMakeLists.txt.
#
# save_import (quick, tests/cmake/v0100_import.cmake) has the card's check of such files: test_card_palindromes in
#   tests/app/test_save_import.cpp (made-up console game data, ghost and garage with equal checksum bytes are console
#   saves, the port's own files, emblems, replays and contents that cannot tell are intact; every ghost count the game
#   writes is read as the port's; a mount sets the console files aside as <name>.bad).
# scenario_ghost_from_card (about 45 s alone, full, needs FZGX_DATA): tests/app/check_ghost_from_card.cmake: a ghost
#   the game saved (tests/scenarios/title_to_race.txt), then (save_import_tool) the same ghost in the console's format
#   with two equal checksum bytes is set aside by the card's check at the next start, and ghosts whose record says
#   22530, 0, 1 or 2 frames are loaded in a time attack (tests/app/ghost_from_card_race.txt) and raced with 1000 or 3
#   frames.
if(TARGET fzgx AND TARGET save_import_tool)
  add_test(NAME scenario_ghost_from_card
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DTOOL=$<TARGET_FILE:save_import_tool>
                   -DSRC=${PROJECT_SOURCE_DIR} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_ghost_from_card
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/app/check_ghost_from_card.cmake)
  set_tests_properties(scenario_ghost_from_card PROPERTIES SKIP_REGULAR_EXPRESSION "ghost from card skipped"
                                                           TIMEOUT 900)
  fzgx_scenario_scripts_used(scenario_ghost_from_card title_to_race.txt)
endif()
