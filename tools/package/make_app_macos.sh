#!/bin/bash
# Makes the macOS app to play from (macOS on Apple Silicon; the Windows and Linux folders are make_play_folder.sh and
# make_play_folder_linux.sh):
#   tools/package/make_app_macos.sh --symbols DIR [--release [--zip FILE]] <build dir> <folder>
# <folder> (missing or empty) gets ProjectZero.app, HOW_TO_PLAY.txt (HOW_TO_PLAY_MACOS.txt of this folder) and the
# folder licenses. The app holds the program, SDL 3 and MoltenVK (Contents/Frameworks, the program's run path:
# src/app/CMakeLists.txt) and the icon. It contains no game data: at the first start the program asks for the player's
# own disc image; it keeps the game data and the saves in ~/Library/Application Support/Project Zero (src/app/main.cpp
# player_folder).
#   --release   the program's version text must be a release's ("x.y.z[-rcN] <commit> <date>": not "-dirty" nor
#               "nogit") and the build must have been configured from this script's own source tree.
#   --zip FILE  also packs the folder, which must be called ProjectZero, into FILE
#               (ProjectZero-x.y.z[-rcN]-macos-arm64.zip).
#   --allow-unreleased-version   (tests only) --release accepts a version text that is not a release's.
#
# Symbols for crash reports (docs/DIAGNOSTICS.md "Reading a crash report"): the app's program loses its debug
# information but keeps its symbol table, so reports name the functions of their stacks themselves. The build's full
# program goes to DIR/<build id>/ProjectZero with version.txt; nothing in DIR is ever removed or replaced.
#
# The app is signed ad hoc (Apple Silicon runs no unsigned program) and not notarized, which needs a paid Apple
# developer account: macOS asks the player to allow it at the first start (HOW_TO_PLAY.txt "First start").
#
# The tools are macOS' own and the command line tools': codesign, ditto, iconutil, lipo, otool, strings, strip.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
src="$(cd "$here/../.." && pwd)"
exe="ProjectZero"
app_id="io.github.FZGX-Project.ProjectZero"  # (src/app/main.cpp kMacAppId)
libs="libSDL3.0.dylib libMoltenVK.dylib"
version_re='^[0-9]+\.[0-9]+\.[0-9]+(-rc[0-9]+)?'

# Prints the comment block at the top of this file.
usage() {
  sed -n '2,/^set -euo pipefail$/{/^set -euo/!s/^# \{0,1\}//p;}' "$0"
}
# Stops the script with a message.
fail() {
  echo "make_app_macos: $*" >&2
  exit 1
}
# Stops the script when the file $1 (what $2 names) is missing.
need() {
  [ -f "$1" ] || fail "missing $1 ($2)"
}

