#!/usr/bin/env bash
# Fetches the pinned tools of the macOS build (docs/BUILDING.md "macOS"), each checked by its size and SHA-256:
#   CMake 4.4.4, Ninja 1.13.2, the source of SDL 3.4.18 (the versions of the Windows and Linux builds), which is built
#   here into <tools>/sdl3 for Apple silicon, and the LunarG Vulkan SDK 1.4.363.0 (the Vulkan headers, glslc,
#   glslangValidator, the validation layer and MoltenVK, which runs Vulkan on Metal).
#   bash tools/ci/fetch_tools_macos.sh --accept-vulkan-sdk-licences [--offline] <cache folder> <tools folder>
# --accept-vulkan-sdk-licences: you accept the licences of the Vulkan SDK (https://vulkan.lunarg.com/license), which its
#   installer asks for; without it the script stops before it downloads anything.
# <cache folder>: the downloads; a file already there is only checked, never downloaded again, and a file whose SHA-256
#   differs stops the script. <tools folder>: a folder per archive, unpacked once, sdl3 (the built SDL) and vulkan-sdk
#   (about 2.6 GB). --offline downloads nothing (a missing file is reported and stops the script).
# The compiler is Apple's clang (the Command Line Tools: xcode-select --install). Nothing is installed outside the two
# folders. Writes <tools>/tools_env.sh, to be sourced: PATH with cmake and ninja in front, SDL3_ROOT and VULKAN_SDK.
# The SHA-256 values are those the projects' release pages name. The script removes nothing outside <tools folder>.
set -uo pipefail
accepted=0
offline=0
while [ $# -gt 0 ]; do
  case "$1" in
    --accept-vulkan-sdk-licences) accepted=1 ;;
    --offline) offline=1 ;;
    --*) echo "fetch_tools_macos: unknown option $1"; exit 2 ;;
    *) break ;;
  esac
  shift
done
if [ $# -ne 2 ]; then
  sed -n '2,/^set -uo pipefail$/{/^set -uo/!s/^# \{0,1\}//p;}' "$0"
  exit 2
fi
fail() {
  echo "fetch_tools_macos: FAILED: $*"
  exit 1
}
say() {
  echo "fetch_tools_macos: $*"
}
[ "$(uname -sm)" = "Darwin arm64" ] || fail "this is not a Mac with Apple silicon ($(uname -sm))"
[ $accepted -eq 1 ] || fail "the Vulkan SDK's licences: read them and give --accept-vulkan-sdk-licences"
mkdir -p "$1" "$2" || fail "cannot make the folders"
cache="$(cd "$1" && pwd)"
tools="$(cd "$2" && pwd)"

# fetch <name> <file> <size> <sha256> <release folder URL>: downloads <URL>/<file> into the cache (once), checks it
# and unpacks it into <tools>/<name> (once for each SHA-256).
fetch() {
  local name="$1" file="$2" size="$3" sha="$4" url="$5/$2"
  local path="$cache/$file" dest="$tools/$name" got_size got_sha
  if [ ! -f "$path" ]; then
    [ $offline -eq 0 ] || fail "$file is not in $cache (--offline)"
    say "downloading $url"
    curl -fsSL --retry 3 -o "$path.part" "$url" || fail "downloading $url"
    mv "$path.part" "$path" || fail "cannot keep $path"
  fi
  got_size="$(stat -f %z "$path")"
  got_sha="$(shasum -a 256 "$path" | cut -d' ' -f1)"
  [ "$got_size" = "$size" ] && [ "$got_sha" = "$sha" ] ||
    fail "$path is not the expected file: SHA-256 $got_sha, $got_size bytes (expected $sha, $size bytes)"
  say "$file: SHA-256 ok"
  if [ "$(cat "$dest/.fetched-from" 2>/dev/null)" != "$sha" ]; then
    rm -rf "$dest"
    mkdir -p "$dest" || fail "cannot make $dest"
    case "$file" in
      *.tar.gz) tar -xzf "$path" -C "$dest" ;;
      *.zip) unzip -q "$path" -d "$dest" ;;
    esac || fail "unpacking $file"
    echo "$sha" > "$dest/.fetched-from"
  fi
}
gh=https://github.com
vulkan_version=1.4.363.0
fetch cmake cmake-4.4.4-macos-universal.tar.gz 89454352 \
  4b7b73704b1db9b374e5c9ab8e17ac6148b817b6396ee75cd94a852cbac9d305 $gh/Kitware/CMake/releases/download/v4.4.4
