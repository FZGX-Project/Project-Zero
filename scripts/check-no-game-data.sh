#!/usr/bin/env bash
# Refuses commits that contain game data. Run by .githooks/pre-commit
# (enable once per clone: git config core.hooksPath .githooks).
#   bash scripts/check-no-game-data.sh         the staged files (the commit being made)
#   bash scripts/check-no-game-data.sh --all   every file of the repository's index (GitHub Actions' first step,
#                                              .github/workflows/windows.yml: the whole checked-out commit)
#
# Rules for every file:
#   - no GameCube disc/asset/program file extensions
#   - no file larger than 1 MiB
#   - no binary file except small images under docs/ or the launcher icon (--all: binary as git sees it, a NUL byte
#     near the start; the staged check asks grep)
set -u
status=0
max_bytes=$((1024 * 1024))
case "${1:-}" in
  "") mode=staged ;;
  --all) mode=all ;;
  *) echo "usage: check-no-game-data.sh [--all]" >&2; exit 2 ;;
esac
banned='\.(ciso|iso|gcm|gcz|rvz|wia|wbfs|nfs|tgc|dol|rel|tpl|gma|lz|adx|ahx|sfd|arc|skl|mta|gci|raw|bin|dat|str|bnr|fmi|mal|ska|gmo|thp|dsp|ram|ramdump)$'
while IFS= read -r -d '' f; do
  [ -f "$f" ] || continue
  lower=$(printf '%s' "$f" | tr '[:upper:]' '[:lower:]')
  if printf '%s' "$lower" | grep -Eq "$banned"; then
    echo "check-no-game-data: '$f' has a game data extension" >&2; status=1; continue
  fi
  size=$(wc -c < "$f")
  if [ "$size" -gt "$max_bytes" ]; then
    echo "check-no-game-data: '$f' is larger than 1 MiB ($size bytes)" >&2; status=1; continue
  fi
  if ! grep -Iq . "$f" 2>/dev/null && [ "$size" -gt 0 ]; then
    case "$lower" in
      docs/*.png|docs/*.svg|src/app/*.ico) ;;
      *) echo "check-no-game-data: '$f' is a binary file" >&2; status=1 ;;
    esac
  fi
done < <(if [ "$mode" = staged ]; then git diff --cached --name-only --diff-filter=ACMR -z; fi)
if [ "$mode" = all ]; then
  # sizes and binary flags from the index (one git call; the same rules as above)
  listing=$(git ls-files -z --format='%(objectsize) %(eolinfo:index) %(path)' | tr '\0' '\n') || {
    echo "check-no-game-data: git ls-files failed (not a git repository?)" >&2; exit 2; }
  shopt -s nocasematch  # (the rules below: names in any case, without a process per file; macOS' bash 3.2 has it too)
  count=0
  while IFS= read -r line; do
    [ -n "$line" ] || continue
    size=${line%% *}
    rest=${line#* }
    eol=${rest%% *}
    f=${rest#* }
    count=$((count + 1))
    if [[ "$f" =~ $banned ]]; then
      echo "check-no-game-data: '$f' has a game data extension" >&2; status=1; continue
    fi
    if [ "$size" -gt "$max_bytes" ]; then
      echo "check-no-game-data: '$f' is larger than 1 MiB ($size bytes)" >&2; status=1; continue
    fi
    if [ "$eol" = "-text" ] && [ "$size" -gt 0 ]; then
      case "$f" in
        docs/*.png|docs/*.svg|src/app/*.ico) ;;
        *) echo "check-no-game-data: '$f' is a binary file" >&2; status=1 ;;
      esac
    fi
  done <<< "$listing"
  if [ $count -eq 0 ]; then
    echo "check-no-game-data: the index holds no files" >&2; status=1
  fi
  if [ $status -ne 0 ]; then
    echo "check-no-game-data: this repository must never contain game data." >&2
  else
    echo "check-no-game-data: ok ($count files)"
  fi
  exit $status
fi
if [ $status -ne 0 ]; then
  echo "Commit refused: this repository must never contain game data." >&2
fi
exit $status
