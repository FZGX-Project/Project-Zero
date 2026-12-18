#!/bin/bash
# Makes a Linux folder to play from, or updates one (Linux x86-64, development: the Steam Deck first; the Windows
# folder is make_play_folder.sh). The folder holds the program ProjectZero, lib/libSDL3.so.0 (the program finds it
# there: its run path is $ORIGIN/lib, src/app/CMakeLists.txt), HOW_TO_PLAY.txt (HOW_TO_PLAY_LINUX.txt of this folder),
# restore-save-backup.sh (ProjectZero --restore-saves: puts an earlier version of a save back, docs/INPUT_AND_SAVES.md),
# ProjectZero.png (the game's icon: the 256 x 256 picture of src/app/ProjectZero.ico; the program's window shows it),
# add-to-menu.sh (this folder's add-to-menu.sh: puts the game into the desktop's application menu) and the folder
# licenses. It contains no game data: at the first start the program asks for the player's own disc
# image and extracts it into <folder>/data; it makes <folder>/save for the saves and settings. The program needs the
# system's C and C++ libraries (glibc 2.39 or newer when built in Ubuntu 24.04, as tools/ci/setup_distrobox.sh does)
# and the graphics driver (Vulkan, or OpenGL 4.1).
# Two ways to use it, as make_play_folder.sh on Windows:
#   release: tools/package/make_play_folder_linux.sh --release --symbols DIR [--tar FILE] <build dir> <folder>
#     The folder of a release: <folder> must be missing or empty (a player's folder is never packaged), the program's
#     version text must be a release's ("x.y.z[-rcN] <commit> <date>": not "-dirty" nor "nogit") and the build must
#     have been configured from this script's own source tree, so that the player's text and the licence texts belong
#     to that program. --tar FILE also packs the folder into FILE (a .tar.gz with the top folder ProjectZero/, so
#     <folder> must be called ProjectZero; extracting it over an older folder replaces its program files and keeps its
#     data and saves; the files keep their permissions, owned by no user); a release candidate's FILE has its -rcN in
#     the name, a release's has none (ProjectZero-x.y.z-linux-x86_64.tar.gz).
#   update: tools/package/make_play_folder_linux.sh [--symbols DIR] <build dir> <folder>
#     An existing folder keeps its data, saves and settings (data/, save/); its program files are replaced.
# --allow-unreleased-version (tests only): --release accepts a version text that is not a release's, with a warning.
#
# Symbols for crash reports (docs/DIAGNOSTICS.md "Reading a crash report"): the folder's copy of ProjectZero loses its
# debug information (DWARF) but keeps its symbol table, so crash and hang reports name the functions of their stacks
# themselves. The build's full program is kept by its GNU build id (as crash.txt names it): with --symbols DIR as
# DIR/<build id>/ProjectZero plus version.txt (which build it was), an archive outside the folder; without it in the
# folder itself, <folder>/symbols/<build id>/. Nothing in a symbols folder is ever removed or replaced.
#
# Licences: the folder "licenses" (made again every time) gets the same texts as the Windows folder's but the
# MinGW-w64 runtime's (not in the Linux program). Before a Linux release, SDL3-built-in-parts.txt is checked against
# the parts SDL 3 builds in on Linux (docs/BUILDING.md "Linux").
#
# The tools: strip (--strip-debug), readelf and strings from the system (binutils), or the variables STRIP, READELF and
# STRINGS name others (llvm-strip, llvm-readelf, llvm-strings).
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
src="$here/../.."
exe="ProjectZero"
sdl_lib="libSDL3.so.0"

# Prints the comment block at the top of this file.
usage() {
  sed -n '2,/^set -euo pipefail$/{/^set -euo/!s/^# \{0,1\}//p}' "$0"
}
# Stops the script with a message.
fail() {
  echo "make_play_folder_linux: $*" >&2
  exit 1
}
# Stops the script when the file $1 (what $2 names) is missing.
need() {
  [ -f "$1" ] || fail "missing $1 ($2)"
}
# Prints the absolute path of $1 without "." and symbolic links (the path need not exist).
canon() {
  local dir="$1" rest=""
  while [ ! -d "$dir" ]; do
    rest="/$(basename "$dir")$rest"
    dir="$(dirname "$dir")"
  done
  printf '%s%s\n' "$(cd "$dir" && pwd -P)" "$rest" | sed 's|//*|/|g; s|/$||'
}
# Prints the program named by the variable's value $2, else the program $1 on PATH.
find_tool() {
  local tool="${2:-$1}"
  command -v "$tool" >/dev/null 2>&1 || fail "$tool not found (binutils, or name another in the environment)"
  command -v "$tool"
}

