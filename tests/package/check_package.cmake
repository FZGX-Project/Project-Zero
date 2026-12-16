# The play folder made by tools/package/make_play_folder.sh (ctest package_play_folder, package_play_folder_update;
# tests/cmake/v090_package.cmake), checked by tools/package/check_play_folder.py:
#   cmake -DMODE=release|update -DBASH=<Git Bash> -DPYTHON=<python> -DSOURCE=<repository> -DBUILD=<build>
#         -DOUT=<scratch folder inside BUILD> -DVERSION=<x.y.z[-rcN]> -DSDL3=<the SDL 3 package's SDL3.dll>
#         -P check_package.cmake
# (the script itself finds the compiler's tools, the SDL 3 package and the Vulkan headers through BUILD's cache)
# MODE release: the release folder with its zip and the symbols archive (--release --symbols --zip): the checker on
#   the folder, the archive and the zip; the folder's program started with only Windows' own folders on PATH (--help:
#   it loads the folder's SDL3.dll and prints its version); the refusals, each leaving everything as it was: a folder
#   that is not empty (a player's folder: data and saves are never packaged), a zip whose top folder would not be
#   ProjectZero, a program whose version text is not a release's (a commit with changes, or no git) without
#   --allow-unreleased-version, an archive that has the same build id with another program in it or an incomplete entry
#   (the program without its version.txt: a run cut while writing it), an archive inside the folder, a build configured
#   from another source tree, a build whose compiler path is nowhere (a clear message, not a silent end); and the same
#   build id archived again when the program is the same (a step run twice: accepted, nothing in the archive changes),
#   a version text with a longer commit hash (git lengthens it when 7 digits are not unique) taken as a release's, no
#   half entry (.partial-*) left in the archive; the smoke test's script refuses a copy folder outside the build folder.
# MODE update: a made-up player's folder (data, saves, the symbols of 10 older versions, the old program file fzgx.exe,
#   an old licence file) updated with --symbols (as a developer's own play folder is): data, save and the symbols
#   folder are byte for byte as before and nothing is added to them, fzgx.exe and the old licence are gone, licenses has exactly the table's files; a second update
#   changes nothing in the archive; an update without --symbols keeps the full program in the folder's own symbols, and
#   the symbols of 10 older versions there all stay (nothing in a symbols folder is ever removed).
# The tests pass --allow-unreleased-version (the build of a tree with changes has a "-dirty" version text); the
# release's own calls never do. OUT is this test's own output: it is made again at every run.
foreach(v MODE BASH PYTHON SOURCE BUILD OUT)
  if(NOT DEFINED ${v} OR "${${v}}" STREQUAL "")
    message(FATAL_ERROR "check_package.cmake: -D${v}=... missing")
  endif()
endforeach()
cmake_path(IS_PREFIX BUILD "${OUT}" NORMALIZE out_inside)
cmake_path(COMPARE "${OUT}" EQUAL "${BUILD}" out_is_build)
if(NOT out_inside OR out_is_build)
  message(FATAL_ERROR "check_package.cmake: OUT (${OUT}) must be a folder inside the build folder (${BUILD})")
endif()
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(script "${SOURCE}/tools/package/make_play_folder.sh")
set(checker "${SOURCE}/tools/package/check_play_folder.py")

# make_play_folder.sh with ARGN; its exit code in <rc_var>, its output in <out_var>
function(package rc_var out_var)
  execute_process(COMMAND "${BASH}" "${script}" ${ARGN} RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err
                  TIMEOUT 300)
  set(${rc_var} "${rc}" PARENT_SCOPE)
  set(${out_var} "${out}${err}" PARENT_SCOPE)
