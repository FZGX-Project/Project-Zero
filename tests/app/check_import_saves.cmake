# ctest app_import_saves (tests/cmake/v0100_import.cmake): the program's save import (experimental), "--import-save",
# with its message boxes answered by tests/app/box_probe.c on a desktop of its own that nobody sees:
#   cmake -DEXE=<ProjectZero.exe> -DPROBE=<box_probe> -DTOOL=<save_import_tool> -DOUT=<scratch folder>
#         -P check_import_saves.cmake
# The test tool makes made-up console saves (game data twice with other progress, a ghost) and puts the first game data
# onto a new card in Slot A; then
# - run 1: the program imports the second game data, the ghost and a text file: one question (it replaces the game
#   data: [Import] [Cancel]) answered Import, one result box (the game data replaced, the ghost added, the text file
#   not a GameCube save; [OK] [Saves Folder]) answered OK, exit code 1 (some refused); the card's game data then holds
#   the second save's progress and the ghost is there, and the newest backup of the game data is the first one;
# - run 2: the first game data again, the question answered with Escape (Cancel): exit code 3, every file of the save
#   folder (cards and backups) byte-identical;
# - run 3: "--import-save" in a headless run is refused (exit code 2), as "--restore-saves" is.
# No game data and no graphics are needed: a made-up disc ID (sys/boot.bin) gives the game's check its game code.
# Every box is a task dialog with the title "Project Zero - import saves (experimental)" and buttons as wide as their
# texts; a box shows the card folder from the save folder's own name on, the program's output in full.
file(REMOVE_RECURSE "${OUT}")
set(data "${OUT}/data")
set(save "${OUT}/save")
file(WRITE "${data}/sys/boot.bin" "GFZE8P00000000000000000000000000")  # (the 32 bytes of a disc ID; GFZE, 8P)
file(WRITE "${OUT}/notes.txt" "not a save\n")

function(run_tool out_var)
  execute_process(COMMAND "${TOOL}" ${ARGN} RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 60)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "save_import_tool ${ARGN} failed (${rc}):\n${out}${err}")
  endif()
  set(${out_var} "${out}" PARENT_SCOPE)
endfunction()
# "unlocks: ..." of a game data (save_import_tool check: the progress as the development command !unlocks prints it)
function(unlocks_of path out_var)
  run_tool(out check "${path}" --data "${data}")
  if(NOT out MATCHES "unlocks: ([^\n]*)")
    message(FATAL_ERROR "no progress for ${path}:\n${out}")
  endif()
  set(${out_var} "${CMAKE_MATCH_1}" PARENT_SCOPE)
endfunction()
# every file under the save folder with its SHA-256, one per line
function(hash_save_folder out_var)
  file(GLOB_RECURSE files LIST_DIRECTORIES false RELATIVE "${save}" "${save}/*")
  list(SORT files)
  set(lines "")
  foreach(f IN LISTS files)
    file(SHA256 "${save}/${f}" h)
    string(APPEND lines "${f} ${h}\n")
  endforeach()
  set(${out_var} "${lines}" PARENT_SCOPE)
endfunction()

run_tool(out make game "${OUT}/game1.gci" --seed 1)
run_tool(out make game "${OUT}/game2.gci" --seed 2)
run_tool(out make ghost "${OUT}/ghost.gci" --seed 3)
unlocks_of("${OUT}/game1.gci" game1_unlocks)
unlocks_of("${OUT}/game2.gci" game2_unlocks)
if(game1_unlocks STREQUAL game2_unlocks)
  message(FATAL_ERROR "the two made-up game data have the same progress")
endif()
# the first game data on a new card (the tool's import: the same walk with scripted answers)
run_tool(out import "${save}" "${OUT}/game1.gci" --data "${data}")
if(NOT out MATCHES "imported as 8P-GFZE-f_zero.dat.gci \\(added\\)")
  message(FATAL_ERROR "the first game data was not added:\n${out}")
endif()
set(game_file "${save}/card_a/8P-GFZE-f_zero.dat.gci")
file(SHA256 "${game_file}" game1_native)

# ---- run 1: replace the game data, add a ghost, refuse a text file
execute_process(COMMAND "${PROBE}" --timeout 60 --output "${OUT}/run1_output.txt" --press Import --press OK
                        "${EXE}" --import-save "${OUT}/game2.gci" --import-save "${OUT}/ghost.gci"
                        --import-save "${OUT}/notes.txt" --save "${save}" --data "${data}"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 90)
message("run 1:\n${out}${err}")
file(READ "${OUT}/run1_output.txt" program_output)
message("run 1, the program's output:\n${program_output}")
if(NOT rc EQUAL 1)
  message(FATAL_ERROR "run 1 ended with ${rc}, not 1 (some files refused; 2: the option is unknown, 72: a box stayed "
                      "open after its answer, 124: the program did not end in time)")
endif()
if(NOT out MATCHES "box_probe: 2 boxes, exit code 1")
  message(FATAL_ERROR "run 1: expected two boxes (the question, the result)")
endif()
string(REGEX MATCHALL "box: Project Zero - import saves \\(experimental\\)\nkind: task dialog\n" titles "${out}")
list(LENGTH titles title_count)
if(NOT title_count EQUAL 2)
  message(FATAL_ERROR "run 1: both boxes must be task dialogs titled \"Project Zero - import saves (experimental)\"")
endif()
if(out MATCHES " cut\n")
  message(FATAL_ERROR "run 1: a button is narrower than its text")
