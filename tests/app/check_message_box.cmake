# ctest app_message_box_buttons (tests/cmake/v091_boxes.cmake): the program's message boxes are task dialogs whose
# buttons are as wide as their texts (the application manifest's Common Controls 6, src/app/ProjectZero.manifest), the
# save folder button says "Saves Folder", and a path inside the save folder is shown from the save folder's own name on
# while the program's output keeps it in full:
#   cmake -DEXE=<ProjectZero.exe> -DPROBE=<box_probe> -DOUT=<scratch folder> -P check_message_box.cmake
# "--restore-saves" with an empty save folder, deep in folders with long names, shows one SDL message box before any
# graphics start ("There are no save backups yet ... in:" and the backups folder, [OK] [Saves Folder]);
# tests/app/box_probe.c runs it on a desktop of its own that nobody sees, reads the box's text, measures the buttons
# and answers OK (never "Saves Folder": that would open a file manager window). No game data and no graphics are
# needed.
file(REMOVE_RECURSE "${OUT}")
set(save "${OUT}/a folder with a long name for a long path/and another folder with a long name/save")
file(MAKE_DIRECTORY "${save}")
execute_process(COMMAND "${PROBE}" --timeout 60 --output "${OUT}/program_output.txt" --press OK
                        "${EXE}" --restore-saves --save "${save}"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 90)
message("${out}${err}")
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "the run ended with ${rc} (72: the box stayed open after its answer; 124: the program did not "
                      "end in time)")
endif()
if(NOT out MATCHES "box: Project Zero - restore a save backup\nkind: task dialog\n")
  message(FATAL_ERROR "the box is not a task dialog (no Common Controls 6: the manifest is missing or not used)")
endif()
if(NOT out MATCHES "\nbutton: \"OK\" [^\n]*\nbutton: \"Saves Folder\" [^\n]*\nbox_probe: 1 boxes, exit code 0")
  message(FATAL_ERROR "expected the buttons [OK] [Saves Folder] and one box")
endif()
if(out MATCHES " cut\n")
  message(FATAL_ERROR "a button is narrower than its text")
endif()
# the box: the backups folder as "save\backups", the long folder names nowhere
string(FIND "${out}" "\ntext: There are no save backups yet." intro_at)
string(FIND "${out}" "\ntext: save\\backups\n" path_at)
string(FIND "${out}" "another folder with a long name" full_at)
if(intro_at EQUAL -1 OR path_at EQUAL -1 OR NOT full_at EQUAL -1)
  message(FATAL_ERROR "the box must say where the backups are as save\\backups (relative to the save folder's "
                      "parent), not the full path")
endif()
# the program's output (the session log or the console of "Restore a save backup.bat" in a player's folder): in full
file(READ "${OUT}/program_output.txt" program_output)
message("the program's output:\n${program_output}")
file(TO_NATIVE_PATH "${save}/backups" full_backups)
string(FIND "${program_output}" "\n${full_backups}\n" full_at)
string(FIND "${program_output}" "[saves] -> OK" answer_at)
if(full_at EQUAL -1 OR answer_at EQUAL -1)
  message(FATAL_ERROR "the program's output must have the message with the full path ${full_backups} and the answer")
endif()
