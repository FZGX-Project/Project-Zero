# The launcher's Audio page and a sound card chosen by a name that is not connected (docs/AUDIO.md "The sound card";
# ctest app_launcher_audio_notice, tests/cmake/v091_audio.cmake):
#   cmake -DEXE=<fzgx> -DSCRIPT=<tests/app/launcher_audio_notice.txt> -DOUT=<fresh folder>
#         -P check_launcher_audio_notice.cmake
# The launcher in a window that is never shown (FZGX_LAUNCHER_TEST=script:SCRIPT) on SDL's silent dummy sound driver
# (SDL_AUDIO_DRIVER=dummy: its one playback device is "System audio playback device"; never a real sound card), its
# settings.ini choosing a device by a name no driver lists. The script's four "expect-audio-notice" lines must hold:
# the line under Output device says that the default device plays instead, and there is none after the connected
# device or the system's default is chosen. The launcher has no sound stream yet (the game opens it): there the line
# comes from the list of the connected devices. No game data needed; nothing is played.
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/save")
file(WRITE "${OUT}/save/settings.ini" "[audio]\ndevice = A sound card that is not connected\nvolume = 0\n")
execute_process(COMMAND ${CMAKE_COMMAND} -E env FZGX_LAUNCHER_TEST=script:${SCRIPT} SDL_AUDIO_DRIVER=dummy
                        "${EXE}" --save "${OUT}/save" --data "${OUT}/no-data" --null-audio
                TIMEOUT 100
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
file(WRITE "${OUT}/run.log" "exit ${rc}\n${out}\n${err}")
if(NOT rc EQUAL 0 OR out MATCHES "FAILED" OR err MATCHES "unknown command|failed:")
  message(FATAL_ERROR "the launcher's script failed (exit ${rc}):\n${out}\n${err}")
endif()
string(REGEX MATCHALL "ui-dump: expect audio notice \"[^\"\n]*\": ok" oks "${out}")
list(LENGTH oks n)
if(NOT n EQUAL 4)
  message(FATAL_ERROR "the launcher's Audio page: ${n} of the script's 4 expectations held:\n${out}\n${err}")
endif()
if(NOT out MATCHES "launcher: quit")
  message(FATAL_ERROR "the launcher did not quit at the script's end:\n${out}\n${err}")
endif()
file(READ "${OUT}/save/settings.ini" ini)
if(NOT ini MATCHES "\ndevice = System audio playback device\n")
  message(FATAL_ERROR "settings.ini does not keep the device chosen last (the dummy driver's):\n${ini}\n${out}")
endif()
message("launcher audio notice: ok (4 expectations held)")
