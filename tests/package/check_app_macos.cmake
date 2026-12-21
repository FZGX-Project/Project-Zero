# The macOS app made by tools/package/make_app_macos.sh (ctest package_macos_app; tests/cmake/macos_package.cmake):
#   cmake -DBASH=<bash> -DSOURCE=<repository> -DBUILD=<build> -DOUT=<scratch folder inside BUILD>
#         -P check_app_macos.cmake
# A release (--release --allow-unreleased-version --symbols --zip): the folder holds exactly ProjectZero.app,
# HOW_TO_PLAY.txt (tools/package/HOW_TO_PLAY_MACOS.txt) and licenses/ with its files (none empty); the app holds the
# program, SDL 3, MoltenVK, its icon and the licences, names no folder of the build machine and is signed; the symbols'
# archive has the full program and version.txt. The app unpacked from the .zip into another folder is still signed and
# starts (--help; exit code 2 and the usage, as on Windows) with its own SDL 3.
# A folder that is not empty and a .zip with another name are refused.
# OUT is this test's own output: it is made again at every run.
foreach(v BASH SOURCE BUILD OUT)
  if(NOT DEFINED ${v} OR "${${v}}" STREQUAL "")
    message(FATAL_ERROR "check_app_macos.cmake: -D${v}=... missing")
  endif()
endforeach()
cmake_path(IS_PREFIX BUILD "${OUT}" NORMALIZE out_inside)
if(NOT out_inside)
  message(FATAL_ERROR "check_app_macos.cmake: OUT (${OUT}) must be a folder inside the build folder")
endif()
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(script "${SOURCE}/tools/package/make_app_macos.sh")
set(kUsageExitCode 2)  # ProjectZero --help: the usage message's exit code (src/app/main.cpp)
set(folder "${OUT}/ProjectZero")
set(contents "${folder}/ProjectZero.app/Contents")
set(release_args --release --allow-unreleased-version --symbols "${OUT}/symbols")
set(want_licenses Dear-ImGui-MIT.txt FXAA-NVIDIA-Falcor-BSD-3-Clause.txt
    Gekko-estimate-tables-Dolphin-GPL-2.0-or-later.txt MoltenVK-Apache-2.0.txt Project-Zero-GPL-2.0.txt
    SDL3-built-in-parts.txt SDL3-zlib.txt SMAA-MIT.txt Vulkan-Headers-Khronos-MIT.txt
    Vulkan-Memory-Allocator-MIT.txt pl_mpeg-MIT.txt volk-MIT.txt)

# Stops the test with a message.
function(fail what)
  message(FATAL_ERROR "package_macos_app: ${what}")
endfunction()

# Runs a command; stops the test unless it ends with exit code 0. Its output goes into <var>.
function(run var)
  execute_process(COMMAND ${ARGN} RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 120)
  if(NOT rc EQUAL 0)
    fail("\"${ARGN}\" ended with ${rc}:\n${out}${err}")
  endif()
  set(${var} "${out}" PARENT_SCOPE)
endfunction()

# Runs make_app_macos.sh <ARGN> <build> <dest>; stops the test unless it is refused with a message that matches
# <message_re>.
function(expect_refused what message_re dest)
  execute_process(COMMAND "${BASH}" "${script}" ${ARGN} "${BUILD}" "${dest}" RESULT_VARIABLE rc OUTPUT_VARIABLE out
                  ERROR_VARIABLE err TIMEOUT 120)
  if(rc EQUAL 0 OR NOT err MATCHES "${message_re}")
    fail("${what}: make_app_macos.sh ended with ${rc}, not refused with \"${message_re}\":\n${out}${err}")
  endif()
endfunction()

# Stops the test unless the folder <dir> holds exactly the names <ARGN>.
function(expect_names dir)
  file(GLOB names RELATIVE "${dir}" "${dir}/*")
  list(SORT names)
  set(want ${ARGN})
  list(SORT want)
  if(NOT names STREQUAL want)
    fail("${dir} holds \"${names}\", not \"${want}\"")
  endif()
endfunction()

