#!/bin/bash
# Makes a folder to play from, or updates one. The folder holds the program ProjectZero.exe, SDL3.dll, HOW_TO_PLAY.txt,
# "Restore a save backup.bat" (ProjectZero --restore-saves --console: puts an earlier version of a save back,
# docs/INPUT_AND_SAVES.md; --console shows the program's messages in the batch file's window) and the folder licenses.
# It contains no game data: at the first start the launcher (docs/SETTINGS.md) asks for the player's own disc image and
# extracts it into <folder>/data; the program makes <folder>/save for the saves and settings. Everything else the
# program needs is inside ProjectZero.exe (Dear ImGui and its fonts, the shaders); Vulkan and OpenGL come with the
# graphics driver, the C runtime with Windows.
#
# Two ways to use it:
#   release: tools/package/make_play_folder.sh --release --symbols DIR [--zip FILE] <build dir> <folder>
#     The folder of a release: <folder> must be missing or empty (a player's folder, with its data and saves, is never
#     packaged), the program's version text must be a release's ("x.y.z <commit> <date>", or "x.y.z-rcN <commit>
#     <date>" for a release candidate built with -DFZGX_VERSION_SUFFIX=-rcN: not a build of a tree with uncommitted
#     changes, "-dirty", and not one made without git, "nogit"; its commit has 7 or more hex digits), and the build must
#     have been configured from this script's own source tree (CMAKE_HOME_DIRECTORY of its CMakeCache.txt), so that the
#     player's text and the licence texts belong to that program. --zip FILE also packs the folder into FILE with the
#     top folder ProjectZero\ (so <folder> must be called ProjectZero; unzipping over an older folder replaces its
#     program files and keeps its data and saves); a release candidate's FILE has its -rcN in the name, a release's has
#     none.
#   update: tools/package/make_play_folder.sh [--symbols DIR] [<build dir>] <folder>
#     An existing folder (or a new one) gets the program files of the build; its data, saves and settings stay (data/,
#     save/ with settings.ini, input.ini, memcard.ini). The program file of the versions before 0.1.9, fzgx.exe, is
#     removed (nothing else: data/, save/ and the symbols folders of older versions stay). The build dir defaults to
#     build/windows-clang.
# Every file the folder needs is checked before anything is written: a missing tool or licence text stops the script.
#
# Symbols for crash reports (docs/DIAGNOSTICS.md "Reading a crash report"): the folder's copy of ProjectZero.exe loses
# its debug information (DWARF) but keeps its symbol table, so crash and hang reports name the functions of their
# stacks themselves. The build's full program (with the source lines) is kept by its build id (the program's CodeView
# GUID and age, as crash.txt and lldb show it): with --symbols DIR as DIR/<build id>/ProjectZero.exe plus version.txt
# (which build it was), an archive outside the folder; the script never removes or replaces anything in DIR (a build id
# that is already there must hold the same program and its version.txt, or the script stops; a new entry is written into
# DIR/.partial-<build id>-<number> first and renamed to DIR/<build id> when it is whole, so a run that is cut never
# leaves half an entry under a build id). DIR must lie outside <folder>. Without --symbols (update only) it goes into
# the folder itself, <folder>/symbols/<build id>/; the script never removes a symbols folder (the ones of versions no
# longer needed are deleted by hand).
#
# Licences: the folder "licenses" (made again every time, so files of older versions go away) gets the program's own
# licence (LICENSE, GPL-2.0) and one file for each row of src/app/ui/licenses_table.h, the licence texts and copyright
# notices of the code from other projects in ProjectZero.exe and SDL3.dll that their licences ask to give with copies of
# the program (third_party/README.md, docs/CREDITS.md): SDL 3 (zlib), the code from other projects that SDL 3 builds
# into SDL3.dll (HIDAPI and yuv2rgb, BSD-3-Clause; the Khronos and Direct3D 12 headers, Apache-2.0 and MIT: the notices
# of SDL 3.4.18's source, kept in tools/package/SDL3-built-in-parts.txt and copied byte for byte), Dear ImGui and its
# fonts (MIT), volk (MIT), Vulkan Memory Allocator (MIT, the notice in vk_mem_alloc.h), the Vulkan headers (Khronos,
# Apache-2.0 OR MIT: the MIT text with their notice), the OpenGL headers glcorearb.h and khrplatform.h (Khronos,
# MIT-style; the notices of the copies the build used), pl_mpeg (MIT), the GameCube CPU estimate tables from Dolphin
# (GPL-2.0-or-later, the notice in gekko_estimates.h), FXAA (BSD-3-Clause: NVIDIA's notice at the top of fxaa.glsl, then
# Falcor's LICENSE.md), SMAA (MIT; its licence does not ask for it in programs, it is there anyway) and the MinGW-w64
# runtime that the compiler links into both programs (its own COPYING.MinGW-w64-runtime.txt, byte for byte). The texts
# of SDL, the Khronos headers and the MinGW-w64 runtime come from the SDL 3 package, the Vulkan SDK and the compiler the
# build used (its CMakeCache.txt). tools/package/check_play_folder.py checks a folder against the table.
#
# The tools: llvm-strip, llvm-readobj and llvm-strings from the build's compiler folder (then PATH; the variables
# LLVM_STRIP, LLVM_READOBJ, LLVM_STRINGS name others), cmake for --zip from the build's cache (then PATH). So it runs
# from a plain Git Bash too.
#
# --allow-unreleased-version (tests only): --release accepts a version text that is not a release's, with a warning.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
exe="ProjectZero.exe"

