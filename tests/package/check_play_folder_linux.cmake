# The Linux play folder made by tools/package/make_play_folder_linux.sh (ctest package_linux_play_folder;
# tests/cmake/linux_package.cmake):
#   cmake -DBASH=<bash> -DSOURCE=<repository> -DBUILD=<build> -DOUT=<scratch folder inside BUILD> -DREADELF=<readelf>
#         -P check_play_folder_linux.cmake
# A new folder: exactly the program, lib/libSDL3.so.0, HOW_TO_PLAY.txt (tools/package/HOW_TO_PLAY_LINUX.txt),
# restore-save-backup.sh, ProjectZero.png (a PNG picture), add-to-menu.sh, licenses/ with its files (none empty) and
# symbols/<build id>/ (the full program and version.txt); the folder's program has no debug information but its symbol
# table, and its run path is $ORIGIN/lib.
# add-to-menu.sh (with XDG_DATA_HOME inside OUT) writes the menu entry that starts the folder's program with its icon,
# and --remove takes it away again.
# A copy of the folder elsewhere starts (--help, with no LD_LIBRARY_PATH; exit code 2 and the usage, as on Windows): it
# loads the copy's own SDL 3.
# An update of a made-up player's folder (data/, save/ and an older build's symbols) keeps those byte for byte.
# A release (--release --allow-unreleased-version --symbols --tar) makes the folder and its .tar.gz, whose top folder is
# ProjectZero/ with the program and the scripts executable; a release into a folder that is not empty and a .tar.gz of
# a folder not called ProjectZero are refused.
# OUT is this test's own output: it is made again at every run.
foreach(v BASH SOURCE BUILD OUT READELF)
  if(NOT DEFINED ${v} OR "${${v}}" STREQUAL "")
    message(FATAL_ERROR "check_play_folder_linux.cmake: -D${v}=... missing")
  endif()
endforeach()
cmake_path(IS_PREFIX BUILD "${OUT}" NORMALIZE out_inside)
if(NOT out_inside)
  message(FATAL_ERROR "check_play_folder_linux.cmake: OUT (${OUT}) must be a folder inside the build folder")
endif()
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(script "${SOURCE}/tools/package/make_play_folder_linux.sh")
set(kUsageExitCode 2)  # ProjectZero --help: the usage message's exit code (src/app/main.cpp)
set(folder "${OUT}/ProjectZero")
set(want_top HOW_TO_PLAY.txt ProjectZero ProjectZero.png add-to-menu.sh lib licenses restore-save-backup.sh symbols)
set(kPngSignature "89504e470d0a1a0a")  # the first 8 bytes of every PNG file
set(menu_entry_name "io.github.FZGX_Project.ProjectZero.desktop")  # tools/package/add-to-menu.sh
set(want_licenses Dear-ImGui-MIT.txt FXAA-NVIDIA-Falcor-BSD-3-Clause.txt
    Gekko-estimate-tables-Dolphin-GPL-2.0-or-later.txt OpenGL-header-glcorearb-Khronos-MIT.txt
    Project-Zero-GPL-2.0.txt SDL3-built-in-parts.txt SDL3-zlib.txt SMAA-MIT.txt Vulkan-Headers-Khronos-MIT.txt
    Vulkan-Memory-Allocator-MIT.txt pl_mpeg-MIT.txt volk-MIT.txt)

# Stops the test with a message.
function(fail what)
  message(FATAL_ERROR "package_linux_play_folder: ${what}")
endfunction()

# Runs make_play_folder_linux.sh <ARGN> <build> <dest>; stops the test unless it ends with exit code 0.
function(make_folder_at dest)
  execute_process(COMMAND "${BASH}" "${script}" ${ARGN} "${BUILD}" "${dest}" RESULT_VARIABLE rc OUTPUT_VARIABLE out
                  ERROR_VARIABLE err TIMEOUT 120)
  if(NOT rc EQUAL 0)
    fail("make_play_folder_linux.sh ended with ${rc}:\n${out}${err}")
  endif()
  message(STATUS "${out}")
endfunction()

# Runs make_play_folder_linux.sh <build> <folder> (a player's folder, made or updated).
function(make_folder)
  make_folder_at("${folder}")
endfunction()

