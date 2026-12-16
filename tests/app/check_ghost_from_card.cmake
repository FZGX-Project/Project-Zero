# ctest scenario_ghost_from_card (tests/cmake/v0110_p1000.cmake): ghosts on memory card A that the game never wrote
# (docs/PROBLEMS.md P-1000):
#   cmake -DEXE=<ProjectZero.exe> -DTOOL=<save_import_tool> -DSRC=<repository> -DOUT=<fresh folder>
#         -P check_ghost_from_card.cmake
# - run A (save folder A, empty): tests/scenarios/title_to_race.txt, a time attack race whose ghost the game saves to
#   memory card A (the port's ghost file);
# - run B (save folder B = A's, the ghost replaced by the same ghost in the console's format whose two checksum bytes
#   are equal: save_import_tool export --equal-checksum, a checksum that reads the same in both byte orders): the game
#   starts without input until its memory card check; the card layer must take the file for a save of a GameCube or
#   Dolphin (the import's rule, its frame count read both ways) and set it aside as `<name>.bad` with its log line;
# - runs C, D0, D1, D2 (each a fresh save folder whose card A holds only A's ghost with its frame count set by
#   save_import_tool set-frames to 22530 - the count of a console ghost of 600 frames read in the port's byte order -,
#   0, 1, 2; the tool keeps the two checksum bytes different, so the card's check takes the file for the port's):
#   tests/app/ghost_from_card_race.txt loads that ghost in a time attack and races it for 300 frames. The game prints
#   the loaded ghost's frame count ("frame1: N"): it must be 1000 for C (the ghost's stream holds 1000 frames) and 3
#   for D0-D2 (the fewest the replay tables are made of), and every run must reach the script's end.
# Without the card's rule run B keeps the file (no line, no .bad); without the bound in ghost.c
# (ghost_list_take_selection) run C ends in an access violation and D0-D2 crash, run until the time limit or print
# "frame1: 2". Needs FZGX_DATA=<extracted data folder> (skipped without). About 45 s alone.
if(NOT DEFINED ENV{FZGX_DATA} OR "$ENV{FZGX_DATA}" STREQUAL "")
  message("ghost from card skipped: FZGX_DATA not set")
  return()
endif()
set(data "$ENV{FZGX_DATA}")
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")

