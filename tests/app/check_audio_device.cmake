# A sound card chosen by its name follows being unplugged and plugged in again during a race (docs/AUDIO.md "The sound
# card"; ctest app_audio_device_follow, tests/cmake/v091_audio.cmake):
#   cmake -DEXE=<fzgx> -DPYTHON=<python> -DSRC=<repository> -DOUT=<fresh folder> -P check_audio_device.cmake
# Two runs of tests/app/audio_device_race.txt (a time attack race, the computer driving) in a window that is never
# shown (FZGX_HIDDEN_WINDOW=1), in virtual time, with a sound card stream on SDL's silent dummy driver
# (SDL_AUDIO_DRIVER=dummy: one playback device, "System audio playback device"; never a real sound card, and the
# volume is 0 as well), that device chosen by its name in settings.ini, each with --state-log and --audio-out:
#   follow: "!audio-device=gone" at frame 4400 (no playback device counts as connected, as if the device had been
#           unplugged: audio_port.h detail::set_output_devices_for_test), the in-game menu's Audio page at 4420
#           (audio_notice_gone.txt: "Not connected now: the default device plays instead."), "!audio-device=back" at
#           4600 (SDL's list again: the device is connected) and the Audio page at 4620 (audio_notice_back.txt: no
#           line). The session log must say where the sound plays after each move: the default device instead of the
#           chosen one, then the chosen device, connected now.
#   plain:  the same menus at the same frames (the Audio page shown and closed), no device commands: the stream stays
#           on the chosen device (no "output device now" line).
# The game state of every race frame (tools/test/state_log.py compare) and the sound written out (byte for byte) must
# be the same in both: the stream's moves change nothing of the game, and --audio-out takes the sound before the
# device. The session log's header must name the dummy driver's device (else the dummy driver was not used: the test
# fails at once). "dropped" lines are allowed (virtual time runs faster than the dummy device plays).
# Needs FZGX_DATA=<extracted data folder> (skipped without).
if(NOT DEFINED ENV{FZGX_DATA} OR "$ENV{FZGX_DATA}" STREQUAL "")
  message("audio device test skipped: FZGX_DATA not set")
  return()
endif()
set(device "System audio playback device")
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
file(COPY "${SRC}/tests/app/audio_notice_gone.txt" "${SRC}/tests/app/audio_notice_back.txt" DESTINATION "${OUT}")
file(WRITE "${OUT}/audio_plain_menu.txt"
     "# the Audio page shown and closed (check_audio_device.cmake, the plain run)\npage audio\nclose\n")
file(READ "${SRC}/tests/app/audio_device_race.txt" base)
set(follow "${base}")
string(REPLACE "# DEVICE-1" "!audio-device=gone" follow "${follow}")
string(REPLACE "# MENU-1" "!menu=audio_notice_gone.txt" follow "${follow}")
string(REPLACE "# DEVICE-2" "!audio-device=back" follow "${follow}")
string(REPLACE "# MENU-2" "!menu=audio_notice_back.txt" follow "${follow}")
set(plain "${base}")
string(REPLACE "# MENU-1" "!menu=audio_plain_menu.txt" plain "${plain}")
string(REPLACE "# MENU-2" "!menu=audio_plain_menu.txt" plain "${plain}")
foreach(run IN ITEMS follow plain)
  file(WRITE "${OUT}/${run}.txt" "${${run}}")
  file(MAKE_DIRECTORY "${OUT}/save_${run}")
  file(WRITE "${OUT}/save_${run}/settings.ini"
       "[graphics]\nwindow_width = 640\nwindow_height = 480\n[audio]\ndevice = ${device}\nvolume = 0\n")
  execute_process(COMMAND ${CMAKE_COMMAND} -E env FZGX_HIDDEN_WINDOW=1 SDL_AUDIO_DRIVER=dummy
                          "${EXE}" --data "$ENV{FZGX_DATA}" --save "${OUT}/save_${run}" --no-launcher --virtual-time
                          --frames 5100 --input "${OUT}/${run}.txt" --state-log "${OUT}/${run}.fzst"
                          --audio-out "${OUT}/${run}.wav"
                  TIMEOUT 400
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE out)
  file(WRITE "${OUT}/${run}.log" "exit ${rc}\n${out}")
  file(GLOB logs "${OUT}/save_${run}/logs/ProjectZero-*.log")
  list(LENGTH logs nlogs)
  if(NOT nlogs EQUAL 1)
    message(FATAL_ERROR "the ${run} run: expected one session log, found ${nlogs} (exit ${rc}):\n${out}")
  endif()
  file(READ "${logs}" log)
  # the header's sound card line: the dummy driver's device (a real sound card's name: the dummy driver was not used)
  if(NOT log MATCHES "audio: ${device}, [0-9]+ Hz [^\n]*; the chosen device[\r\n]")
    message(FATAL_ERROR "the ${run} run did not play on SDL's dummy driver's device \"${device}\" (the session log's "
                        "audio line):\n${log}")
  endif()
  if(NOT rc EQUAL 0 OR out MATCHES "not decompiled yet|PANIC|FAILED|\\[vulkan error\\]")
    message(FATAL_ERROR "the ${run} run failed (exit ${rc}):\n${out}")
  endif()
  if(NOT out MATCHES "script: end" OR NOT out MATCHES "race: start: Time Attack \\(kind 2\\), course 16")
    message(FATAL_ERROR "the ${run} run did not reach the race and the script's end:\n${out}")
  endif()
  string(REGEX MATCHALL "menu: closed \\(back to the game\\)" closed "${out}")
  list(LENGTH closed n)
  if(NOT n EQUAL 2)
    message(FATAL_ERROR "the ${run} run opened and closed the in-game menu ${n} times (2 expected):\n${out}")
  endif()
  set(log_${run} "${log}")
  set(out_${run} "${out}")
