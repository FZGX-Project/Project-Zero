#!/usr/bin/env bash
# Fetches the pinned tools of the Linux build (docs/BUILDING.md "Linux"), each checked by its size and SHA-256:
#   CMake 4.4.4 and Ninja 1.13.2 (the versions of the Windows build) and the source of SDL 3.4.18, which is built here
#   into <tools>/sdl3 with the system's C compiler; with --windows-check also llvm-mingw 20261006's Linux release and
#   SDL 3.4.18's MinGW development package, for tools/ci/check_windows_unchanged.sh.
#   bash tools/ci/fetch_tools_linux.sh [--windows-check] [--sdl-console] [--offline] <cache folder> <tools folder>
# <cache folder>: the downloads; a file already there is only checked, never downloaded again, and a file whose SHA-256
#   differs stops the script. <tools folder>: a folder per archive, unpacked once, and sdl3 (the built SDL).
# SDL needs the development packages of X11 and Wayland and of the sound systems (PipeWire, PulseAudio, ALSA) to make
# windows and sound: SDL's own docs/README-linux.md lists them for each distribution, and SDL's configure step stops
# when neither X11 nor Wayland is there. --sdl-console builds SDL without them (no windows: only for a machine that
# runs the ci tests). --offline downloads nothing (a missing file is reported and stops the script).
# The compiler (clang 18 or newer, for the Linux build) and the Vulkan headers and glslc come from the system's
# packages or VULKAN_SDK. Writes <tools>/tools_env.sh, to be sourced: PATH with cmake and ninja in front, SDL3_ROOT (the
# built SDL), and with --windows-check LLVM_MINGW_BIN and SDL3_MINGW_ROOT, which check_windows_unchanged.sh reads.
# The SHA-256 values are those of the files of the projects' release pages, hashed when this script was written (the
# MinGW package's is tools/ci/fetch_tools.ps1's). The script removes nothing outside <tools folder>/sdl3-build.
set -uo pipefail
windows_check=0
sdl_console=0
offline=0
while [ $# -gt 0 ]; do
  case "$1" in
    --windows-check) windows_check=1 ;;
    --sdl-console) sdl_console=1 ;;
    --offline) offline=1 ;;
    --*) echo "fetch_tools_linux: unknown option $1"; exit 2 ;;
    *) break ;;
  esac
  shift
done
if [ $# -ne 2 ]; then
  sed -n '2,/^set -uo pipefail$/{/^set -uo/!s/^# \{0,1\}//p}' "$0"
  exit 2
fi
fail() {
  echo "fetch_tools_linux: FAILED: $*"
  exit 1
}
say() {
  echo "fetch_tools_linux: $*"
}
mkdir -p "$1" "$2" || fail "cannot make the folders"
cache="$(cd "$1" && pwd)"
tools="$(cd "$2" && pwd)"

# fetch <name> <file> <size> <sha256> <release folder URL>: downloads <URL>/<file> into the cache (once), checks it
# and unpacks it into <tools>/<name> (once for each SHA-256).
fetch() {
  local name="$1" file="$2" size="$3" sha="$4" url="$5/$2"
  local path="$cache/$file" dest="$tools/$1" got_size got_sha
  if [ ! -f "$path" ]; then
    [ $offline -eq 0 ] || fail "$file is not in $cache (--offline)"
    say "downloading $url"
    curl -fsSL --retry 3 -o "$path.part" "$url" || fail "downloading $url"
    mv "$path.part" "$path" || fail "cannot keep $path"
  fi
  got_size="$(stat -c %s "$path")"
  got_sha="$(sha256sum "$path" | cut -d' ' -f1)"
  [ "$got_size" = "$size" ] && [ "$got_sha" = "$sha" ] ||
    fail "$path is not the expected file: SHA-256 $got_sha, $got_size bytes (expected $sha, $size bytes)"
  say "$file: SHA-256 ok"
  if [ "$(cat "$dest/.fetched-from" 2>/dev/null)" != "$sha" ]; then
    rm -rf "$dest"
    mkdir -p "$dest" || fail "cannot make $dest"
    case "$file" in
      *.tar.gz) tar -xzf "$path" -C "$dest" ;;
      *.tar.xz) tar -xJf "$path" -C "$dest" ;;
      *.zip) unzip -q "$path" -d "$dest" ;;
    esac || fail "unpacking $file"
    echo "$sha" > "$dest/.fetched-from"
  fi
}
gh=https://github.com
fetch cmake cmake-4.4.4-linux-x86_64.tar.gz 64865570 \
  e5bb807f7728cb60cd8b27ebc97a2edb469b68655f21e844a600c3575b76f5bb $gh/Kitware/CMake/releases/download/v4.4.4
