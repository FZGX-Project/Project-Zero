# Screenshots of the README

The pictures that [README.md](../../README.md) shows. Every slot of the shot list below has its picture. A new slot
starts with a neutral placeholder card (`<name>.svg`: a dark box with the text "Screenshot: ..."; no game art) until
its picture exists. The launcher pictures (`launcher-*.png`) are made with `--ui-dump`: the launcher draws nothing
from the disc.

## Rules for every picture

- **PNG only, at most 1 MiB each.** The pre-commit guard (`scripts/check-no-game-data.sh`) allows binary files only as
  `docs/*.png` or `docs/*.svg` (so `.jpg`, `.gif`, `.webp` and `.mp4` are refused) and refuses any file over 1 MiB.
  About 1600 pixels wide is plenty; scale down or reduce the colors with any image tool if a file is too big.
- **Keep each picture's shape.** Never stretch or squash a picture: scale it down by the same factor in both
  directions only. The README's `<img>` tags give only a width, so the height follows the picture.
- **Nothing private in the picture**: no folder paths with your name, no desktop, taskbar or other windows. At the
  game's name entry use a neutral pilot name (it shows on records and results).
- **No title screen and no boot logos** (Nintendo, SEGA, Amusement Vision, the F-ZERO GX logo): show the game being
  played, not its branding.
- **Settings for game pictures**, unless the shot says otherwise: the game's OPTIONS > Screen Mode = Wide Screen,
  Graphics API Vulkan, vertical sync on, frame rate "60 (as the console)" (in-between pictures can show small
  artifacts in a still), frame-rate counter off.
- Only the screenshot goes into the repository: a problem report folder also holds your log, settings and saves.

## How to capture