endforeach()

# follow: the Audio page's line both times, and where the sound played in the session log, in this order
string(REGEX MATCHALL "ui-dump: expect audio notice [^\n]*: ok" oks "${out_follow}")
list(LENGTH oks n)
if(NOT n EQUAL 2)
  message(FATAL_ERROR "the Audio page's line under Output device: ${n} of 2 expectations held:\n${out_follow}")
endif()
set(gone_line "audio: output device now ${device} (the default device: the chosen \"${device}\" is not connected)")
string(FIND "${log_follow}" "${gone_line}" gone)
string(FIND "${log_follow}" "audio: output device now ${device} (the chosen device, connected now)" back)
if(gone EQUAL -1 OR back EQUAL -1 OR back LESS gone)
  message(FATAL_ERROR "the session log does not say that the default device played while the chosen one was gone and "
                      "the chosen one after it came back:\n${log_follow}")
endif()
string(REGEX MATCHALL "audio: output device now" moves "${log_follow}")
list(LENGTH moves n)
if(NOT n EQUAL 2)
  message(FATAL_ERROR "the session log has ${n} \"output device now\" lines (2 expected):\n${log_follow}")
endif()
if(log_plain MATCHES "audio: output device now")
  message(FATAL_ERROR "the plain run moved the stream (no device came or went):\n${log_plain}")
endif()

# the game and the sound written out: the same in both runs
file(SHA256 "${OUT}/follow.wav" a)
file(SHA256 "${OUT}/plain.wav" b)
file(SIZE "${OUT}/plain.wav" wav_size)
if(NOT a STREQUAL b OR wav_size LESS 100000)
  message(FATAL_ERROR "the sound written out differs between the run whose device came and went and the plain run "
                      "(or is empty: ${wav_size} bytes)")
endif()
execute_process(COMMAND "${PYTHON}" -I "${SRC}/tools/test/state_log.py" compare "${OUT}/plain.fzst" "${OUT}/follow.fzst"
                        --max 3
                RESULT_VARIABLE rc OUTPUT_VARIABLE cmp ERROR_VARIABLE cmp)
if(NOT rc EQUAL 0 OR NOT cmp MATCHES "compared [1-9][0-9]+ frames, 0 with differences")
  message(FATAL_ERROR "the run whose device came and went changed the game:\n${cmp}")
endif()
string(REGEX MATCH "compared [0-9]+ frames" frames "${cmp}")
message("audio device follow: the default device while the chosen one was gone, the chosen one again after it came "
        "back; ${frames}, 0 with differences, the sound written out identical")