fetch ninja ninja-linux.zip 134040 \
  5749cbc4e668273514150a80e387a957f933c6ed3f5f11e03fb30955e2bbead6 $gh/ninja-build/ninja/releases/download/v1.13.2
fetch sdl3-source SDL3-3.4.18.tar.gz 15651004 \
  9c75cf16330322c217dedd2e0609f1124f1b54b8633e763467b4684d0f4334a3 $gh/libsdl-org/SDL/releases/download/release-3.4.18
if [ $windows_check -eq 1 ]; then
  fetch llvm-mingw llvm-mingw-20261006-ucrt-ubuntu-22.04-x86_64.tar.xz 84003044 \
    5f9c6ed95b2d4bdb2869a488c5fd5857fbdabcf288a0aa3eb1da43f6a08d8ab4 $gh/mstorsjo/llvm-mingw/releases/download/20261006
  fetch sdl3-mingw SDL3-devel-3.4.18-mingw.zip 5472877 \
    cd98158c8d025a816f430a600b4e9526524e6219ee884ec72bd498b80fd3bf58 \
    $gh/libsdl-org/SDL/releases/download/release-3.4.18
fi

cmake_bin="$tools/cmake/cmake-4.4.4-linux-x86_64/bin"
ninja_dir="$tools/ninja"
[ -x "$cmake_bin/cmake" ] && [ -x "$ninja_dir/ninja" ] || fail "cmake or ninja missing after unpacking"

sdl_marker="SDL 3.4.18 console=$sdl_console"
if [ "$(cat "$tools/sdl3/.built" 2>/dev/null)" != "$sdl_marker" ]; then
  say "building SDL 3.4.18 into $tools/sdl3"
  rm -rf "$tools/sdl3-build" "$tools/sdl3"
  sdl_args=(-DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$tools/sdl3" -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF)
  [ $sdl_console -eq 1 ] && sdl_args+=(-DSDL_UNIX_CONSOLE_BUILD=ON -DSDL_X11=OFF -DSDL_WAYLAND=OFF)
  PATH="$cmake_bin:$ninja_dir:$PATH" cmake -S "$tools/sdl3-source/SDL3-3.4.18" -B "$tools/sdl3-build" -G Ninja \
    "${sdl_args[@]}" > "$tools/sdl3-configure.log" 2>&1 ||
    { tail -25 "$tools/sdl3-configure.log"; fail "configuring SDL ($tools/sdl3-configure.log)"; }
  PATH="$cmake_bin:$ninja_dir:$PATH" cmake --build "$tools/sdl3-build" > "$tools/sdl3-build.log" 2>&1 ||
    fail "building SDL ($tools/sdl3-build.log)"
  PATH="$cmake_bin:$ninja_dir:$PATH" cmake --install "$tools/sdl3-build" > /dev/null || fail "installing SDL"
  echo "$sdl_marker" > "$tools/sdl3/.built"
  rm -rf "$tools/sdl3-build"
fi

{
  echo "# written by tools/ci/fetch_tools_linux.sh: source it (. tools_env.sh)"
  echo "export PATH=\"$cmake_bin:$ninja_dir:\$PATH\""
  echo "export SDL3_ROOT=\"$tools/sdl3\""
  if [ $windows_check -eq 1 ]; then
    echo "export LLVM_MINGW_BIN=\"$tools/llvm-mingw/llvm-mingw-20261006-ucrt-ubuntu-22.04-x86_64/bin\""
    echo "export SDL3_MINGW_ROOT=\"$tools/sdl3-mingw/SDL3-3.4.18/x86_64-w64-mingw32\""
  fi
} > "$tools/tools_env.sh"
say "ok: . $tools/tools_env.sh"
