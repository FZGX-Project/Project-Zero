#!/usr/bin/env bash
# The Windows-unchanged check (docs/BUILDING.md): builds the Windows program of two commits the same way and compares
# the builds, so that a change for another system is known to leave the Windows program as it was:
#   bash tools/ci/check_windows_unchanged.sh <base commit> [<commit>] [<work folder>]
# <commit> defaults to HEAD (commit the change first: the working tree is not built). Each commit is exported with
# `git archive` into <work folder>/src and built into <work folder>/build, both commits at the same paths, so that the
# builds are comparable byte for byte; both builds say "nogit" in their version text (an export has no .git), so the
# version stamp does not differ either. tools/ci/compare_windows_builds.py then compares every object file, library,
# program and DLL, except the time stamps the compiler and the linker write (its header says which); a file that
# differs only in its debug information (line numbers) has the same code and data, which passes (listed apart).
#   On Windows (Git Bash): the windows-clang preset with the tools of the Windows build on PATH (llvm-mingw first),
#     SDL3_ROOT and VULKAN_SDK set, as for tools/ci/build_and_test.sh.
#   On Linux: the same compiler from llvm-mingw's Linux release (its bin folder on PATH or in LLVM_MINGW_BIN),
#     SDL3_MINGW_ROOT (or SDL3_ROOT) naming the x86_64-w64-mingw32 folder of SDL3's MinGW development package, CMake 4
#     and Ninja on PATH, and the Vulkan headers and glslc from VULKAN_SDK or the system; the toolchain file
#     tools/ci/windows-cross.cmake, and the windows-clang preset's other cache variables. The tools_env.sh of
#     tools/ci/fetch_tools_linux.sh --windows-check sets all but the Vulkan parts.
#   On macOS: as on Linux, with llvm-mingw's macOS release and VULKAN_SDK (tools/ci/fetch_tools_macos.sh).
# Both builds leave out the tests that need Python 3 (they are not part of the program). <work folder> (default: a new
# folder under TMPDIR) must be new or empty and outside the repository; it keeps both builds (build-base, build) for a
# look after a difference, and the script removes nothing outside it. Exit 0: identical; 1: the builds differ; 2: a
# tool, a commit or the folder is missing, or a build failed. The scripts used are this working tree's, also for an
# older base commit.
set -uo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
src="$(cd "$here/../.." && pwd)"
if [ $# -lt 1 ] || [ $# -gt 3 ]; then
  sed -n '2,/^set -uo pipefail$/{/^set -uo/!s/^# \{0,1\}//p}' "$0"
  exit 2
fi
fail() {
  echo "check_windows_unchanged: FAILED: $*"
  exit 2
}
step() {
  echo "check_windows_unchanged: == $*"
}
base="$(git -C "$src" rev-parse --verify --quiet "$1^{commit}")" || fail "$1 is not a commit"
head="$(git -C "$src" rev-parse --verify --quiet "${2:-HEAD}^{commit}")" || fail "${2:-HEAD} is not a commit"
work="${3:-}"
if [ -z "$work" ]; then
  work="$(mktemp -d "${TMPDIR:-/tmp}/fzgx-windows-unchanged.XXXXXX")" || fail "cannot make a work folder"
fi
mkdir -p "$work" || fail "cannot make $work"
[ -z "$(ls -A "$work")" ] || fail "$work is not empty (the work folder must be new or empty)"
work="$(cd "$work" && pwd)"
case "$work/" in
  "$src"/*) fail "$work lies inside the repository" ;;
esac
python="$(command -v python3 || command -v python)" || fail "no Python 3 on PATH"
jobs="${CI_BUILD_JOBS:-4}"

host="$(uname -s)"
case "$host" in
  MINGW*|MSYS*)
    mode=windows
    machine="$(clang -dumpmachine 2>/dev/null)" || fail "no clang on PATH"
    [ "$machine" = "x86_64-w64-windows-gnu" ] || fail "clang on PATH builds for '$machine' (llvm-mingw first on PATH)"
    [ -n "${SDL3_ROOT:-}" ] && [ -d "$SDL3_ROOT" ] || fail "SDL3_ROOT is not a folder"
    [ -n "${VULKAN_SDK:-}" ] && [ -d "$VULKAN_SDK" ] || fail "VULKAN_SDK is not a folder"
    echo "clang: $(command -v clang): $(clang --version | head -1)"
    objcopy="$(dirname "$(command -v clang)")/llvm-objcopy"
    ;;
  Linux|Darwin)
    mode=cross
    if ! command -v x86_64-w64-mingw32-clang > /dev/null && [ -n "${LLVM_MINGW_BIN:-}" ]; then
      # after the system's folders: llvm-mingw's bin folder also has a clang, which must not hide the system's
      PATH="$PATH:$LLVM_MINGW_BIN"
    fi
    command -v x86_64-w64-mingw32-clang > /dev/null ||
      fail "x86_64-w64-mingw32-clang is not on PATH (llvm-mingw: its bin folder on PATH or in LLVM_MINGW_BIN)"
    if [ -n "${SDL3_MINGW_ROOT:-}" ]; then
      export SDL3_ROOT="$SDL3_MINGW_ROOT"
    fi
    [ -n "${SDL3_ROOT:-}" ] && [ -f "$SDL3_ROOT/bin/SDL3.dll" ] ||
      fail "neither SDL3_MINGW_ROOT nor SDL3_ROOT names the x86_64-w64-mingw32 folder of SDL3's MinGW package"
    vulkan_include=""
    glslc=""
    if [ -n "${VULKAN_SDK:-}" ]; then
      vulkan_include="$VULKAN_SDK/include"
      glslc="$VULKAN_SDK/bin/glslc"
    else
      # the system's headers, in a folder of their own (/usr/include would hand the C library's headers to the
      # Windows compiler)
      mkdir -p "$work/vulkan-include"
      for d in vulkan vk_video; do
        [ -d "/usr/include/$d" ] && ln -s "/usr/include/$d" "$work/vulkan-include/$d"
      done
      vulkan_include="$work/vulkan-include"
      glslc="$(command -v glslc)"
    fi
    [ -f "$vulkan_include/vulkan/vulkan.h" ] || fail "no Vulkan headers (VULKAN_SDK or the system's)"
    [ -n "$glslc" ] && [ -x "$glslc" ] || fail "no glslc (VULKAN_SDK or the system's)"
    echo "clang: $(command -v x86_64-w64-mingw32-clang): $(x86_64-w64-mingw32-clang --version | head -1)"
    objcopy="$(dirname "$(command -v x86_64-w64-mingw32-clang)")/llvm-objcopy"
    ;;
  *) fail "unknown system $host (Windows with Git Bash, Linux or macOS)" ;;
esac
[ -x "$objcopy" ] || [ -x "$objcopy.exe" ] || fail "no llvm-objcopy next to the compiler ($objcopy)"
echo "cmake: $(command -v cmake): $(cmake --version | head -1)"
echo "ninja: $(command -v ninja): $(ninja --version)"
echo "SDL3_ROOT=$SDL3_ROOT"

# build <commit> <name>: exports the commit to $work/src and builds it in $work/build
build() {
  local commit="$1" name="$2" w="$work"
  rm -rf "$work/src" "$work/build"
  mkdir -p "$work/src" || fail "cannot make $work/src"
  git -C "$src" archive "$commit" | tar -x -C "$work/src" || fail "cannot export $commit"
  if [ "$mode" = windows ]; then
    w="$(cd "$work" && pwd -W 2>/dev/null || pwd)"
    cmake --preset windows-clang -S "$w/src" -B "$w/build" -DCMAKE_PREFIX_PATH="$SDL3_ROOT" \
      -DCMAKE_DISABLE_FIND_PACKAGE_Python3=ON > "$work/configure-$name.log" 2>&1
  else
    local preset line args=()
    preset="$("$python" -I "$here/compare_windows_builds.py" --preset-args "$work/src")" ||
      fail "the windows-clang preset of $commit"
    while IFS= read -r line; do
      [ -n "$line" ] && args+=("$line")
    done <<< "$preset"
    cmake -S "$w/src" -B "$w/build" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$here/windows-cross.cmake" "${args[@]}" \
      -DCMAKE_PREFIX_PATH="$SDL3_ROOT" -DVulkan_INCLUDE_DIR="$vulkan_include" \
      -DVulkan_LIBRARY=vulkan-1-not-linked -DVulkan_GLSLC_EXECUTABLE="$glslc" \
      -DCMAKE_DISABLE_FIND_PACKAGE_Python3=ON > "$work/configure-$name.log" 2>&1
  fi
  if [ $? -ne 0 ]; then
    tail -20 "$work/configure-$name.log"
    fail "configuring $name ($commit): $work/configure-$name.log"
  fi
  if ! cmake --build "$w/build" -j "$jobs" > "$work/build-$name.log" 2>&1; then
    grep -E 'error|FAILED' "$work/build-$name.log" | head -20
    fail "building $name ($commit): $work/build-$name.log"
  fi
}

step "1. the base $base"
build "$base" base
mv "$work/build" "$work/build-base" || fail "cannot keep the base build"
step "2. the change $head"
build "$head" change
rm -rf "$work/src"
step "3. the comparison"
"$python" -I "$here/compare_windows_builds.py" --objcopy "$objcopy" "$work/build-base" "$work/build"
rc=$?
case $rc in
  0) echo "check_windows_unchanged: ok: the Windows build of $head has the same code and data as that of $base" ;;
  1) echo "check_windows_unchanged: the Windows build of $head differs from that of $base (builds in $work)" ;;
  *) fail "the comparison (exit $rc)" ;;
esac
exit $rc
