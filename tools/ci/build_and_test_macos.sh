#!/usr/bin/env bash
# The build and the ci tests on macOS (docs/BUILDING.md "macOS"), as tools/ci/build_and_test.sh does on Windows:
#   bash tools/ci/build_and_test_macos.sh <build folder> <results folder>
# The tools must be on PATH (CMake 4, Ninja, Python 3; the compiler is Xcode's or the command line tools' clang) with
# SDL3_ROOT naming an SDL 3 install and VULKAN_SDK the macOS folder of the Vulkan SDK (glslc, the headers, MoltenVK).
# The tools_env.sh of tools/ci/fetch_tools_macos.sh sets them. Steps:
#   1. no game data in the repository (scripts/check-no-game-data.sh --all);
#   2. the compiler is Apple's clang on Apple Silicon; the tools' versions;
#   3. configure (the preset macos-clang into <build folder>: Ninja, clang, RelWithDebInfo) and build;
#   4. the program's version text holds no "-dirty" (a build of a tree with uncommitted changes is no test of a commit);
#   5. ctest -L "^ci$" (tests/ci_tests.cmake: on macOS without the tests of Windows' own parts), every FZGX_* variable
#      of the environment unset;
#   6. tools/test/check_ci_results.py: every ci test ran and passed (a skipped test fails here);
#   7. tools/ci/check_artifacts.sh: the results folder holds only test results and logs.
# <results folder> gets ctest-ci.xml (JUnit) and check_ci_results.txt; after a failed test also ctest's LastTest.log
# and LastTestsFailed.log (it must be new or empty). Exit 0 only when every step passed. The script removes nothing.
set -uo pipefail
src="$(cd "$(dirname "$0")/../.." && pwd)"
if [ $# -ne 2 ]; then
  sed -n '2,/^set -uo pipefail$/{/^set -uo/!s/^# \{0,1\}//p}' "$0"
  exit 2
fi
build="$1"
results="$2"
jobs="${CI_TEST_JOBS:-4}"
fail() {
  echo "build_and_test_macos: FAILED: $*"
  exit 1
}
step() {
  echo "build_and_test_macos: == $*"
}
mkdir -p "$results" || fail "cannot make $results"
if [ -n "$(ls -A "$results")" ]; then
  fail "$results is not empty (the results folder must be new or empty)"
fi
results="$(cd "$results" && pwd)"

step "1. no game data in the repository"
(cd "$src" && bash scripts/check-no-game-data.sh --all) || fail "game data check"

step "2. the tools"
machine="$(/usr/bin/clang -dumpmachine 2>/dev/null)" || fail "no /usr/bin/clang (xcode-select --install)"
case "$machine" in
  arm64-apple-*) ;;
  *) fail "/usr/bin/clang builds for '$machine', not Apple Silicon" ;;
esac
cmake_major="$(cmake --version 2>/dev/null | sed -n '1s/^cmake version \([0-9]*\)\..*/\1/p')"
[ -n "$cmake_major" ] && [ "$cmake_major" -ge 4 ] || fail "cmake on PATH is not CMake 4 or newer ($(command -v cmake))"
python="$(command -v python3)" || fail "no python3 on PATH"
echo "clang: $(/usr/bin/clang --version | head -1)"
echo "cmake: $(command -v cmake): $(cmake --version | head -1)"
echo "ninja: $(command -v ninja): $(ninja --version)"
echo "python: $python: $("$python" --version 2>&1)"
echo "SDL3_ROOT=${SDL3_ROOT:-} VULKAN_SDK=${VULKAN_SDK:-}"
[ -n "${SDL3_ROOT:-}" ] && [ -d "$SDL3_ROOT" ] || fail "SDL3_ROOT is not a folder"
[ -n "${VULKAN_SDK:-}" ] && [ -x "$VULKAN_SDK/bin/glslc" ] || fail "VULKAN_SDK has no bin/glslc"

step "3. configure and build ($build)"
cmake --preset macos-clang -S "$src" -B "$build" -DCMAKE_PREFIX_PATH="$SDL3_ROOT" || fail "configure"
cmake --build "$build" -j "${CI_BUILD_JOBS:-4}" || fail "build"

step "4. the version text"
version_c="$build/src/app/version.c"
[ -f "$version_c" ] || fail "no $version_c"
version="$(sed -n 's/^const char fzgx_version\[\] = "\(.*\)";$/\1/p' "$version_c")"
echo "version: $version"
[ -n "$version" ] || fail "no version text in $version_c"
case "$version" in
  *-dirty*) fail "the version text \"$version\" says the tree has uncommitted changes" ;;
esac

step "5. the ci tests"
for var in $(env | sed -n 's/^\(FZGX_[A-Za-z0-9_]*\)=.*/\1/p'); do
  echo "unset $var (ci tests run without it)"
  unset "$var"
done
ctest --test-dir "$build" -L "^ci$" -j "$jobs" --timeout 300 --output-on-failure --no-tests=error \
  --output-junit "$results/ctest-ci.xml"
ctest_rc=$?
echo "ctest exit $ctest_rc"

step "6. every ci test ran and passed"
"$python" -I "$src/tools/test/check_ci_results.py" "$build" "$results/ctest-ci.xml" \
  > "$results/check_ci_results.txt" 2>&1
check_rc=$?
cat "$results/check_ci_results.txt"
if [ $ctest_rc -ne 0 ] || [ $check_rc -ne 0 ]; then
  for f in LastTest.log LastTestsFailed.log; do
    [ -f "$build/Testing/Temporary/$f" ] && cp "$build/Testing/Temporary/$f" "$results/$f"
  done
fi

step "7. the results folder"
bash "$src/tools/ci/check_artifacts.sh" "$results" || fail "the results folder"

[ $ctest_rc -eq 0 ] || fail "ctest (exit $ctest_rc)"
[ $check_rc -eq 0 ] || fail "check_ci_results (exit $check_rc)"
echo "build_and_test_macos: ok"