function(run_tool out_var)
  execute_process(COMMAND "${TOOL}" ${ARGN} RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 60)
  message("save_import_tool ${ARGN}:\n${out}${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "save_import_tool ${ARGN} failed (${rc})")
  endif()
  set(${out_var} "${out}" PARENT_SCOPE)
endfunction()
# runs the game; its output is kept in OUT/<run>.txt
function(run_game run out_var)
  execute_process(COMMAND "${EXE}" --data "${data}" --headless --virtual-time ${ARGN}
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE out TIMEOUT 180)
  file(WRITE "${OUT}/${run}.txt" "${out}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "run ${run} failed (exit ${rc}; its output: ${OUT}/${run}.txt)")
  endif()
  set(${out_var} "${out}" PARENT_SCOPE)
endfunction()
# the two checksum bytes of a .gci file (after its 64-byte directory entry) in hex, and whether they are equal
function(checksum_bytes file out_var equal_var)
  file(READ "${file}" hex OFFSET 64 LIMIT 2 HEX)
  string(SUBSTRING "${hex}" 0 2 first)
  string(SUBSTRING "${hex}" 2 2 second)
  set(${out_var} "${hex}" PARENT_SCOPE)
  if(first STREQUAL second)
    set(${equal_var} TRUE PARENT_SCOPE)
  else()
    set(${equal_var} FALSE PARENT_SCOPE)
  endif()
endfunction()

# ---- run A: a ghost saved by the game
run_game(A out --save "${OUT}/A" --frames 14000 --input "${SRC}/tests/scenarios/title_to_race.txt")
if(NOT out MATCHES "card: create slot A fzg" OR NOT out MATCHES "script: end")
  message(FATAL_ERROR "run A: the ghost was not saved or the script did not reach its end (${OUT}/A.txt)")
endif()
file(GLOB ghosts "${OUT}/A/card_a/*-fzg*.gci")
list(LENGTH ghosts ghost_count)
if(NOT ghost_count EQUAL 1)
  message(FATAL_ERROR "run A: not one ghost file on card A: ${ghosts}")
endif()
get_filename_component(ghost_file "${ghosts}" NAME)

# ---- run B: the ghost in the console's format with two equal checksum bytes, in place of the port's file
file(COPY "${OUT}/A/" DESTINATION "${OUT}/B")
run_tool(out export "${OUT}/A/card_a/${ghost_file}" "${OUT}/console.gci" --equal-checksum)
checksum_bytes("${OUT}/console.gci" sum equal)
if(NOT equal)
  message(FATAL_ERROR "the console ghost's checksum bytes are not equal: ${sum}")
endif()
file(COPY_FILE "${OUT}/console.gci" "${OUT}/B/card_a/${ghost_file}")
run_game(B out --save "${OUT}/B" --frames 1200)
if(NOT out MATCHES "\\(it is a save of a GameCube or Dolphin")
  message(FATAL_ERROR "run B: the console ghost with equal checksum bytes was not taken for a GameCube / Dolphin "
                      "save (${OUT}/B.txt)")
endif()
if(NOT EXISTS "${OUT}/B/card_a/${ghost_file}.bad")
  message(FATAL_ERROR "run B: the console ghost was not set aside as ${ghost_file}.bad")
endif()
file(READ "${OUT}/console.gci" console_hex HEX)
file(READ "${OUT}/B/card_a/${ghost_file}.bad" bad_hex HEX)
if(NOT console_hex STREQUAL bad_hex)
  message(FATAL_ERROR "run B: ${ghost_file}.bad is not the console ghost")
endif()
message("run B: the console ghost was set aside as ${ghost_file}.bad")

# ---- runs C, D0, D1, D2: a ghost whose record says 22530, 0, 1 or 2 frames, loaded and raced
foreach(run_frames IN ITEMS C:22530:1000 D0:0:3 D1:1:3 D2:2:3)
  string(REPLACE ":" ";" run_frames "${run_frames}")
  list(GET run_frames 0 run)
  list(GET run_frames 1 frames)
  list(GET run_frames 2 expected)
  run_tool(out set-frames "${OUT}/A/card_a/${ghost_file}" ${frames} "${OUT}/${run}/card_a/${ghost_file}")
  checksum_bytes("${OUT}/${run}/card_a/${ghost_file}" sum equal)
  if(equal)
    message(FATAL_ERROR "run ${run}: the crafted ghost's checksum bytes are equal: ${sum}")
  endif()
  run_game(${run} out --save "${OUT}/${run}" --frames 9000 --input "${SRC}/tests/app/ghost_from_card_race.txt")
  if(NOT out MATCHES "\nframe1: ([0-9]+)")
    message(FATAL_ERROR "run ${run}: the card's ghost was not loaded for the race (${OUT}/${run}.txt)")
  endif()
  if(NOT CMAKE_MATCH_1 STREQUAL expected)
    message(FATAL_ERROR "run ${run}: the ghost of ${frames} frames was loaded with ${CMAKE_MATCH_1} frames, not "
                        "${expected} (${OUT}/${run}.txt)")
  endif()
  if(NOT out MATCHES "script: end")
    message(FATAL_ERROR "run ${run}: the script did not reach its end (${OUT}/${run}.txt)")
  endif()
  file(GLOB bad "${OUT}/${run}/card_a/*.bad")
  if(bad)
    message(FATAL_ERROR "run ${run}: the crafted ghost was set aside: ${bad}")
  endif()
  message("run ${run}: the ghost of ${frames} frames was raced with ${expected}")
endforeach()
message("scenario_ghost_from_card: ok")
