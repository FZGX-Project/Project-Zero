# ctest scenario_import_game_data (tests/cmake/v0100_import.cmake): a game data in the console's format, imported onto a
# new card (experimental save import), is the game's own game data again when the game loads it:
#   cmake -DEXE=<ProjectZero.exe> -DTOOL=<save_import_tool> -DPYTHON=<python> -DSRC=<repository> -DOUT=<fresh folder>
#         -P check_import_game_data.cmake
# - run A (save folder A, empty): tests/app/import_game_data_create.txt makes a new game data with more progress than a
#   new game and has the game save it; its "!unlocks=a" line is that progress;
# - the test tool writes that save in the console's format (save_import_tool export: the test's own console writer,
#   another serial number) and imports it onto a new card (save folder B: a card made for the import, its own serial
#   number, the game data converted, its serial number rewritten and encrypted again);
# - runs B (folder B) and C (folder A), alike: no controller input, the title's attract demo (tests/parity/attract.txt
#   with the progress object, 120 race frames, --state-log), the progress printed at the demo's race (!unlocks).
# Pass: B reaches the attract demo (a game data the game calls corrupted, or none, stays at the memory card's
# question and never reaches it), B's progress is C's in every logged frame (tools/test/state_log.py compare --only
# progress), B's and C's "!unlocks" lines are run A's, which is not a new game's; no damaged / corrupted / moved-aside
# line and no .bad file. This proves the serial number, the new card and the encryption in a real start of the game;
# the fields themselves are checked against the console's layout by save_import and save_import_layout.
# Needs FZGX_DATA=<extracted data folder> (skipped without). About 30 s.
if(NOT DEFINED ENV{FZGX_DATA} OR "$ENV{FZGX_DATA}" STREQUAL "")
  message("import skipped: FZGX_DATA not set")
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
# the lines of a run that a save the game cannot read leaves (card layer and the game's own notices)
function(no_damage_lines run out)
  string(TOLOWER "${out}" lower)
  foreach(word "damaged" "corrupt" "moved aside" ".bad")
    string(FIND "${lower}" "${word}" at)
    if(NOT at EQUAL -1)
      message(FATAL_ERROR "run ${run}: the output has \"${word}\": the game data was not taken as intact")
    endif()
  endforeach()
endfunction()

# ---- run A: a new game data with progress, saved by the game
execute_process(COMMAND "${EXE}" --data "${data}" --save "${OUT}/A" --headless --virtual-time --frames 9000
                        --input "${SRC}/tests/app/import_game_data_create.txt"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE out)
if(NOT rc EQUAL 0 OR NOT out MATCHES "script: end")
  message(FATAL_ERROR "run A failed (exit ${rc}) or did not reach its end:\n${out}")
endif()
if(NOT out MATCHES "\nunlocks fresh: ([^\n]*)")
  message(FATAL_ERROR "run A: no progress of the new game data:\n${out}")
endif()
set(fresh "${CMAKE_MATCH_1}")
if(NOT out MATCHES "\nunlocks a: ([^\n]*)")
  message(FATAL_ERROR "run A: no progress after the save:\n${out}")
endif()
set(progress "${CMAKE_MATCH_1}")
message("run A: the progress saved: ${progress}")
if(progress STREQUAL fresh)
  message(FATAL_ERROR "run A: the progress is a new game's")
endif()
string(REGEX MATCHALL "card: write slot A f_zero\\.000" writes "${out}")
list(LENGTH writes write_count)
if(write_count LESS 2)  # (the new game data, then its save after the purchase)
  message(FATAL_ERROR "run A: the game did not save the game data after the purchase:\n${out}")
endif()
set(native "${OUT}/A/card_a/8P-GFZE-f_zero.dat.gci")
run_tool(out check "${native}" --data "${data}")
if(NOT out MATCHES ": intact \\(" OR NOT out MATCHES "unlocks: ([^\n]*)" OR NOT CMAKE_MATCH_1 STREQUAL progress)
  message(FATAL_ERROR "run A: the card's game data is not the progress the game printed")
endif()