fetch ninja ninja-mac.zip 314051 \
  c99048673aa765960a99cf10c6ddb9f1fad506099ff0a0e137ad8960a88f321b $gh/ninja-build/ninja/releases/download/v1.13.2
fetch sdl3-source SDL3-3.4.18.tar.gz 15651004 \
  9c75cf16330322c217dedd2e0609f1124f1b54b8633e763467b4684d0f4334a3 $gh/libsdl-org/SDL/releases/download/release-3.4.18
fetch vulkan-sdk-installer vulkansdk-macos-$vulkan_version.zip 396088200 \
  163431e0203c8215286a17cf393643ce6b951f77d1b4f74ab30821a1f0beb09b \
  https://sdk.lunarg.com/sdk/download/$vulkan_version/mac

cmake_bin="$tools/cmake/cmake-4.4.4-macos-universal/CMake.app/Contents/bin"
ninja_dir="$tools/ninja"
[ -x "$cmake_bin/cmake" ] && [ -x "$ninja_dir/ninja" ] || fail "cmake or ninja missing after unpacking"

# the oldest macOS the game starts on: CMakePresets.json (the preset macos-clang), one place for the game and SDL
deployment_target="$(sed -n 's/.*"CMAKE_OSX_DEPLOYMENT_TARGET": "\([0-9.]*\)".*/\1/p' \
  "$(dirname "$0")/../../CMakePresets.json")"
[ -n "$deployment_target" ] || fail "no CMAKE_OSX_DEPLOYMENT_TARGET in CMakePresets.json"
sdl_marker="SDL 3.4.18 arm64 macOS $deployment_target"
if [ "$(cat "$tools/sdl3/.built" 2>/dev/null)" != "$sdl_marker" ]; then
  say "building SDL 3.4.18 into $tools/sdl3"
  rm -rf "$tools/sdl3-build" "$tools/sdl3"
  PATH="$cmake_bin:$ninja_dir:$PATH" cmake -S "$tools/sdl3-source/SDL3-3.4.18" -B "$tools/sdl3-build" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$tools/sdl3" -DCMAKE_OSX_ARCHITECTURES=arm64 \
    -DCMAKE_OSX_DEPLOYMENT_TARGET="$deployment_target" -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF \
    > "$tools/sdl3-configure.log" 2>&1 ||
    { tail -25 "$tools/sdl3-configure.log"; fail "configuring SDL ($tools/sdl3-configure.log)"; }
  PATH="$cmake_bin:$ninja_dir:$PATH" cmake --build "$tools/sdl3-build" > "$tools/sdl3-build.log" 2>&1 ||
    fail "building SDL ($tools/sdl3-build.log)"
  PATH="$cmake_bin:$ninja_dir:$PATH" cmake --install "$tools/sdl3-build" > /dev/null || fail "installing SDL"
  echo "$sdl_marker" > "$tools/sdl3/.built"
  rm -rf "$tools/sdl3-build"
fi

if [ "$(cat "$tools/vulkan-sdk/.installed" 2>/dev/null)" != "$vulkan_version" ]; then
  say "installing the Vulkan SDK $vulkan_version into $tools/vulkan-sdk"
  rm -rf "$tools/vulkan-sdk"
  # copy_only=1: only files in that folder, nothing for the whole system
  installer="$tools/vulkan-sdk-installer/vulkansdk-macOS-$vulkan_version.app/Contents/MacOS"
  "$installer/vulkansdk-macOS-$vulkan_version" --root "$tools/vulkan-sdk" --accept-licenses --default-answer \
    --confirm-command install com.lunarg.vulkan.core copy_only=1 > "$tools/vulkan-sdk-install.log" 2>&1 ||
    { tail -25 "$tools/vulkan-sdk-install.log"; fail "installing the Vulkan SDK"; }
  echo "$vulkan_version" > "$tools/vulkan-sdk/.installed"
fi
vulkan_sdk="$tools/vulkan-sdk/macOS"
[ -x "$vulkan_sdk/bin/glslc" ] && [ -f "$vulkan_sdk/lib/libMoltenVK.dylib" ] ||
  fail "glslc or libMoltenVK.dylib missing in $vulkan_sdk"

{
  echo "# written by tools/ci/fetch_tools_macos.sh: source it (. tools_env.sh)"
  echo "export PATH=\"$cmake_bin:$ninja_dir:\$PATH\""
  echo "export SDL3_ROOT=\"$tools/sdl3\""
  echo "export VULKAN_SDK=\"$vulkan_sdk\""
} > "$tools/tools_env.sh"
say "ok: . \"$tools/tools_env.sh\""