- **Game pictures**: press **F12** in the game. The report folder `save\reports\report-<date>-<time>\` has
  `screenshot.png`: the picture at the internal resolution, in the screen's shape (widened at 16:9, 21:9 or 32:9).
  It never contains the launcher, the in-game menu or the frame-rate counter. The picture is 480 pixels high times the
  internal resolution, in the screen's shape: at 16:9, 3x gives 2560 x 1440 and 4x about 3410 x 1920. Scale it down to
  about 1600 pixels wide.
- **Pictures with the in-game menu or the frame-rate counter** (shots 9 and 10): those are drawn only into the window,
  so take a screenshot of the window with the system's tool (Snipping Tool, or Alt + Print Screen for the active
  window) in borderless fullscreen or a window without its frame, and crop it.
- **Two pictures of exactly the same moment** (shots 4 and 14): a headless run on the virtual clock gives the same
  frames every time, so dump the same frame at two internal resolutions (shot 14: with and without the anti-aliasing
  options `--edge-smoothing` / `--post-smoothing`) and put the two side by side:

  ```bash
  ProjectZero.exe --headless --virtual-time --data <data folder> --save <scratch folder> \
      --input tests/scenarios/practice_big_blue.txt --frames <N+1> --dump <folder> --dump-from <N> --dump-every 1 --scale 1
  # the same with --scale 4 and another --dump folder; then crop both to the same part of the picture
  ```

- **Launcher pages** (no game data needed, no window): `ProjectZero.exe --ui-dump <folder> --save save --data data`
  draws every page as `launcher_<page>.png` at 1280x720 (`--ui-size WxH` for another size; `--ui-script FILE` drives
  it, the commands are in `src/app/ui/launcher.h`). Give `--save` and `--data` as relative names, as here: the Game
  and Saves pages show these folders, and a full path would show your folder names. Start it from an empty scratch
  folder, because it writes a session log into the `--save` folder.

## Swapping a placeholder for the real picture

1. Save the picture as `docs/images/<name>.png` (the same base name as the placeholder `<name>.svg`).
2. In README.md change the slot's `src="docs/images/<name>.svg"` to `src="docs/images/<name>.png"` (every slot has a
   `<!-- SHOT <name>.png ... -->` comment next to it) and check its `alt` text still describes the picture.
3. Delete `docs/images/<name>.svg`.

A new feature a player can see gets a new row here and a slot in README.md "Screenshots" (docs/CODING.md).

## The shot list

| # | file | what to show | settings | where README.md uses it |
|---|---|---|---|---|
| 1 | `hero-race.png` | a Grand Prix race inside the pack of 30 machines, a few seconds after GO (name plates, boost flames), for example MUTE CITY Twist Road | 16:9; internal resolution 4x; scaled down to at most 1 MiB (about 900 to 1600 pixels wide) | the big picture at the top |
| 2 | `race-ultrawide-21x9.png` | a race at 21:9, HUD position Centered: more of the course at the sides | Aspect ratio 21:9 (or Automatic in a 21:9 window); scaled down to at most 1 MiB (about 900 to 1600 pixels wide) | Screenshots (full width) |
| 3 | `race-32x9-hud-edges.png` | a race at 32:9 with the HUD at the screen edges | Aspect ratio 32:9, HUD position Screen edges | Screenshots (full width) |
| 4 | `resolution-1x-vs-4x.png` | the same moment at 1x (the console's 640 x 480) and at 4x, side by side, cropped on a machine so the difference shows | two dumps of the same frame (see "How to capture"), `--scale 1` and `--scale 4`; the 1x half scaled up with sharp (nearest pixel) scaling | Screenshots (full width) |
| 5 | `versus-4p.png` | a VS battle with four players in quarters | 16:9 (or 21:9: every quarter is widened) | Screenshots |
| 6 | `story-mode.png` | a Story mode mission, for example chapter 1 (the capsules on MUTE CITY) | 16:9 | Screenshots |
| 7 | `garage.png` | Customize > Garage with a machine built from parts (or the F-ZERO shop) | 16:9 | Screenshots |
| 8 | `time-attack-ghost.png` | Time Attack against your saved ghost (or a replay with a live camera) | 16:9 | Screenshots |
| 9 | `ingame-menu.png` | the in-game menu (F1), Graphics page, over a paused race | 16:9, system screenshot of the window (see "How to capture") | Screenshots (the table) |
| 10 | `fps-counter.png` | a crop of the window's top right corner with the frame-rate counter ("FPS + details") during a race at an unlocked frame rate | Frame rate Unlocked (the display's rate), counter shown; system screenshot | Screenshots (half width, the last picture) |
| 11 | `launcher-graphics.png` | the launcher's Graphics page scrolled to its lower groups (Anti-aliasing and sharpening, Textures and models, Colour and effects; real, made with `--ui-dump`) | defaults, 1280 x 720, a `--ui-script` (`page graphics`, `frames 3`, `click graphics.console_colour`, `frames 2`, `key Escape`, `frames 4`, `dump launcher-graphics`: the click scrolls the page, Escape closes the list it opened) | Screenshots (the table, next to shot 9) |
| 12 | `launcher-controls.png` | the launcher's Controls page with keys held: the live controller picture shows the stick and the A button | `--ui-dump` with a `--ui-script` (`page controls`, `hold X`, `hold Right`, `hold Up`, `frames 4`, `dump launcher-controls`) | Controls and hotkeys |
| 13 | `launcher-game.png` | the launcher's Game page at the first start (no game data yet) | `--ui-dump`, relative `--save` / `--data` names | Download and install > First start |
| 14 | `anti-aliasing-off-vs-on.png` | the same moment of a race without anti-aliasing and with it, side by side, cropped on a machine and the course's edges (railings, a fence), large enough that the stair-steps and their smoothing show | for example two dumps of the same frame (see "How to capture"): both settings off, and `--edge-smoothing ssaa4 --post-smoothing smaa` (Graphics > Edge smoothing Supersampling 4x, Post-process smoothing SMAA), both at `--scale 2`; the crops scaled up with sharp (nearest pixel) scaling | Screenshots (full width) |

Optional, later: the Game page after choosing a disc image (the green line naming the game, and the progress bar of
the extraction) could replace `launcher-game.png`; take it in a real window and make sure no folder path in it shows
private names. Moving pictures (for example unlocked frame rate against 60) cannot go into the repository (`.mp4` and
`.gif` are refused); a GitHub attachment in the README is the way for those.