# ---- the folder and the app -----------------------------------------------------------------------------------------
file(STRINGS "${BUILD}/CMakeCache.txt" version_line REGEX "^FZGX_VERSION_TEXT:")
string(REGEX REPLACE "^[^=]*=" "" version "${version_line}")
set(archive "${OUT}/ProjectZero-${version}-macos-arm64.zip")
run(out "${BASH}" "${script}" ${release_args} --zip "${archive}" "${BUILD}" "${folder}")
message(STATUS "${out}")
expect_names("${folder}" HOW_TO_PLAY.txt ProjectZero.app licenses)
expect_names("${contents}" Frameworks Info.plist MacOS Resources _CodeSignature)
expect_names("${contents}/MacOS" ProjectZero)
expect_names("${contents}/Frameworks" libMoltenVK.dylib libSDL3.0.dylib)
expect_names("${contents}/Resources" ProjectZero.icns licenses)
foreach(dir "${folder}/licenses" "${contents}/Resources/licenses")
  expect_names("${dir}" ${want_licenses})
  foreach(f IN LISTS want_licenses)
    file(SIZE "${dir}/${f}" size)
    if(size EQUAL 0)
      fail("${dir}/${f} is empty")
    endif()
  endforeach()
endforeach()
file(SHA256 "${folder}/HOW_TO_PLAY.txt" got)
file(SHA256 "${SOURCE}/tools/package/HOW_TO_PLAY_MACOS.txt" want)
if(NOT got STREQUAL want)
  fail("HOW_TO_PLAY.txt is not tools/package/HOW_TO_PLAY_MACOS.txt")
endif()
file(GLOB symbol_ids RELATIVE "${OUT}/symbols" "${OUT}/symbols/*")
list(LENGTH symbol_ids symbol_count)
if(NOT symbol_count EQUAL 1)
  fail("symbols/ holds \"${symbol_ids}\", not one build id")
endif()
expect_names("${OUT}/symbols/${symbol_ids}" ProjectZero version.txt)

# every program file is for Apple Silicon only and names no user's folder of the build machine
foreach(f MacOS/ProjectZero Frameworks/libMoltenVK.dylib Frameworks/libSDL3.0.dylib)
  run(archs lipo -archs "${contents}/${f}")
  if(NOT archs MATCHES "^arm64 *\n$")
    fail("${f} is for \"${archs}\", not arm64 alone")
  endif()
  run(texts strings -a "${contents}/${f}")
  if(texts MATCHES "(/Users/[^\n]*)")
    fail("${f} names a folder of the build machine: ${CMAKE_MATCH_1}")
  endif()
endforeach()
run(out plutil -lint "${contents}/Info.plist")

# ---- the app from the archive, in another folder ----------------------------------------------------------------------
set(moved "${OUT}/moved here")
file(MAKE_DIRECTORY "${moved}")
run(out ditto -x -k "${archive}" "${moved}")
expect_names("${moved}" ProjectZero)
set(app "${moved}/ProjectZero/ProjectZero.app")
run(out codesign --verify --deep --strict "${app}")
execute_process(COMMAND "${CMAKE_COMMAND}" -E env DYLD_PRINT_LIBRARIES=1 "${app}/Contents/MacOS/ProjectZero" --help
                WORKING_DIRECTORY "${OUT}" RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 30)
if(NOT rc EQUAL kUsageExitCode OR NOT out MATCHES "usage: ProjectZero")
  fail("the moved app's program --help gave exit ${rc} (${kUsageExitCode} expected) and no usage:\n${out}${err}")
endif()
string(FIND "${out}${err}" "${app}/Contents/Frameworks/libSDL3.0.dylib" at)
if(at LESS 0)
  fail("the moved app's program did not load its own SDL 3:\n${out}${err}")
endif()

# ---- refused ----------------------------------------------------------------------------------------------------------
expect_refused("a folder that is not empty" "is not an empty folder" "${folder}" ${release_args})
expect_refused("a .zip with another name" "must be called ProjectZero-" "${OUT}/second/ProjectZero" ${release_args}
               --zip "${OUT}/second/other.zip")
message(STATUS "package_macos_app: passed")