release=0
symbols_dir=""
tarball=""
allow_unreleased=0
args=()
while [ $# -gt 0 ]; do
  case "$1" in
    --release) release=1 ;;
    --symbols) [ $# -ge 2 ] || fail "--symbols needs a folder"; symbols_dir="$2"; shift ;;
    --tar) [ $# -ge 2 ] || fail "--tar needs a file name"; tarball="$2"; shift ;;
    --allow-unreleased-version) allow_unreleased=1 ;;
    -h | --help) usage; exit 0 ;;
    -*) fail "unknown option $1 (--help lists them)" ;;
    *) args+=("$1") ;;
  esac
  shift
done
[ ${#args[@]} = 2 ] || fail "give <build dir> <output folder> (--help)"
build="${args[0]}"
out="${args[1]}"
if [ "$release" = 1 ]; then
  [ -n "$symbols_dir" ] || fail "--release needs --symbols DIR (the archive of the full programs by build id)"
else
  [ -z "$tarball" ] || fail "--tar needs --release"
  [ "$allow_unreleased" = 0 ] || fail "--allow-unreleased-version needs --release"
fi

# ---- checks: nothing is written before all of them have passed ----------------------------------------------------

app="$build/src/app"
need "$app/$exe" "the program: build first, cmake --build $build"
need "$app/lib/$sdl_lib" "SDL 3, which the build copies next to the program"
need "$build/CMakeCache.txt" "not a build folder"
need "$here/add-to-menu.sh" "the menu entry's script"
[ ! -e "$out" ] || [ -d "$out" ] || fail "$out is not a folder"
strip_tool="$(find_tool strip "${STRIP:-}")"
readelf_tool="$(find_tool readelf "${READELF:-}")"
strings_tool="$(find_tool strings "${STRINGS:-}")"
# Prints a value of the build's CMake cache.
cache_value() {
  sed -n "s/^$1:[A-Z]*=//p" "$build/CMakeCache.txt" | head -1 || true
}

# the program's run path finds SDL in lib/ next to it, and names no folder of the build machine
runpath="$("$readelf_tool" -d "$app/$exe" | sed -n 's/.*(RUNPATH).*\[\(.*\)\]/\1/p')"
[ "$runpath" = '$ORIGIN/lib' ] || fail "$app/$exe's run path is \"$runpath\", not \$ORIGIN/lib (src/app/CMakeLists.txt)"
# the version text of the program (src/app/version.cmake: "<x.y.z>[-rcN] <commit>[-dirty.<hash>] <date>")
version="$("$strings_tool" "$app/$exe" |
  grep -m1 -E '^[0-9]+\.[0-9]+\.[0-9]+(-rc[0-9]+)? [^ ]+ [0-9]{4}-[0-9]{2}-[0-9]{2}$' || true)"
[ -n "$version" ] || fail "no version text (x.y.z <commit> <date>) found in $app/$exe"
# (git's short hash has 7 digits, or more when 7 are not unique in the repository; up to 64 with SHA-256 commits)
if ! printf '%s\n' "$version" |
  grep -qE '^[0-9]+\.[0-9]+\.[0-9]+(-rc[0-9]+)? [0-9a-f]{7,64} [0-9]{4}-[0-9]{2}-[0-9]{2}$'; then
  if [ "$release" = 1 ] && [ "$allow_unreleased" = 0 ]; then
    fail "the program's version text \"$version\" is not a release version (x.y.z <commit> <date>: built from a" \
      "committed tree with git); build the release from a clean checkout"
  fi
  [ "$release" = 0 ] || echo "make_play_folder_linux: warning: the version text \"$version\" is not a release's" >&2
fi

# a release: the build of this very source tree, into a new or empty folder, and the archive's name fits the version
if [ "$release" = 1 ]; then
  home="$(cache_value CMAKE_HOME_DIRECTORY)"
  [ -n "$home" ] && [ "$(canon "$home")" = "$(canon "$src")" ] ||
    fail "the build $build was configured from ${home:-an unknown source tree}, not from this script's source tree" \
      "$(cd "$src" && pwd) (a release folder's texts and licences must belong to its program)"
  if [ -e "$out" ]; then
    [ -d "$out" ] || fail "$out is not a folder"
    [ -z "$(ls -A "$out")" ] || fail "$out is not empty: a release folder is made in a new or empty folder (a" \
      "player's folder, with its data and saves, is updated without --release)"
  fi
fi
tar_abs=""
if [ -n "$tarball" ]; then
  [ "$(basename "$out")" = "ProjectZero" ] ||
    fail "--tar: the folder must be called ProjectZero (the archive's top folder), not $(basename "$out")"
  case "$tarball" in *.tar.gz) ;; *) fail "--tar: $tarball does not end with .tar.gz" ;; esac
  rc_suffix="$(printf '%s\n' "$version" | sed -n 's/^[0-9]*\.[0-9]*\.[0-9]*\(-rc[0-9]*\) .*/\1/p')"
  tar_name="$(basename "$tarball")"
  if [ -n "$rc_suffix" ]; then
    printf '%s\n' "$tar_name" | grep -qE -- "${rc_suffix}([^0-9]|$)" ||
      fail "--tar: the program is the release candidate \"$version\": the archive's name must have \"$rc_suffix\"" \
        "in it (e.g. ProjectZero-x.y.z$rc_suffix-linux-x86_64.tar.gz), not $tar_name"
  else
    ! printf '%s\n' "$tar_name" | grep -qiE -- '-rc[0-9]' ||
      fail "--tar: the program is a release (\"$version\"): the archive's name must not have -rcN in it ($tar_name)"
  fi
  tar_abs="$(canon "$tarball")"
  case "$tar_abs/" in "$(canon "$out")"/*) fail "--tar: $tarball is inside the folder it packs" ;; esac
  [ ! -e "$tar_abs" ] || fail "--tar: $tarball exists already (give a new name)"
fi
# the icon: the 256 x 256 picture of the Windows icon file (tools/package/make_icon.ps1 writes every size as a PNG). An
# .ico entry: 16 bytes from byte 6 on, the width at +0 (0 means 256), the picture's size at +8 and its offset at +12.
icon_file="$src/src/app/ProjectZero.ico"
need "$icon_file" "the program's icon"
# Prints the unsigned little-endian number of $2 bytes at byte $1 of the icon file.
icon_number() {
  od -An -tu"$2" -j"$1" -N"$2" "$icon_file" | tr -d ' '
}
# Prints $2 bytes of the icon file from byte $1 on.
icon_bytes() {
  dd if="$icon_file" iflag=skip_bytes,count_bytes skip="$1" count="$2" bs=64K status=none
}
icon_size=""
icon_offset=""
for ((i = 0; i < $(icon_number 4 2); i++)); do
  if [ "$(icon_number $((6 + 16 * i)) 1)" = 0 ]; then
    icon_size="$(icon_number $((6 + 16 * i + 8)) 4)"
    icon_offset="$(icon_number $((6 + 16 * i + 12)) 4)"
  fi
done
[ -n "$icon_size" ] || fail "$icon_file has no 256 x 256 picture (tools/package/make_icon.ps1)"
[ "$(icon_bytes $((icon_offset + 1)) 3)" = PNG ] ||
  fail "$icon_file: its 256 x 256 picture is not a PNG (tools/package/make_icon.ps1)"
# the GNU build id (-Wl,--build-id=sha1, CMakeLists.txt)
id="$("$readelf_tool" -n "$app/$exe" | sed -n 's/^ *Build ID: \([0-9a-f]*\)$/\1/p' | head -1)"
[ -n "$id" ] || fail "no GNU build id in $app/$exe"

# the archive of full programs, outside the folder: a build id already there must hold this very program
if [ -n "$symbols_dir" ]; then
  case "$(canon "$symbols_dir")/" in
    "$(canon "$out")"/*) fail "--symbols: $symbols_dir is the folder $out or inside it" ;;
  esac
  if [ -e "$symbols_dir/$id" ]; then
    cmp -s "$symbols_dir/$id/$exe" "$app/$exe" ||
      fail "--symbols: $symbols_dir/$id holds another program than $app/$exe (nothing in the archive is replaced)"
  fi
fi

# the licence texts' sources
tp="$src/third_party"
need "$src/LICENSE" "the program's licence"
need "$here/HOW_TO_PLAY_LINUX.txt" "the player's text"
need "$here/SDL3-built-in-parts.txt" "the notices of the code from other projects inside SDL 3"
for f in imgui/LICENSE.txt volk/LICENSE.md vma/vk_mem_alloc.h pl_mpeg/LICENSE gekko_estimates/gekko_estimates.h \
  fxaa/fxaa.glsl fxaa/LICENSE.md smaa/LICENSE.txt; do
  need "$tp/$f" "a licence text of third_party"
done
sdl_dir="$(cache_value SDL3_DIR)"  # <package>/lib/cmake/SDL3
sdl_license="$sdl_dir/../../../share/licenses/SDL3/LICENSE.txt"
need "$sdl_license" "SDL 3's licence (SDL3_DIR of $build/CMakeCache.txt)"
vulkan_core="$(cache_value Vulkan_INCLUDE_DIR)/vulkan/vulkan_core.h"
need "$vulkan_core" "the Vulkan headers the build used (Vulkan_INCLUDE_DIR of $build/CMakeCache.txt)"
glcorearb="/usr/include/GL/glcorearb.h"
khrplatform="/usr/include/KHR/khrplatform.h"
need "$glcorearb" "the OpenGL header of the build (mesa-common-dev)"
need "$khrplatform" "the Khronos platform header of the build (libegl-dev)"
# Prints the notice block at the top of the C header $1: from its "Copyright" line to the end of the comment.
header_notice() {
  awk '/Copyright/ { on = 1 } on { sub(/^\*\* ?/, ""); if ($0 ~ /\*\/$/) exit; print }' "$1"
}
vulkan_notice="$(header_notice "$vulkan_core")"
vulkan_copyright="$(printf '%s\n' "$vulkan_notice" | grep -m1 '^Copyright' || true)"
[ -n "$vulkan_copyright" ] || fail "$vulkan_core: no Khronos copyright line"

# ---- the folder -----------------------------------------------------------------------------------------------------

mkdir -p "$out/lib"
cp "$app/$exe" "$out/$exe"
cp "$app/lib/$sdl_lib" "$out/lib/$sdl_lib"
# the build keeps debug information for development; the play copy keeps only the symbol table (function names)
"$strip_tool" --strip-debug "$out/$exe"
# Writes the full program of this version and its version.txt into the folder $1.
write_symbols() {
  mkdir -p "$1"
  { echo "build id $id"; echo "$version"; echo "copied $(date '+%Y-%m-%d %H:%M:%S') from $app"; } >"$1/version.txt"
  cp "$app/$exe" "$1/$exe"
}
if [ -n "$symbols_dir" ]; then
  [ -e "$symbols_dir/$id" ] || write_symbols "$symbols_dir/$id"
  symbols_note="the full program in $symbols_dir/$id"
else
  [ -e "$out/symbols/$id" ] || write_symbols "$out/symbols/$id"
  symbols_note="symbols/$id"
fi
cp "$here/HOW_TO_PLAY_LINUX.txt" "$out/HOW_TO_PLAY.txt"
# the licence texts (the same as the Windows folder's, without the MinGW-w64 runtime's)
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
  sed -n '/^Permission is hereby granted/,$p' "$tp/volk/LICENSE.md"; } >"$lic/Vulkan-Headers-Khronos-MIT.txt"
# the OpenGL headers of the build: glcorearb.h's notice, then that of khrplatform.h, which it includes
{ echo "The OpenGL API header glcorearb.h, used for the program's OpenGL names and constants. Its notice:"
  echo
  header_notice "$glcorearb"
  echo
  echo "The Khronos platform header khrplatform.h, which glcorearb.h includes. Its notice:"
  echo
  header_notice "$khrplatform"; } >"$lic/OpenGL-header-glcorearb-Khronos-MIT.txt"
cp "$tp/pl_mpeg/LICENSE" "$lic/pl_mpeg-MIT.txt"
{ echo "The GameCube CPU estimate tables in ProjectZero (third_party/gekko_estimates of the source), from the"
  echo "Dolphin emulator, under the GPL-2.0 of the program (Project-Zero-GPL-2.0.txt). Their notice:"
  echo
  sed -n '1,/^ \*\/$/p' "$tp/gekko_estimates/gekko_estimates.h"
} >"$lic/Gekko-estimate-tables-Dolphin-GPL-2.0-or-later.txt"
# FXAA: NVIDIA's notice as fxaa.glsl (the code compiled in) carries it, then Falcor's licence file
{ awk '{ print } /\*\/$/ { exit }' "$tp/fxaa/fxaa.glsl"
  echo
  echo "NVIDIA Falcor 4.4's LICENSE.md (FXAA.slang, which fxaa.glsl is ported from, is part of Falcor):"
  echo
  cat "$tp/fxaa/LICENSE.md"; } >"$lic/FXAA-NVIDIA-Falcor-BSD-3-Clause.txt"
cp "$tp/smaa/LICENSE.txt" "$lic/SMAA-MIT.txt"
# a starter for restoring save backups (from a terminal or the file manager's "Run in Konsole")
printf '%s\n' '#!/bin/sh' \
  '# Puts an earlier version of a save back from save/backups (Project Zero must be closed). See HOW_TO_PLAY.txt.' \
  'exec "$(dirname "$0")/ProjectZero" --restore-saves' >"$out/restore-save-backup.sh"
icon_bytes "$icon_offset" "$icon_size" >"$out/ProjectZero.png"
cp "$here/add-to-menu.sh" "$out/add-to-menu.sh"
chmod +x "$out/$exe" "$out/restore-save-backup.sh" "$out/add-to-menu.sh"
echo "play folder ready: $out ($version, $(du -sh "$out/$exe" | cut -f1) program, build id $id, $symbols_note)"
# the release's archive: the folder in name order, owned by no user (root's ids), with its permissions
if [ -n "$tarball" ]; then
  mkdir -p "$(dirname "$tar_abs")"
  (cd "$out/.." && tar --sort=name --owner=0 --group=0 --numeric-owner -czf "$tar_abs" ProjectZero)
  echo "archive ready: $tarball (top folder ProjectZero)"
fi