# Runs make_play_folder_linux.sh <ARGN> <build> <dest>; stops the test unless it is refused with a message that
# matches <message_re>.
function(expect_refused what message_re dest)
  execute_process(COMMAND "${BASH}" "${script}" ${ARGN} "${BUILD}" "${dest}" RESULT_VARIABLE rc OUTPUT_VARIABLE out
                  ERROR_VARIABLE err TIMEOUT 120)
  if(rc EQUAL 0 OR NOT err MATCHES "${message_re}")
    fail("${what}: make_play_folder_linux.sh ended with ${rc}, not refused with \"${message_re}\":\n${out}${err}")
  endif()
endfunction()

# Stops the test unless the folder <dir> holds exactly the names <ARGN> (sorted).
function(expect_names dir)
  file(GLOB names RELATIVE "${dir}" "${dir}/*")
  list(SORT names)
  set(want ${ARGN})
  list(SORT want)
  if(NOT names STREQUAL want)
    fail("${dir} holds \"${names}\", not \"${want}\"")
  endif()
endfunction()

# Puts the files' hashes under <dir> (path=hash, sorted) into <var>.
function(tree_hashes dir var)
  file(GLOB_RECURSE files RELATIVE "${dir}" "${dir}/*")
  list(SORT files)
  set(lines "")
  foreach(f IN LISTS files)
    file(SHA256 "${dir}/${f}" h)
    list(APPEND lines "${f}=${h}")
  endforeach()
  set(${var} "${lines}" PARENT_SCOPE)
endfunction()

# ---- a new folder ---------------------------------------------------------------------------------------------------
make_folder()
expect_names("${folder}" ${want_top})
expect_names("${folder}/lib" libSDL3.so.0)
expect_names("${folder}/licenses" ${want_licenses})
foreach(f IN LISTS want_licenses)
  file(SIZE "${folder}/licenses/${f}" size)
  if(size EQUAL 0)
    fail("licenses/${f} is empty")
  endif()
endforeach()
file(SHA256 "${folder}/HOW_TO_PLAY.txt" got)
file(SHA256 "${SOURCE}/tools/package/HOW_TO_PLAY_LINUX.txt" want)
if(NOT got STREQUAL want)
  fail("HOW_TO_PLAY.txt is not tools/package/HOW_TO_PLAY_LINUX.txt")
endif()
file(GLOB symbol_ids RELATIVE "${folder}/symbols" "${folder}/symbols/*")
list(LENGTH symbol_ids symbol_count)
if(NOT symbol_count EQUAL 1)
  fail("symbols/ holds \"${symbol_ids}\", not one build id")
endif()
expect_names("${folder}/symbols/${symbol_ids}" ProjectZero version.txt)