# ---- the console's format, imported onto a new card in save folder B
run_tool(out export "${native}" "${OUT}/console.gci" --serial 0123456789ABCDEF)
run_tool(out check "${OUT}/console.gci" --data "${data}")
if(NOT out MATCHES "console.gci: console \\(" OR NOT out MATCHES "unlocks: ([^\n]*)"
   OR NOT CMAKE_MATCH_1 STREQUAL progress)
  message(FATAL_ERROR "the exported file is not a console game data with the progress of run A")
endif()
run_tool(out import "${OUT}/B" "${OUT}/console.gci" --data "${data}")
if(NOT out MATCHES "import: [^\n]*console.gci: imported as 8P-GFZE-f_zero.dat.gci \\(added\\)")
  message(FATAL_ERROR "the import did not add the game data")
endif()
file(READ "${OUT}/B/card_a/card.ini" card_b)
if(NOT card_b MATCHES "serial = ([0-9A-Fa-f]+)" OR CMAKE_MATCH_1 STREQUAL "0123456789ABCDEF")
  message(FATAL_ERROR "the new card has no serial number of its own:\n${card_b}")
endif()

# ---- runs B and C: the title's attract demo with the progress logged
file(READ "${SRC}/tests/parity/attract.txt" attract)
string(REGEX REPLACE "\n([0-9]+ !end)" "\n0 !object progress\n\\1" attract "${attract}")
file(WRITE "${OUT}/attract_progress.txt" "${attract}")
execute_process(COMMAND "${PYTHON}" -I "${SRC}/tools/test/state_log.py" input "${OUT}/attract_progress.txt"
                        -o "${OUT}/race.rin" --end 120
                RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "state_log.py input failed")
endif()
file(STRINGS "${OUT}/race.rin" object_lines REGEX "^#object progress$")
if(NOT object_lines)
  message(FATAL_ERROR "the race input does not log the progress")
endif()
file(WRITE "${OUT}/unlocks.txt" "# the progress at the attract demo's race\n0 !wait-race\n30 !unlocks=attract\n")
foreach(run B C)
  set(folder B)
  if(run STREQUAL "C")
    set(folder A)
  endif()
  execute_process(COMMAND "${EXE}" --data "${data}" --save "${OUT}/${folder}" --headless --virtual-time --frames 6000
                          --input "${OUT}/unlocks.txt" --race-input "${OUT}/race.rin" --state-log "${OUT}/${run}.fzst"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE out)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "run ${run} failed (exit ${rc}):\n${out}")
  endif()
  if(out MATCHES "\\[parity\\] unknown (pin|set|poke|object)")
    message(FATAL_ERROR "run ${run}: the race input names a value the native side does not know:\n${out}")
  endif()
  if(NOT out MATCHES "\\[parity\\] end at race frame 120")
    message(FATAL_ERROR "run ${run} did not reach the attract demo (a game data the game does not load stays at the "
                        "memory card's question):\n${out}")
  endif()
  if(NOT out MATCHES "\nunlocks attract: ([^\n]*)" OR NOT CMAKE_MATCH_1 STREQUAL progress)
    message(FATAL_ERROR "run ${run}: the progress at the attract demo is not run A's:\n${out}")
  endif()
  no_damage_lines(${run} "${out}")
  file(GLOB bad "${OUT}/${folder}/card_a/*.bad")
  if(bad)
    message(FATAL_ERROR "run ${run}: a file was set aside: ${bad}")
  endif()
endforeach()
execute_process(COMMAND "${PYTHON}" -I "${SRC}/tools/test/state_log.py" compare "${OUT}/C.fzst" "${OUT}/B.fzst" --only
                        progress --max 5
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE out)
message("${out}")
if(NOT rc EQUAL 0 OR NOT out MATCHES "compared 121 frames, 0 with differences")
  message(FATAL_ERROR "the imported game data's progress differs from the game's own (C = the game's, B = imported)")
endif()
file(REMOVE "${OUT}/B.fzst" "${OUT}/C.fzst")  # (12 MB each; a failing run keeps them for state_log.py show)
message("scenario_import_game_data: ok")
