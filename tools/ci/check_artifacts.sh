#!/usr/bin/env bash
# The results folder GitHub Actions keeps (.github/workflows/windows.yml) holds only test results and logs:
#   bash tools/ci/check_artifacts.sh <results folder>
#   bash tools/ci/check_artifacts.sh --self-test <scratch folder>
# Every entry must be a file named *.xml, *.log or *.txt, directly in the folder (no subfolders). A program, a library,
# an archive, debug information or a save (.exe, .dll, .zip, .pdb, .gci) is named as such; anything else not on the list
# fails too. The only program players ever get is the tested release (never a build of GitHub's). Exit 0 = ok, 1 = a
# file that must not be kept, 2 = no such folder. --self-test checks the rule with made-up folders in <scratch folder>
# (made if missing; it writes the same files of its own there at every run). The script removes nothing.
set -u
check() {  # <folder>
  local folder="$1" bad=0 n=0 entry name lower
  [ -d "$folder" ] || { echo "check_artifacts: $folder is not a folder"; return 2; }
  while IFS= read -r -d '' entry; do
    name="${entry#"$folder"/}"
    lower="$(printf '%s' "$name" | tr '[:upper:]' '[:lower:]')"
    if [ -d "$entry" ]; then
      echo "check_artifacts: FAILED: $name is a folder (only files directly in the results folder)"; bad=1; continue
    fi
    case "$lower" in
      *.exe|*.dll|*.zip|*.pdb|*.gci)
        echo "check_artifacts: FAILED: $name is a program, library, archive, debug file or save: never kept"; bad=1 ;;
      *.xml|*.log|*.txt) n=$((n + 1)) ;;
      *) echo "check_artifacts: FAILED: $name is not a test result or log (*.xml, *.log, *.txt)"; bad=1 ;;
    esac
  done < <(find "$folder" -mindepth 1 -print0)
  if [ $bad -ne 0 ]; then
    return 1
  fi
  echo "check_artifacts: ok ($n files: test results and logs only)"
  return 0
}
self_test() {  # <scratch folder>
  local root="$1" failed=0 case want got
  mkdir -p "$root" || return 2
  for case in good exe dll zip pdb gci other sub; do
    mkdir -p "$root/$case"
    printf '<testsuite/>\n' > "$root/$case/ctest-ci.xml"
    printf 'log\n' > "$root/$case/LastTest.log"
    printf 'ok\n' > "$root/$case/check_ci_results.txt"
  done
  printf 'MZ' > "$root/exe/ProjectZero.EXE"
  printf 'MZ' > "$root/dll/SDL3.dll"
  printf 'PK' > "$root/zip/ProjectZero-test-windows-x64.zip"
  printf 'x' > "$root/pdb/ProjectZero.pdb"
  printf 'x' > "$root/gci/f_zero_gx.gci"
  printf 'x' > "$root/other/picture.png"
  mkdir -p "$root/sub/folder" && printf 'x' > "$root/sub/folder/a.txt"
  for case in good exe dll zip pdb gci other sub; do
    want=1
    [ "$case" = good ] && want=0
    check "$root/$case" > "$root/$case.out" 2>&1
    got=$?
    echo "check_artifacts self-test: $case: exit $got (want $want)"
    [ $got -eq $want ] || failed=1
  done
  check "$root/missing" > /dev/null 2>&1
  got=$?
  echo "check_artifacts self-test: no folder: exit $got (want 2)"
  [ $got -eq 2 ] || failed=1
  if [ $failed -ne 0 ]; then
    echo "check_artifacts self-test: FAILED"
    return 1
  fi
  echo "check_artifacts self-test: ok"
  return 0
}
if [ $# -eq 2 ] && [ "$1" = "--self-test" ]; then
  self_test "$2"
  exit $?
fi
if [ $# -ne 1 ]; then
  sed -n '2,/^set -u$/{/^set -u$/!s/^# \{0,1\}//p}' "$0"
  exit 2
fi
check "$1"
exit $?