endif()
string(CONCAT question "\ntext: Import onto memory card A\\?\ntext: save\\\\card_a\ntext: \ntext: This replaces:\n"
       "text: - your game data \\(records, unlocks and options\\)\ntext: \ntext: The files there now are kept as "
       "backups: [^\n]*\nbutton: \"Import\" [^\n]*\nbutton: \"Cancel\" [^\n]*\n")
if(NOT out MATCHES "${question}")
  message(FATAL_ERROR "run 1: the question must name the card (as save\\card_a), the game data it replaces and the "
                      "backups, with the buttons [Import] [Cancel]")
endif()
string(CONCAT result "\ntext: Imported onto memory card A:\ntext: save\\\\card_a\ntext: - your game data \\(records, "
       "unlocks and options\\): replaced \\(the one before is kept as a backup\\)\ntext: - the ghost of [^\n]*: added\n"
       "text: \ntext: Not imported:\ntext: - notes.txt: this is not a GameCube save file \\(.gci\\)\n"
       "button: \"OK\" [^\n]*\nbutton: \"Saves Folder\" [^\n]*\n")
if(NOT out MATCHES "${result}")
  message(FATAL_ERROR "run 1: the result box must list the game data replaced, the ghost added and the text file "
                      "refused, with the buttons [OK] [Saves Folder]")
endif()
file(TO_NATIVE_PATH "${save}/card_a" full_card)
foreach(expected
        "\n${full_card}\n" "[saves] -> Import\n" "[saves] -> OK\n"
        "import: ${OUT}/game2.gci: imported as 8P-GFZE-f_zero.dat.gci (replaced)\n"
        "import: ${OUT}/notes.txt: refused: this is not a GameCube save file (.gci)\n")
  string(FIND "${program_output}" "${expected}" at)
  if(at EQUAL -1)
    message(FATAL_ERROR "run 1: the program's output must have the line \"${expected}\"")
  endif()
endforeach()
if(NOT program_output MATCHES "import: [^\n]*/ghost.gci: imported as 8P-GFZE-fzg[0-9A-F]+\\.dat\\.gci \\(added\\)\n")
  message(FATAL_ERROR "run 1: the program's output must say where the ghost went")
endif()
# the card: the second game data's progress, intact for the port; the ghost intact
run_tool(out check "${save}/card_a" --data "${data}")
message("the card after run 1:\n${out}")
set(ghost_line "card_a/8P-GFZE-fzg[0-9A-F]+\\.dat\\.gci: intact \\(the ghost of ")
if(NOT out MATCHES "card_a/8P-GFZE-f_zero.dat.gci: intact \\(" OR NOT out MATCHES "${ghost_line}")
  message(FATAL_ERROR "run 1: the card must hold the game data and the ghost, both intact for the port")
endif()
unlocks_of("${game_file}" card_unlocks)
if(NOT card_unlocks STREQUAL game2_unlocks)
  message(FATAL_ERROR "run 1: the card's game data does not hold the second save's progress:\n  card:   "
                      "${card_unlocks}\n  game2:  ${game2_unlocks}")
endif()
# the replaced game data: the newest backup version (backups/card_a/<file>/<seq>-<hash>.gci, seq higher = newer)
file(GLOB versions "${save}/backups/card_a/8P-GFZE-f_zero.dat.gci/*.gci")
list(SORT versions)
list(LENGTH versions version_count)
if(version_count EQUAL 0)
  message(FATAL_ERROR "run 1: no backup of the replaced game data")
endif()
list(GET versions -1 newest)
file(SHA256 "${newest}" newest_sha)
if(NOT newest_sha STREQUAL game1_native)
  message(FATAL_ERROR "run 1: the newest backup of the game data (${newest}) is not the game data it replaced")
endif()

# ---- run 2: the question answered with Escape: nothing changes
hash_save_folder(before)
# (no button starts with "Escape": box_probe answers the box with the Escape key, its cancel button)
execute_process(COMMAND "${PROBE}" --timeout 60 --output "${OUT}/run2_output.txt" --press Escape
                        "${EXE}" --import-save "${OUT}/game1.gci" --save "${save}" --data "${data}"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 90)
message("run 2:\n${out}${err}")
file(READ "${OUT}/run2_output.txt" program_output)
if(NOT rc EQUAL 3 OR NOT out MATCHES "box_probe: 1 boxes, exit code 3")
  message(FATAL_ERROR "run 2 ended with ${rc}: expected one box (the question), then exit code 3 (nothing imported)")
endif()
if(NOT program_output MATCHES "\\[saves\\] -> Cancel\n"
   OR NOT program_output MATCHES "game1.gci: not imported \\(cancelled\\)")
  message(FATAL_ERROR "run 2: the question must be answered Cancel and the file not imported:\n${program_output}")
endif()
hash_save_folder(after)
if(NOT before STREQUAL after)
  message(FATAL_ERROR "run 2: the save folder changed although the import was cancelled:\nbefore:\n${before}after:\n"
                      "${after}")
endif()

# ---- run 3: not in a headless run (nobody could answer)
execute_process(COMMAND "${EXE}" --import-save "${OUT}/game1.gci" --save "${save}" --data "${data}" --headless
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 60)
if(NOT rc EQUAL 2 OR NOT err MATCHES "--import-save asks the player; it cannot run --headless")
  message(FATAL_ERROR "run 3: a headless --import-save must be refused with exit code 2 (got ${rc}):\n${out}${err}")
endif()
hash_save_folder(after3)
if(NOT before STREQUAL after3)
  message(FATAL_ERROR "run 3: the save folder changed")
endif()
message("app_import_saves: ok")