usage() {
  sed -n '2,/^set -euo pipefail$/{/^set -euo/!s/^# \{0,1\}//p}' "$0"
}
fail() {
  echo "make_play_folder: $*" >&2
  exit 1
}
# an absolute path without "." and symbolic links, in lower case (Windows' paths: for comparing two of them); the path
# need not exist (its missing part is kept as given)
canon() {
  local dir="$1" rest=""
  while [ ! -d "$dir" ]; do
    rest="/$(basename "$dir")$rest"
    dir="$(dirname "$dir")"
  done
  printf '%s%s\n' "$(cd "$dir" && pwd -P)" "$rest" | sed 's|//*|/|g; s|/$||' | tr 'A-Z' 'a-z'
}

release=0
symbols_dir=""
zip=""
allow_unreleased=0
args=()
while [ $# -gt 0 ]; do
  case "$1" in
    --release) release=1 ;;
    --symbols) [ $# -ge 2 ] || fail "--symbols needs a folder"; symbols_dir="$2"; shift ;;
    --zip) [ $# -ge 2 ] || fail "--zip needs a file name"; zip="$2"; shift ;;
    --allow-unreleased-version) allow_unreleased=1 ;;
    -h | --help) usage; exit 0 ;;
    -*) fail "unknown option $1 (--help lists them)" ;;
    *) args+=("$1") ;;
  esac
  shift
done
case ${#args[@]} in
  1) build="build/windows-clang"; out="${args[0]}" ;;
  2) build="${args[0]}"; out="${args[1]}" ;;
  *) fail "give [build dir] <output folder> (--help)" ;;