release=0
allow_unreleased=0
symbols_dir=""
zip=""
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
[ ${#args[@]} = 2 ] || fail "give <build dir> <output folder> (--help)"
build="${args[0]}"
out="${args[1]}"
[ -n "$symbols_dir" ] || fail "--symbols DIR is missing (the archive of the full programs by build id)"
[ -z "$zip" ] || [ "$release" = 1 ] || fail "--zip needs --release"

# ---- checks: nothing is written before all of them have passed ----------------------------------------------------

need "$build/CMakeCache.txt" "not a build folder"
program="$build/src/app/$exe"
need "$program" "the program: build first, cmake --build $build"
for lib in $libs; do need "$build/src/app/lib/$lib" "the build copies it next to the program"; done
if [ -e "$out" ]; then
  [ -d "$out" ] && [ -z "$(ls -A "$out")" ] || fail "$out is not an empty folder"
fi
# Prints a value of the build's CMake cache.
cache_value() {
  sed -n "s/^$1:[A-Z]*=//p" "$build/CMakeCache.txt" | head -1
}
otool -l "$program" | grep -q 'path @executable_path/../Frameworks ' ||
  fail "$program does not look for its libraries in Contents/Frameworks (src/app/CMakeLists.txt)"
[ "$(lipo -archs "$program")" = arm64 ] || fail "$program is not a program for Apple Silicon"
# the version text of the program (src/app/version.cmake: "<x.y.z>[-rcN] <commit>[-dirty.<hash>] <date>")
version="$(strings "$program" | grep -m1 -E "$version_re [^ ]+ [0-9]{4}-[0-9]{2}-[0-9]{2}\$" || true)"
[ -n "$version" ] || fail "no version text (x.y.z <commit> <date>) found in $program"
number="${version%% *}"  # x.y.z[-rcN]
if [ "$release" = 1 ]; then
  if ! printf '%s\n' "$version" | grep -qE "$version_re [0-9a-f]{7,64} [0-9]{4}-[0-9]{2}-[0-9]{2}\$"; then
    [ "$allow_unreleased" = 1 ] || fail "the program's version text \"$version\" is not a release version (x.y.z" \
      "<commit> <date>: built from a committed tree with git); build the release from a clean checkout"
    echo "make_app_macos: warning: the version text \"$version\" is not a release's" >&2
  fi
  home="$(cache_value CMAKE_HOME_DIRECTORY)"
  [ "$home" -ef "$src" ] || fail "the build $build was configured from $home, not from this script's source tree $src"
fi
if [ -n "$zip" ]; then
  [ "$(basename "$out")" = ProjectZero ] || fail "--zip: the folder must be called ProjectZero, not $(basename "$out")"
  [ "$(basename "$zip")" = "ProjectZero-$number-macos-arm64.zip" ] ||
    fail "--zip: the file must be called ProjectZero-$number-macos-arm64.zip (the program is \"$version\")"
  [ ! -e "$zip" ] || fail "--zip: $zip exists already"
fi
id="$(otool -l "$program" | sed -n 's/^ *uuid //p' | tr -d -)"  # (as crash_util.cpp macho_build_id)
[ -n "$id" ] || fail "no build id (LC_UUID) in $program"
if [ -e "$symbols_dir/$id" ]; then
  cmp -s "$symbols_dir/$id/$exe" "$program" || fail "--symbols: $symbols_dir/$id holds another program than $program"
fi
min_macos="$(cache_value CMAKE_OSX_DEPLOYMENT_TARGET)"
[ -n "$min_macos" ] || fail "no CMAKE_OSX_DEPLOYMENT_TARGET in $build/CMakeCache.txt (the preset macos-clang sets it)"
# the licence texts' sources
tp="$src/third_party"
sdl_license="$(cache_value SDL3_DIR)/../../../share/licenses/SDL3/LICENSE.txt"
need "$sdl_license" "SDL 3's licence (SDL3_DIR of $build/CMakeCache.txt)"
vulkan_core="$(cache_value Vulkan_INCLUDE_DIR)/vulkan/vulkan_core.h"
need "$vulkan_core" "the Vulkan headers the build used (Vulkan_INCLUDE_DIR of $build/CMakeCache.txt)"

# ---- the app --------------------------------------------------------------------------------------------------------

contents="$out/$exe.app/Contents"
mkdir -p "$contents/MacOS" "$contents/Frameworks" "$contents/Resources"
cp "$program" "$contents/MacOS/$exe"
strip -S "$contents/MacOS/$exe" 2>/dev/null  # (it warns that the linker's signature no longer fits: signed below)
for lib in $libs; do  # (MoltenVK comes with an Intel part)
  lipo "$build/src/app/lib/$lib" -thin arm64 -output "$contents/Frameworks/$lib" 2>/dev/null ||
    cp "$build/src/app/lib/$lib" "$contents/Frameworks/$lib"
done
cat >"$contents/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>CFBundleDevelopmentRegion</key><string>en</string>
  <key>CFBundleDisplayName</key><string>Project Zero</string>
  <key>CFBundleExecutable</key><string>$exe</string>
  <key>CFBundleIconFile</key><string>$exe</string>
  <key>CFBundleIdentifier</key><string>$app_id</string>
  <key>CFBundleInfoDictionaryVersion</key><string>6.0</string>
  <key>CFBundleName</key><string>Project Zero</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>$number</string>
  <key>CFBundleVersion</key><string>${number%%-*}</string>
  <key>LSApplicationCategoryType</key><string>public.app-category.racing-games</string>
  <key>LSMinimumSystemVersion</key><string>$min_macos</string>
  <key>LSSupportsGameMode</key><true/>
  <key>NSHighResolutionCapable</key><true/>
  <key>NSPrincipalClass</key><string>NSApplication</string>
</dict>
</plist>
EOF
# the icon, from the pictures of the Windows icon file
iconset="$(mktemp -d)/$exe.iconset"
python3 -I "$here/ico_to_iconset.py" "$src/src/app/ProjectZero.ico" "$iconset"
iconutil -c icns -o "$contents/Resources/$exe.icns" "$iconset"
rm -r "$(dirname "$iconset")"

# ---- the player's text and the licence texts (the same as the Windows folder's, MoltenVK's instead of MinGW-w64's
# and the OpenGL header's) ----------------------------------------------------------------------------------------

cp "$here/HOW_TO_PLAY_MACOS.txt" "$out/HOW_TO_PLAY.txt"
lic="$out/licenses"
mkdir "$lic"
cp "$src/LICENSE" "$lic/Project-Zero-GPL-2.0.txt"
cp "$sdl_license" "$lic/SDL3-zlib.txt"
cp "$here/SDL3-built-in-parts.txt" "$lic/SDL3-built-in-parts.txt"
# MoltenVK's notices, then the Apache License 2.0 as the text above has it at its end
{ cat "$here/MoltenVK-notices.txt"
  sed -n '/^ *Apache License$/,$p' "$here/SDL3-built-in-parts.txt"; } >"$lic/MoltenVK-Apache-2.0.txt"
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
sed -n '2,/^$/{/^$/!p;}' "$tp/vma/vk_mem_alloc.h" | sed 's|^// \{0,1\}||' >"$lic/Vulkan-Memory-Allocator-MIT.txt"
# the Vulkan headers: their notice (Apache-2.0 OR MIT), then the MIT License with their copyright line
vulkan_notice="$(awk '/Copyright/ { on = 1 } on { sub(/^\*\* ?/, ""); if ($0 ~ /\*\/$/) exit; print }' "$vulkan_core")"
{ echo "The Vulkan headers (vulkan_core.h and the other headers of the Vulkan SDK the program was built with), used by"
  echo "the program's Vulkan renderer, volk and Vulkan Memory Allocator. Their notice:"
  echo
  printf '%s\n' "$vulkan_notice"
  echo
  echo "Of the two licences, the program uses them under the MIT License:"
  echo
  printf '%s\n' "$vulkan_notice" | grep -m1 '^Copyright'
  echo
  sed -n '/^Permission is hereby granted/,$p' "$tp/volk/LICENSE.md"; } >"$lic/Vulkan-Headers-Khronos-MIT.txt"
cp "$tp/pl_mpeg/LICENSE" "$lic/pl_mpeg-MIT.txt"
{ echo "The GameCube CPU estimate tables in ProjectZero (third_party/gekko_estimates of the source), from the"
  echo "Dolphin emulator, under the GPL-2.0 of the program (Project-Zero-GPL-2.0.txt). Their notice:"
  echo
  sed -n '1,/^ \*\/$/p' "$tp/gekko_estimates/gekko_estimates.h"; } \
  >"$lic/Gekko-estimate-tables-Dolphin-GPL-2.0-or-later.txt"
{ awk '{ print } /\*\/$/ { exit }' "$tp/fxaa/fxaa.glsl"
  echo
  echo "NVIDIA Falcor 4.4's LICENSE.md (FXAA.slang, which fxaa.glsl is ported from, is part of Falcor):"
  echo
  cat "$tp/fxaa/LICENSE.md"; } >"$lic/FXAA-NVIDIA-Falcor-BSD-3-Clause.txt"
cp "$tp/smaa/LICENSE.txt" "$lic/SMAA-MIT.txt"
cp -R "$lic" "$contents/Resources/licenses"  # (the app is often moved away from the folder)

# ---- signing (after the last change inside the app), symbols, the archive ---------------------------------------------

for lib in $libs; do codesign --force --sign - "$contents/Frameworks/$lib" 2>/dev/null; done
codesign --force --sign - "$out/$exe.app" 2>/dev/null
codesign --verify --deep --strict "$out/$exe.app" || fail "the app's signature is not valid"
if [ ! -e "$symbols_dir/$id" ]; then
  mkdir -p "$symbols_dir/$id"
  { echo "build id $id"; echo "$version"; echo "copied $(date '+%Y-%m-%d %H:%M:%S')"; } >"$symbols_dir/$id/version.txt"
  cp "$program" "$symbols_dir/$id/$exe"
fi
echo "app ready: $out/$exe.app ($version, build id $id)"
if [ -n "$zip" ]; then
  mkdir -p "$(dirname "$zip")"
  ditto -c -k --norsrc --noextattr --noqtn --keepParent "$out" "$zip"
  echo "archive ready: $zip"
fi
