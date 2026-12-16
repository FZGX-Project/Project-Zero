# Decompilation pipeline

Run from Git Bash with the developer paths of docs/STATUS.md. Everything these scripts write goes
to a work folder outside the repository (it contains code derived from the game).

| step | command | output |
|---|---|---|
| 1. extract the disc | `fzgx-extract <disc> <work>/data` | `data/sys/main.rel`, `data/files/...` |
| 2. analyse + split | `dtk dol config` then `dtk dol split config.yml out` (see `dtk_config.md`) | `<work>/dtk/cfg/*/symbols.txt`, `<work>/dtk/out/**/asm/*.s` |
| 3. function database | `python build_funcdb.py <work>/dtk <work>/funcdb.csv [--ref <reference config>] [--names <csv>]` | one row per function: module, address, size, name, source unit, class |
| 4. library API surface | `python api_surface.py <work>/dtk <work>/funcdb.csv <work>/api_surface.csv` | every SDK/CRI/MSL function the game calls = spec of `src/port` |
| 5. first drafts | `python m2c_drafts.py <work>/dtk/out <work>/drafts --funcdb <work>/funcdb.csv --classes game --skip-existing` | m2c C draft per game function |

Classes: `game` (decompiled into `src/game`), `sdk` (Nintendo SDK), `cri` (CRI ADX/Sofdec), `msl`
(C runtime), `runtime`, `trk` (debugger), `debug`, `loader` — everything except `game` is replaced
by native code in `src/port` or dropped.

Source units come from the file names the game embeds in its assert/debug strings (55 in
main.rel, 9 engine files in main.dol, one or more per menu module).

## Clean-code checks (phase 8)

These read only the repository (no game data); the checklist of docs/STATUS.md ("Checklist (phase 8)") names them.

| check | command | what it checks |
|---|---|---|
| clean files | `python clean_check.py` (ctests `clean_check`, `clean_check_selftest`); `--summary` prints the numbers | the files of `clean_files.txt` follow the clean-code rules; `clean_allow.csv` holds the accepted exceptions with their reasons |
| header lines | `python header_lines.py check <repo>` (`selftest <scratch dir>`) | every `src/game` file is in exactly one document of the file map of docs/game/README.md, every document exists, and the file's header comment is followed by its `/* Subsystem document: docs/game/<doc>.md */` line |
| line lengths | `python line_lengths.py check <repo> [--list]` (`selftest`) | no comment line of `src/game` over 120 columns (the port's notes kept byte for byte are counted apart); code lines over 120 columns are counted (the exception of docs/CODING.md); `wrap <repo>` re-wraps comment text only |