esac
if [ "$release" = 1 ]; then
  [ ${#args[@]} = 2 ] || fail "--release needs the build dir and the output folder"
  [ -n "$symbols_dir" ] || fail "--release needs --symbols DIR (the archive of the full programs by build id)"
else
  [ -z "$zip" ] || fail "--zip needs --release"
  [ "$allow_unreleased" = 0 ] || fail "--allow-unreleased-version needs --release"
fi

# ---- checks: nothing is written before all of them have passed ----------------------------------------------------

app="$build/src/app"
for f in "$exe" SDL3.dll; do
  [ -f "$app/$f" ] || fail "missing $app/$f (build first: cmake --build $build)"
done
[ -f "$build/CMakeCache.txt" ] || fail "missing $build/CMakeCache.txt (not a build folder)"
# a value of the build's CMake cache (the SDL 3 package, the compiler, the Vulkan headers, cmake)
cache_value() { sed -n "s/^$1:[A-Z]*=//p" "$build/CMakeCache.txt" | head -1 || true; }

# the source tree the build was configured from: the player's text and the licence texts come from this script's own
# tree, so a release folder is made only from a build of that very tree
src="$here/../.."
home="$(cache_value CMAKE_HOME_DIRECTORY)"
if [ -z "$home" ] || [ "$(canon "$home")" != "$(canon "$src")" ]; then
  if [ "$release" = 1 ]; then
    fail "the build $build was configured from ${home:-an unknown source tree}, not from this script's source tree" \
      "$(cd "$src" && pwd) (a release folder's texts and licences must belong to its program: run the script of the" \
      "build's own checkout)"
  fi
  echo "make_play_folder: warning: the build $build was configured from ${home:-an unknown source tree}, not from" \
    "this script's source tree $(cd "$src" && pwd): HOW_TO_PLAY.txt and the licence texts come from this script's" \
    "tree" >&2
fi

# the compiler the build used: a build made with the CMake preset keeps only its name in the cache (clang++); CMake's
# compiler file has the full path then
cxx_name="$(cache_value CMAKE_CXX_COMPILER)"
cxx="$cxx_name"
case "$cxx" in
  */* | *\\*) ;;
  # (no compiler file: the glob stays as it is and sed fails; that is the message below, not the end of the script)
  *) cxx="$(sed -n 's/^set(CMAKE_CXX_COMPILER "\(.*\)")$/\1/p' "$build"/CMakeFiles/*/CMakeCXXCompiler.cmake 2>/dev/null |
       head -1 || true)" ;;
esac
[ -n "$cxx" ] || fail "the build's compiler is not in $build/CMakeCache.txt (only its name: ${cxx_name:-none}) nor in" \
  "$build/CMakeFiles/<CMake version>/CMakeCXXCompiler.cmake"
tools_dir="$(dirname "$cxx")"
toolchain="$tools_dir/.."

# a tool: the variable's program, the compiler folder's, PATH's
find_tool() {  # <name> <variable's value>
  if [ -n "$2" ]; then
    [ -x "$2" ] || command -v "$2" >/dev/null 2>&1 || fail "$1: $2 (from the environment) is not a program"
    printf '%s\n' "$2"
  elif [ -x "$tools_dir/$1.exe" ]; then
    printf '%s\n' "$tools_dir/$1.exe"
  elif [ -x "$tools_dir/$1" ]; then
    printf '%s\n' "$tools_dir/$1"
  elif command -v "$1" >/dev/null 2>&1; then
    command -v "$1"
  else
    fail "$1 not found (next to the build's compiler $cxx, or on PATH)"
  fi
}
strip_tool="$(find_tool llvm-strip "${LLVM_STRIP:-}")"
readobj_tool="$(find_tool llvm-readobj "${LLVM_READOBJ:-}")"
strings_tool="$(find_tool llvm-strings "${LLVM_STRINGS:-}")"

# the version text of the program (src/app/version.cmake: "<x.y.z>[-rcN] <commit>[-dirty.<hash>] <date>", -rcN for a
# release candidate, "nogit" without git)
version="$("$strings_tool" "$app/$exe" |
  grep -m1 -E '^[0-9]+\.[0-9]+\.[0-9]+(-rc[0-9]+)? [^ ]+ [0-9]{4}-[0-9]{2}-[0-9]{2}$' || true)"