endfunction()
function(package_ok what)
  package(rc text ${ARGN})
  message("--- make_play_folder.sh ${ARGN}\n${text}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "package (${what}): make_play_folder.sh failed (exit ${rc})")
  endif()
endfunction()
# a refusal: a non-zero exit and the message
function(package_refused what message_re)
  package(rc text ${ARGN})
  message("--- make_play_folder.sh ${ARGN} (to be refused)\n${text}")
  if(rc EQUAL 0)
    message(FATAL_ERROR "package (${what}): make_play_folder.sh did not refuse")
  endif()
  if(NOT text MATCHES "${message_re}")
    message(FATAL_ERROR "package (${what}): make_play_folder.sh refused without the message \"${message_re}\"")
  endif()
endfunction()
function(check what)
  execute_process(COMMAND "${PYTHON}" -I "${checker}" ${ARGN} --source "${SOURCE}" --build "${BUILD}"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  message("--- check_play_folder.py ${ARGN}\n${out}${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "package (${what}): check_play_folder.py found problems (exit ${rc})")
  endif()
endfunction()
# every file under DIR and its SHA-256, as one text (a folder's state)
function(tree_state dir out_var)
  set(state "")
  if(EXISTS "${dir}")
    file(GLOB_RECURSE files LIST_DIRECTORIES true RELATIVE "${dir}" "${dir}/*")
    list(SORT files)
    foreach(f IN LISTS files)
      if(IS_DIRECTORY "${dir}/${f}")
        string(APPEND state "${f}/\n")
      else()
        file(SHA256 "${dir}/${f}" h)
        string(APPEND state "${f} ${h}\n")
      endif()
    endforeach()
  else()
    set(state "(no folder)")
  endif()
  set(${out_var} "${state}" PARENT_SCOPE)
endfunction()
function(expect_unchanged what dir before)
  tree_state("${dir}" after)
  if(NOT after STREQUAL before)
    message(FATAL_ERROR "package (${what}): ${dir} changed:\nbefore:\n${before}\nafter:\n${after}")
  endif()
endfunction()

if(MODE STREQUAL "release")
  set(folder "${OUT}/pkg/ProjectZero")
  # (a release candidate's zip names it: make_play_folder.sh refuses it otherwise)
  string(REGEX MATCH "-rc[0-9]+$" rc_suffix "${VERSION}")
  set(zip "${OUT}/pkg/ProjectZero-test${rc_suffix}-windows-x64.zip")
  set(archive "${OUT}/symbols")
  package_ok(release --release --allow-unreleased-version --symbols "${archive}" --zip "${zip}" "${BUILD}" "${folder}")
  check(release "${folder}" --symbols "${archive}" --zip "${zip}" --sdl3 "${SDL3}")
  # the archive's entry was written whole and renamed: nothing half-written is left beside it
  file(GLOB partial LIST_DIRECTORIES true "${archive}/.partial-*")
  if(partial)
    message(FATAL_ERROR "package: a half-written archive entry is left: ${partial}")
  endif()

  # the folder's own program with only Windows' folders on PATH: it loads the folder's SDL3.dll (--help returns before
  # any window or file is opened)
  set(saved_path "$ENV{PATH}")
  set(ENV{PATH} "C:\\Windows\\System32;C:\\Windows")
  execute_process(COMMAND "${folder}/ProjectZero.exe" --help RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err
                  TIMEOUT 60)
  set(ENV{PATH} "${saved_path}")
  string(FIND "${out}" "Project Zero ${VERSION} " at)
  if(NOT rc EQUAL 2 OR NOT at EQUAL 0)
    message(FATAL_ERROR "package: the folder's ProjectZero.exe --help (PATH = Windows' folders only) gave exit ${rc} "
                        "(2 expected) and no first line \"Project Zero ${VERSION} ...\":\n${out}${err}")
  endif()

  # a folder that is not empty: refused, nothing in it changes, no archive entry is made
  file(WRITE "${OUT}/refuse/save/x" "a player's save\n")
  tree_state("${OUT}/refuse" before)
  package_refused("a folder with a save in it" "is not empty" --release --allow-unreleased-version
                  --symbols "${OUT}/symbols_refused" "${BUILD}" "${OUT}/refuse")
  expect_unchanged("a folder with a save in it" "${OUT}/refuse" "${before}")
  if(EXISTS "${OUT}/symbols_refused")
    message(FATAL_ERROR "package (a folder with a save in it): the refused run made ${OUT}/symbols_refused")
  endif()

  # the zip's top folder is the folder's name: anything but ProjectZero is refused
  package_refused("a zip from a folder not named ProjectZero" "ProjectZero" --release --allow-unreleased-version
                  --symbols "${OUT}/symbols_refused" --zip "${OUT}/other.zip" "${BUILD}" "${OUT}/pkg/Other")
  foreach(p "${OUT}/pkg/Other" "${OUT}/other.zip" "${OUT}/symbols_refused")
    if(EXISTS "${p}")
      message(FATAL_ERROR "package (a zip from a folder not named ProjectZero): the refused run made ${p}")
    endif()
  endforeach()

  # Made-up build folders for the refusals that the version text, the cache or the compiler's file decide: a program
  # that holds only a version text, the build's SDL3.dll, the build's cache (the entries the script reads; changed by
  # the REPLACE pairs of regular expression and new text) and CMake's compiler file (a build configured with the
  # compiler's name only, -DCMAKE_CXX_COMPILER=clang++ or the preset, keeps the compiler's path only in
  # CMakeFiles/<CMake version>/CMakeCXXCompiler.cmake, where the script looks for it; NO_COMPILER_FILE leaves it out).
  file(GLOB compiler_files RELATIVE "${BUILD}" "${BUILD}/CMakeFiles/*/CMakeCXXCompiler.cmake")
  function(fake_build dir text)
    cmake_parse_arguments(F "NO_COMPILER_FILE" "" "REPLACE" ${ARGN})
    file(MAKE_DIRECTORY "${dir}/src/app")
    file(WRITE "${dir}/src/app/ProjectZero.exe" "a made-up program\nProject Zero\n${text}\n")
    file(COPY_FILE "${SDL3}" "${dir}/src/app/SDL3.dll")
    file(READ "${BUILD}/CMakeCache.txt" cache)
    while(F_REPLACE)
      list(POP_FRONT F_REPLACE re with)
      string(REGEX REPLACE "${re}" "${with}" cache "${cache}")
    endwhile()
    file(WRITE "${dir}/CMakeCache.txt" "${cache}")
    if(NOT F_NO_COMPILER_FILE)
      foreach(f ${compiler_files})
        get_filename_component(sub "${dir}/${f}" DIRECTORY)
        file(MAKE_DIRECTORY "${sub}")
        file(COPY_FILE "${BUILD}/${f}" "${dir}/${f}")
      endforeach()
    endif()
  endfunction()
  # a refusal of a made-up build: nothing made
  function(fake_refused what message_re fake)  # [options of make_play_folder.sh...]
    package_refused("${what}" "${message_re}" --release --symbols "${OUT}/symbols_refused" ${ARGN} "${fake}"
                    "${fake}_out")
    foreach(p "${fake}_out" "${OUT}/symbols_refused")
      if(EXISTS "${p}")
        message(FATAL_ERROR "package (${what}): the refused run made ${p}")
      endif()
    endforeach()
  endfunction()

  # a version text that is not a release's: refused without --allow-unreleased-version
  foreach(kind dirty nogit)
    if(kind STREQUAL "dirty")
      set(text "0.0.1 1234567-dirty.abcdef 2026-01-01")
    else()
      set(text "0.0.1 nogit 2026-01-01")
    endif()
    fake_build("${OUT}/fake_${kind}" "${text}")
    fake_refused("version text ${text}" "not a release version" "${OUT}/fake_${kind}")
  endforeach()
  # a release candidate's version text (FZGX_VERSION_SUFFIX): taken as a release's, so the made-up program is refused
  # only at the next check (no build id); its zip must name the candidate, and a release's zip must not name one
  fake_build("${OUT}/fake_rc" "1.0.0-rc1 abcdef0 2026-12-20")
  package(rc text --release --symbols "${OUT}/symbols_refused" "${OUT}/fake_rc" "${OUT}/fake_rc_out")
  message("--- make_play_folder.sh (a release candidate's version text)\n${text}")
  if(rc EQUAL 0 OR text MATCHES "not a release version" OR NOT text MATCHES "no build id")
    message(FATAL_ERROR "package (the version text 1.0.0-rc1): refused as not a release's, or not at the build id")
  endif()
  package(rc text --release --symbols "${OUT}/symbols_refused" --zip "${OUT}/pkg/ProjectZero-1.0.0-rc1-windows-x64.zip"
          "${OUT}/fake_rc" "${OUT}/pkg_rc/ProjectZero")
  if(rc EQUAL 0 OR NOT text MATCHES "no build id")
    message(FATAL_ERROR "package (the version text 1.0.0-rc1, its zip named -rc1): not refused at the build id:\n"
                        "${text}")
  endif()
  fake_refused("a release candidate's zip without -rc1 in its name" "must have \"-rc1\" in it"
               "${OUT}/fake_rc" --zip "${OUT}/pkg/ProjectZero-1.0.0-windows-x64.zip")
  fake_build("${OUT}/fake_release" "1.0.0 abcdef0 2026-12-20")
  fake_refused("a release's zip with -rc1 in its name" "must not have -rcN in it"
               "${OUT}/fake_release" --zip "${OUT}/pkg/ProjectZero-1.0.0-rc1-windows-x64.zip")
  # a suffix other than -rcN is no version text of this project
  fake_build("${OUT}/fake_beta" "1.0.0-beta abcdef0 1999-12-31")
  fake_refused("the version text 1.0.0-beta" "no version text" "${OUT}/fake_beta")
  # a release's version text whose commit has more than 7 digits (git lengthens a short hash that is not unique): the
  # version rule takes it, so the made-up program is refused only at the next check (it has no build id)
  fake_build("${OUT}/fake_longhash" "0.0.1 12345678 2026-01-01")
  package(rc text --release --symbols "${OUT}/symbols_refused" "${OUT}/fake_longhash" "${OUT}/fake_longhash_out")
  message("--- make_play_folder.sh (a version text with an 8-digit commit)\n${text}")
  if(rc EQUAL 0 OR text MATCHES "not a release version" OR NOT text MATCHES "no build id")
    message(FATAL_ERROR "package (a version text with an 8-digit commit): refused as not a release's, or not at the "
                        "build id")
  endif()
  # a build configured with the compiler's name only and without CMake's compiler file: a clear refusal (it once ended
  # the script with exit 2 and no message)
  fake_build("${OUT}/fake_nocompiler" "0.0.1 1234567 2026-01-01" NO_COMPILER_FILE
             REPLACE "\nCMAKE_CXX_COMPILER:[A-Z]*=[^\n]*" "\nCMAKE_CXX_COMPILER:UNINITIALIZED=clang++")
  fake_refused("a build whose compiler's path is nowhere" "the build's compiler is not in" "${OUT}/fake_nocompiler")
  # a build configured from another source tree: its program would get this tree's player text and licences
  fake_build("${OUT}/fake_otherhome" "0.0.1 1234567 2026-01-01"
             REPLACE "\nCMAKE_HOME_DIRECTORY:INTERNAL=[^\n]*" "\nCMAKE_HOME_DIRECTORY:INTERNAL=${OUT}/another_checkout")
  fake_refused("a build of another source tree" "not from this script's source tree" "${OUT}/fake_otherhome")

  # the archive inside the folder (a slip when typing its path): refused, nothing made
  package_refused("an archive inside the folder" "inside it" --release --allow-unreleased-version
                  --symbols "${OUT}/pkg_inside/ProjectZero/symbols" "${BUILD}" "${OUT}/pkg_inside/ProjectZero")
  if(EXISTS "${OUT}/pkg_inside")
    message(FATAL_ERROR "package (an archive inside the folder): the refused run made ${OUT}/pkg_inside")
  endif()

  # the archive already has this build id with another program: refused, nothing written
  file(GLOB ids RELATIVE "${archive}" "${archive}/*")
  list(LENGTH ids n)
  if(NOT n EQUAL 1)
    message(FATAL_ERROR "package: the archive ${archive} has ${n} entries (1 expected): ${ids}")
  endif()
  file(WRITE "${OUT}/conflict/${ids}/ProjectZero.exe" "another program\n")
  file(WRITE "${OUT}/conflict/${ids}/version.txt" "build id ${ids}\nanother version\n")
  tree_state("${OUT}/conflict" before)
  package_refused("the archive has another program of this build id" "another program" --release
                  --allow-unreleased-version --symbols "${OUT}/conflict" "${BUILD}" "${OUT}/pkg_conflict/ProjectZero")
  expect_unchanged("the archive has another program of this build id" "${OUT}/conflict" "${before}")
  if(EXISTS "${OUT}/pkg_conflict")
    message(FATAL_ERROR "package (the archive has another program of this build id): the refused run made "
                        "${OUT}/pkg_conflict")
  endif()
  # ... or this very program without its version.txt (a run cut while writing the entry): refused as incomplete
  file(MAKE_DIRECTORY "${OUT}/incomplete/${ids}")
  file(COPY_FILE "${BUILD}/src/app/ProjectZero.exe" "${OUT}/incomplete/${ids}/ProjectZero.exe")
  tree_state("${OUT}/incomplete" before)
  package_refused("an incomplete archive entry" "incomplete entry" --release --allow-unreleased-version
                  --symbols "${OUT}/incomplete" "${BUILD}" "${OUT}/pkg_incomplete/ProjectZero")
  expect_unchanged("an incomplete archive entry" "${OUT}/incomplete" "${before}")
  if(EXISTS "${OUT}/pkg_incomplete")
    message(FATAL_ERROR "package (an incomplete archive entry): the refused run made ${OUT}/pkg_incomplete")
  endif()

  # the smoke test's script copies a folder into COPY, which it first empties: a COPY outside the build folder is
  # refused before anything (the guard of a hand run or a wrong registration)
  set(probe "${BUILD}/../fzgx-smoke-copy-guard-probe")
  execute_process(COMMAND "${CMAKE_COMMAND}" -DFOLDER=${OUT}/no_such_folder -DCOPY=${probe} -DBUILD=${BUILD}
                          -P "${SOURCE}/tests/package/check_folder_smoke.cmake"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE e)
  string(REGEX REPLACE "[ \n]+" " " flat "${o}${e}")  # (CMake wraps its error messages)
  if(rc EQUAL 0 OR NOT flat MATCHES "COPY .* must be a folder inside the build folder" OR EXISTS "${probe}")
    message(FATAL_ERROR "package: check_folder_smoke.cmake took a COPY folder outside the build folder (exit ${rc}):\n"
                        "${o}${e}")
  endif()

  # the same program archived again (a release step run a second time into a new folder): accepted, the archive
  # unchanged
  tree_state("${archive}" before)
  package_ok("the same build id again" --release --allow-unreleased-version --symbols "${archive}" "${BUILD}"
             "${OUT}/pkg_again/ProjectZero")
  expect_unchanged("the same build id again" "${archive}" "${before}")
  check("the same build id again" "${OUT}/pkg_again/ProjectZero" --symbols "${archive}")
elseif(MODE STREQUAL "update")
  # a made-up player's folder of an older version, laid out as one updated many times before 0.9.0: the symbols of 10
  # older versions in its own symbols folder (each a build id with the full program and version.txt)
  set(folder "${OUT}/player")
  file(WRITE "${folder}/data/files/x.txt" "extracted game data\n")
  file(WRITE "${folder}/save/settings.ini" "[game]\n")
  file(WRITE "${folder}/save/card_a/x" "a memory card file\n")
  foreach(i RANGE 0 9)
    set(old_id "${i}0000000000000004C4C44205044422E1")
    file(WRITE "${folder}/symbols/${old_id}/ProjectZero.exe" "an older version's full program (${i})\n")
    file(WRITE "${folder}/symbols/${old_id}/version.txt" "build id ${old_id}\n0.8.${i} 0000000 2026-01-01\n")
  endforeach()
  file(WRITE "${folder}/fzgx.exe" "the program file of the versions before 0.1.9\n")
  file(WRITE "${folder}/licenses/Old-licence.txt" "a licence file of an older version\n")
  file(WRITE "${folder}/HOW_TO_PLAY.txt" "an older text\n")
  foreach(d data save symbols)
    tree_state("${folder}/${d}" before_${d})
  endforeach()
  set(archive "${OUT}/symbols")
  package_ok(update --symbols "${archive}" "${BUILD}" "${folder}")
  foreach(d data save symbols)
    expect_unchanged(update "${folder}/${d}" "${before_${d}}")
  endforeach()
  foreach(f "${folder}/fzgx.exe" "${folder}/licenses/Old-licence.txt")
    if(EXISTS "${f}")
      message(FATAL_ERROR "package (update): ${f} is still there")
    endif()
  endforeach()
  check(update "${folder}" --player-folder --symbols "${archive}" --sdl3 "${SDL3}")

  # the same update again: nothing in the archive changes
  tree_state("${archive}" before)
  package_ok("update again" --symbols "${archive}" "${BUILD}" "${folder}")
  expect_unchanged("update again" "${archive}" "${before}")
  check("update again" "${folder}" --player-folder --symbols "${archive}")

  # an update without --symbols: the full program goes into the folder's own symbols folder (as before 0.9.0)
  set(folder2 "${OUT}/player2")
  file(WRITE "${folder2}/save/settings.ini" "[game]\n")
  package_ok("update, symbols in the folder" "${BUILD}" "${folder2}")
  check("update, symbols in the folder" "${folder2}" --player-folder --symbols "${folder2}/symbols")

  # ... into a folder that holds the symbols of 10 older versions: all of them stay, byte for byte (the script never
  # removes a symbols folder; it once kept only the newest 10), and this build's entry is the one new
  set(folder3 "${OUT}/player3")
  file(WRITE "${folder3}/save/settings.ini" "[game]\n")
  foreach(i RANGE 0 9)
    file(WRITE "${folder3}/symbols/OLD${i}/ProjectZero.exe" "the full program of an older version (${i})\n")
    file(WRITE "${folder3}/symbols/OLD${i}/version.txt" "build id OLD${i}\n")
  endforeach()
  tree_state("${folder3}/symbols" before)
  package_ok("update, symbols of 10 older versions in the folder" "${BUILD}" "${folder3}")
  file(GLOB entries RELATIVE "${folder3}/symbols" "${folder3}/symbols/*")
  list(REMOVE_ITEM entries OLD0 OLD1 OLD2 OLD3 OLD4 OLD5 OLD6 OLD7 OLD8 OLD9)
  list(LENGTH entries n)
  if(NOT n EQUAL 1)
    message(FATAL_ERROR "package (update, symbols of 10 older versions): ${n} new entries (1 expected): ${entries}")
  endif()
  tree_state("${folder3}/symbols" after)
  string(REGEX REPLACE "${entries}/[^\n]*\n" "" after "${after}")
  if(NOT after STREQUAL before)
    message(FATAL_ERROR "package (update, symbols of 10 older versions): the older versions' symbols changed:\n"
                        "before:\n${before}\nafter (without the new entry):\n${after}")
  endif()
else()
  message(FATAL_ERROR "check_package.cmake: MODE must be release or update, not ${MODE}")
endif()
message("package test (${MODE}) passed")