# the folder's program: no debug information, its symbol table, the run path $ORIGIN/lib
execute_process(COMMAND "${READELF}" -S -d "${folder}/ProjectZero" OUTPUT_VARIABLE elf RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
  fail("readelf could not read the folder's program")
endif()
if(elf MATCHES "\\.debug_")
  fail("the folder's program still has debug information")
endif()
if(NOT elf MATCHES "\\.symtab")
  fail("the folder's program has lost its symbol table (crash reports name functions by it)")
endif()
if(NOT elf MATCHES "RUNPATH[^\n]*\\[\\$ORIGIN/lib\\]")
  fail("the folder's program's run path is not $ORIGIN/lib")
endif()

# the icon is a PNG picture
file(READ "${folder}/ProjectZero.png" signature LIMIT 8 HEX)
if(NOT signature STREQUAL kPngSignature)
  fail("ProjectZero.png is not a PNG picture (it starts with ${signature})")
endif()

# the menu entry: written into the test's own applications folder, naming the folder's program and icon; then removed
set(xdg "${OUT}/xdg")
set(entry "${xdg}/applications/${menu_entry_name}")
execute_process(COMMAND "${CMAKE_COMMAND}" -E env XDG_DATA_HOME=${xdg} sh "${folder}/add-to-menu.sh"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 30)
if(NOT rc EQUAL 0 OR NOT EXISTS "${entry}")
  fail("add-to-menu.sh ended with ${rc} and wrote no ${entry}:\n${out}${err}")
endif()
file(READ "${entry}" entry_text)
foreach(line "Exec=\"${folder}/ProjectZero\"" "Icon=${folder}/ProjectZero.png" "Path=${folder}")
  string(FIND "${entry_text}" "\n${line}\n" at)
  if(at LESS 0)
    fail("the menu entry has no line ${line}:\n${entry_text}")
  endif()
endforeach()
execute_process(COMMAND "${CMAKE_COMMAND}" -E env XDG_DATA_HOME=${xdg} sh "${folder}/add-to-menu.sh" --remove
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 30)
if(NOT rc EQUAL 0 OR EXISTS "${entry}")
  fail("add-to-menu.sh --remove ended with ${rc} and left ${entry}:\n${out}${err}")
endif()

# a copy elsewhere starts with its own SDL 3 (no LD_LIBRARY_PATH; another working folder): --help returns before any
# window or file is opened, with the exit code of a usage message
set(copy "${OUT}/moved/Games")
file(MAKE_DIRECTORY "${copy}")
file(COPY "${folder}" DESTINATION "${copy}" USE_SOURCE_PERMISSIONS)
execute_process(COMMAND "${CMAKE_COMMAND}" -E env --unset=LD_LIBRARY_PATH "${copy}/ProjectZero/ProjectZero" --help
                WORKING_DIRECTORY "${OUT}" RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 30)
if(NOT rc EQUAL kUsageExitCode OR NOT out MATCHES "usage: ProjectZero")
  fail("the moved folder's program --help gave exit ${rc} (${kUsageExitCode} expected) and no usage:\n${out}${err}")
endif()

# ---- an update of a player's folder: data, saves and older symbols stay as they are -----------------------------
file(WRITE "${folder}/data/a_file.bin" "the player's game data\n")
file(WRITE "${folder}/save/settings.ini" "[game]\nshow_launcher=0\n")
file(WRITE "${folder}/save/card_a/a_save.gci" "a save\n")
file(WRITE "${folder}/symbols/0123456789abcdef/version.txt" "an older build\n")
file(WRITE "${folder}/licenses/an-older-licence.txt" "gone after the update\n")
tree_hashes("${folder}/data" data_before)
tree_hashes("${folder}/save" save_before)
tree_hashes("${folder}/symbols" symbols_before)
make_folder()
tree_hashes("${folder}/data" data_after)
tree_hashes("${folder}/save" save_after)
tree_hashes("${folder}/symbols" symbols_after)
foreach(part data save symbols)
  if(NOT ${part}_before STREQUAL ${part}_after)
    fail("the update changed ${part}/:\nbefore ${${part}_before}\nafter  ${${part}_after}")
  endif()
endforeach()
expect_names("${folder}/licenses" ${want_licenses})

# ---- a release: the folder and its .tar.gz --------------------------------------------------------------------------
set(release "${OUT}/release/ProjectZero")
set(archive "${OUT}/release/ProjectZero-test-linux-x86_64.tar.gz")
set(release_args --release --allow-unreleased-version --symbols "${OUT}/release_symbols")
make_folder_at("${release}" ${release_args} --tar "${archive}")
expect_names("${release}" HOW_TO_PLAY.txt ProjectZero ProjectZero.png add-to-menu.sh lib licenses
             restore-save-backup.sh)
find_program(tar_tool tar REQUIRED)
execute_process(COMMAND "${tar_tool}" -tvzf "${archive}" RESULT_VARIABLE rc OUTPUT_VARIABLE listing ERROR_VARIABLE err)
if(NOT rc EQUAL 0)
  fail("the release's archive cannot be read: ${err}")
endif()
foreach(member ProjectZero add-to-menu.sh restore-save-backup.sh)
  if(NOT listing MATCHES "\n-rwx[^\n]* ProjectZero/${member}\n")
    fail("the archive has no executable ProjectZero/${member}:\n${listing}")
  endif()
endforeach()
execute_process(COMMAND "${tar_tool}" -tzf "${archive}" OUTPUT_VARIABLE names)
string(REGEX REPLACE "\n$" "" names "${names}")
string(REPLACE "\n" ";" names "${names}")
foreach(name IN LISTS names)
  if(NOT name MATCHES "^ProjectZero/")
    fail("the archive holds ${name}, outside the top folder ProjectZero/")
  endif()
endforeach()
expect_refused("a release into a folder that is not empty" "is not empty" "${release}" ${release_args})
expect_refused("a .tar.gz of a folder not called ProjectZero" "must be called ProjectZero" "${OUT}/release/Other"
               ${release_args} --tar "${OUT}/release/other.tar.gz")
message(STATUS "package_linux_play_folder: passed")