[ -n "$version" ] || fail "no version text (x.y.z[-rcN] <commit> <date>) found in $app/$exe"
# (git's short hash has 7 digits, or more when 7 are not unique in the repository; up to 64 with SHA-256 commits)
if ! printf '%s\n' "$version" |
  grep -qE '^[0-9]+\.[0-9]+\.[0-9]+(-rc[0-9]+)? [0-9a-f]{7,64} [0-9]{4}-[0-9]{2}-[0-9]{2}$'; then
  if [ "$release" = 1 ] && [ "$allow_unreleased" = 0 ]; then
    fail "the program's version text \"$version\" is not a release version (x.y.z <commit> <date>: built from a" \
      "committed tree with git); build the release from a clean checkout"
  fi
  echo "make_play_folder: warning: the program's version text \"$version\" is not a release version" >&2
fi
# the zip of a release candidate names it ("ProjectZero-1.0.0-rc1-windows-x64.zip"); a release's zip has no -rc in its
# name, so a candidate's zip and a release's zip cannot be mixed up
if [ -n "$zip" ]; then
  rc_suffix="$(printf '%s\n' "$version" | sed -n 's/^[0-9]*\.[0-9]*\.[0-9]*\(-rc[0-9]*\) .*/\1/p')"
  zip_name="$(basename "$zip")"
  if [ -n "$rc_suffix" ]; then
    printf '%s\n' "$zip_name" | grep -qE -- "${rc_suffix}([^0-9]|$)" ||
      fail "--zip: the program is the release candidate \"$version\": the zip's name must have \"$rc_suffix\" in it" \
        "(e.g. ProjectZero-x.y.z$rc_suffix-windows-x64.zip), not $zip_name"
  else
    ! printf '%s\n' "$zip_name" | grep -qiE -- '-rc[0-9]' ||
      fail "--zip: the program is a release (\"$version\"): the zip's name must not have -rcN in it ($zip_name)"
  fi
fi

# the build id: the CodeView GUID and age of the program's debug directory
dir_info="$("$readobj_tool" --coff-debug-directory "$app/$exe" 2>/dev/null || true)"
guid="$(printf '%s\n' "$dir_info" | sed -n 's/.*PDBGUID: {\([0-9A-Fa-f-]*\)}.*/\1/p' | head -1 | tr -d '-' | tr 'a-f' 'A-F')"
age="$(printf '%s\n' "$dir_info" | sed -n 's/.*PDBAge: \([0-9]*\).*/\1/p' | head -1)"
[ -n "$guid" ] && [ -n "$age" ] || fail "no build id (CodeView entry) in $app/$exe"
id="$guid$(printf '%X' "$age")"

# the output folder
if [ "$release" = 1 ]; then
  if [ -e "$out" ]; then
    [ -d "$out" ] || fail "$out is not a folder"
    [ -z "$(ls -A "$out")" ] || fail "$out is not empty: a release folder is made in a new or empty folder (a" \
      "player's folder, with its data and saves, is updated without --release)"
  fi
else
  [ ! -e "$out" ] || [ -d "$out" ] || fail "$out is not a folder"
fi
zip_abs=""
if [ -n "$zip" ]; then
  [ "$(basename "$out")" = "ProjectZero" ] ||
    fail "--zip: the folder must be called ProjectZero (the zip's top folder is the folder's name), not $(basename "$out")"
  abs_path() { case "$1" in /* | [A-Za-z]:[\\/]*) printf '%s\n' "$1" ;; *) printf '%s\n' "$PWD/$1" ;; esac; }
  zip_abs="$(abs_path "$zip")"
  case "$(canon "$zip")/" in "$(canon "$out")"/*) fail "--zip: $zip is inside the folder it packs" ;; esac
  [ ! -e "$zip_abs" ] || fail "--zip: $zip exists already (give a new name)"
  cmake_tool="$(cache_value CMAKE_COMMAND)"
  [ -n "$cmake_tool" ] && [ -x "$cmake_tool" ] || cmake_tool="$(command -v cmake || true)"
  [ -n "$cmake_tool" ] || fail "--zip: cmake not found (CMAKE_COMMAND of $build/CMakeCache.txt, or on PATH)"
fi

# the archive of full programs, outside the folder: a build id already there must hold this very program, whole
archive_new=0
if [ -n "$symbols_dir" ]; then
  [ ! -e "$symbols_dir" ] || [ -d "$symbols_dir" ] || fail "--symbols: $symbols_dir is not a folder"
  case "$(canon "$symbols_dir")/" in
    "$(canon "$out")"/*)
      fail "--symbols: $symbols_dir is the folder $out or inside it (the archive of full programs is kept outside" \
        "the play folder; an update without --symbols keeps the full program in the folder's own symbols folder)" ;;
  esac
  if [ -e "$symbols_dir/$id" ]; then
    [ "$(head -1 "$symbols_dir/$id/version.txt" 2>/dev/null || true)" = "build id $id" ] ||
      fail "--symbols: $symbols_dir/$id is an incomplete entry (no version.txt naming the build id: an older run was" \
        "cut while writing it; nothing in the archive is replaced: check the entry and remove it by hand)"
    [ -f "$symbols_dir/$id/$exe" ] && cmp -s "$symbols_dir/$id/$exe" "$app/$exe" ||
      fail "--symbols: $symbols_dir/$id holds another program than $app/$exe for this build id (nothing in the" \
        "archive is replaced)"
  else
    archive_new=1
  fi
fi

# the licence texts' sources (src: this script's source tree, above)
tp="$src/third_party"
need() { [ -f "$1" ] || fail "missing $1 ($2)"; }
need "$src/LICENSE" "the program's licence"
need "$here/HOW_TO_PLAY.txt" "the player's text"
sdl_dir="$(cache_value SDL3_DIR)"  # <package>/lib/cmake/SDL3
sdl_license=""
for f in "$sdl_dir/../../../share/licenses/SDL3/LICENSE.txt" "${SDL3_ROOT:-}/share/licenses/SDL3/LICENSE.txt"; do
  if [ -f "$f" ]; then sdl_license="$f"; break; fi
done
[ -n "$sdl_license" ] || fail "SDL 3's LICENSE.txt not found (SDL3_DIR of $build/CMakeCache.txt: $sdl_dir)"
need "$here/SDL3-built-in-parts.txt" "the notices of the code from other projects inside SDL3.dll"
need "$tp/imgui/LICENSE.txt" "Dear ImGui"
need "$tp/volk/LICENSE.md" "volk"
need "$tp/vma/vk_mem_alloc.h" "Vulkan Memory Allocator"
need "$tp/pl_mpeg/LICENSE" "pl_mpeg"
need "$tp/gekko_estimates/gekko_estimates.h" "the GameCube CPU estimate tables"
need "$tp/fxaa/fxaa.glsl" "FXAA"
need "$tp/fxaa/LICENSE.md" "FXAA"
need "$tp/smaa/LICENSE.txt" "SMAA"
glcorearb="$toolchain/include/GL/glcorearb.h"
khrplatform="$toolchain/include/KHR/khrplatform.h"
need "$glcorearb" "the OpenGL header of the build's compiler"
need "$khrplatform" "the Khronos platform header of the build's compiler"
mingw_license="$toolchain/x86_64-w64-mingw32/share/mingw32/COPYING.MinGW-w64-runtime.txt"
need "$mingw_license" "the MinGW-w64 runtime's licence of the build's compiler"
vulkan_include="$(cache_value Vulkan_INCLUDE_DIR)"
vulkan_core="$vulkan_include/vulkan/vulkan_core.h"
need "$vulkan_core" "the Vulkan headers the build used (Vulkan_INCLUDE_DIR of $build/CMakeCache.txt)"
# a notice block at the top of a C header: from its "Copyright" line to the end of the comment, without the "** "
header_notice() { awk '/Copyright/ { on = 1 } on { sub(/^\*\* ?/, ""); if ($0 ~ /\*\/$/) exit; print }' "$1"; }
vulkan_notice="$(header_notice "$vulkan_core")"
vulkan_copyright="$(printf '%s\n' "$vulkan_notice" | grep -m1 '^Copyright' || true)"
printf '%s\n' "$vulkan_notice" | grep -q '^SPDX-License-Identifier: .*\bMIT\b' && [ -n "$vulkan_copyright" ] ||
  fail "$vulkan_core: no Khronos copyright line and SPDX line naming MIT (the licence file is the MIT text)"

# ---- the folder -----------------------------------------------------------------------------------------------------

mkdir -p "$out"
cp "$app/$exe" "$app/SDL3.dll" "$out/"
# the program file of the versions before 0.1.9 (the data, save and symbols folders stay)
if [ "$release" = 0 ] && [ -f "$out/fzgx.exe" ]; then
  rm -f "$out/fzgx.exe" && echo "removed the old program file $out/fzgx.exe"
fi
# the build keeps debug information for development; the play copy keeps only the symbol table (function names)
"$strip_tool" --strip-debug "$out/$exe"
# the full program of this version for reading crash reports (source lines, lldb with the minidump)
write_symbols() {  # <folder>
  mkdir -p "$1"
  { echo "build id $id"; echo "$version"; echo "copied $(date '+%Y-%m-%d %H:%M:%S') from $app"; } >"$1/version.txt"
  cp "$app/$exe" "$1/$exe"
}
if [ -n "$symbols_dir" ]; then
  if [ "$archive_new" = 1 ]; then
    # written beside it first and renamed when whole: a run cut meanwhile leaves no half entry under the build id
    # (only its .partial folder, which no later run reads)
    partial="$symbols_dir/.partial-$id-$$"
    write_symbols "$partial"
    mv -T "$partial" "$symbols_dir/$id"
    symbols_note="the full program in $symbols_dir/$id"
  else
    symbols_note="the full program was in $symbols_dir/$id already"
  fi
else
  # the folder's own symbols (nothing in it is ever removed: the symbols of older versions stay)
  write_symbols "$out/symbols/$id"
  symbols_note="symbols/$id"
fi
# the player's text with Windows' line ends (Notepad of every Windows shows it as it is)
sed 's/\r$//; s/$/\r/' "$here/HOW_TO_PLAY.txt" >"$out/HOW_TO_PLAY.txt"
# the licence texts (see the top of this file; the folder is made again, so names of older versions go away)
lic="$out/licenses"
rm -rf "$lic"
mkdir -p "$lic"
cp "$src/LICENSE" "$lic/Project-Zero-GPL-2.0.txt"
cp "$sdl_license" "$lic/SDL3-zlib.txt"
cp "$here/SDL3-built-in-parts.txt" "$lic/SDL3-built-in-parts.txt"
{ cat "$tp/imgui/LICENSE.txt"
  echo
  echo "The font compiled into Dear ImGui and used by the program: ProggyForever"
  echo "(https://github.com/ocornut/proggyforever), \"MIT license / Copyright (c) 2026 Disco Hello, Copyright (c)"
  echo "2019,2023 Tristan Grimmer\" (imgui_draw.cpp), under the terms of the MIT License above."
  echo
  echo "The bitmap font also compiled into Dear ImGui (in the program, not used by its UI): ProggyClean"
  echo "(https://github.com/bluescan/proggyfonts), \"MIT License / Copyright (c) 2004, 2005 Tristan Grimmer\""
  echo "(imgui_draw.cpp), under the terms of the MIT License above."; } >"$lic/Dear-ImGui-MIT.txt"
cp "$tp/volk/LICENSE.md" "$lic/volk-MIT.txt"
# the comment block at the top of vk_mem_alloc.h (from its second line up to the first empty line), without its "//"
sed -n '2,/^$/{/^$/!p}' "$tp/vma/vk_mem_alloc.h" | sed 's|^// \{0,1\}||' >"$lic/Vulkan-Memory-Allocator-MIT.txt"
# the Vulkan headers: their notice (Apache-2.0 OR MIT), then the MIT License with their copyright line
{ echo "The Vulkan headers (vulkan_core.h and the other headers of the Vulkan SDK the program was built with), used by"
  echo "the program's Vulkan renderer, volk and Vulkan Memory Allocator. Their notice:"
  echo
  printf '%s\n' "$vulkan_notice"
  echo
  echo "Of the two licences, the program uses them under the MIT License:"
  echo
  printf '%s\n' "$vulkan_copyright"
  echo
  echo "Permission is hereby granted, free of charge, to any person obtaining a copy"
  echo "of this software and associated documentation files (the \"Software\"), to deal"
  echo "in the Software without restriction, including without limitation the rights"
  echo "to use, copy, modify, merge, publish, distribute, sublicense, and/or sell"
  echo "copies of the Software, and to permit persons to whom the Software is"
  echo "furnished to do so, subject to the following conditions:"
  echo
  echo "The above copyright notice and this permission notice shall be included in all"
  echo "copies or substantial portions of the Software."
  echo
  echo "THE SOFTWARE IS PROVIDED \"AS IS\", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR"
  echo "IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,"
  echo "FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE"
  echo "AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER"
  echo "LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,"
  echo "OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE"
  echo "SOFTWARE."; } >"$lic/Vulkan-Headers-Khronos-MIT.txt"
# the OpenGL headers of the build's compiler: glcorearb.h's notice, then that of khrplatform.h, which it includes
{ echo "The OpenGL API header glcorearb.h, used for the program's OpenGL names and constants. Its notice:"
  echo
  header_notice "$glcorearb"
  echo
  echo "The Khronos platform header khrplatform.h, which glcorearb.h includes. Its notice:"
  echo
  header_notice "$khrplatform"; } >"$lic/OpenGL-header-glcorearb-Khronos-MIT.txt"
cp "$tp/pl_mpeg/LICENSE" "$lic/pl_mpeg-MIT.txt"
{ echo "The GameCube CPU estimate tables in ProjectZero.exe (third_party/gekko_estimates of the source), from the"
  echo "Dolphin emulator, under the GPL-2.0 of the program (Project-Zero-GPL-2.0.txt). Their notice:"
  echo
  sed -n '1,/^ \*\/$/p' "$tp/gekko_estimates/gekko_estimates.h"; } >"$lic/Gekko-estimate-tables-Dolphin-GPL-2.0-or-later.txt"
# FXAA: NVIDIA's notice as fxaa.glsl (the code compiled in) carries it, then Falcor's licence file
{ awk '{ print } /\*\/$/ { exit }' "$tp/fxaa/fxaa.glsl"
  echo
  echo "NVIDIA Falcor 4.4's LICENSE.md (FXAA.slang, which fxaa.glsl is ported from, is part of Falcor):"
  echo
  cat "$tp/fxaa/LICENSE.md"; } >"$lic/FXAA-NVIDIA-Falcor-BSD-3-Clause.txt"
cp "$tp/smaa/LICENSE.txt" "$lic/SMAA-MIT.txt"
# the MinGW-w64 runtime (in ProjectZero.exe and SDL3.dll): its licence file asks for its notices with the programs
cp "$mingw_license" "$lic/MinGW-w64-runtime.txt"
# a double-click starter for restoring save backups (Windows batch file: CRLF line ends); --console: the program's
# messages show in the batch file's own window (the program has no text window of its own)
printf '%s\r\n' '@echo off' \
  'rem Puts an earlier version of a save back from save\backups (Project Zero must be closed). See HOW_TO_PLAY.txt.' \
  'rem --console: the program writes its messages into this window.' \
  '"%~dp0ProjectZero.exe" --restore-saves --console' \
  'if errorlevel 1 pause' >"$out/Restore a save backup.bat"
echo "play folder ready: $out ($version, $(du -sh "$out/$exe" | cut -f1) program, build id $id, $symbols_note)"
if [ -n "$zip" ]; then
  mkdir -p "$(dirname "$zip_abs")"
  (cd "$out/.." && "$cmake_tool" -E tar cf "$zip_abs" --format=zip ProjectZero)
  echo "zip ready: $zip (top folder ProjectZero)"
fi
