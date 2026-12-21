# Features

<!--
Maintainers: this page lists what a player gets today. When a version adds, removes or changes something a player
sees (a mode, a setting, its default, a hotkey, a file in the save folder), update it here, in README.md "Features"
(one line per area), in tools/package/HOW_TO_PLAY.txt and in docs/STATUS.md "Versions" in the same commit. A new
visible feature also gets a screenshot slot in docs/images/SCREENSHOTS.md. Keep the headings below stable so new items
slot in.
-->

### The whole game

Every mode of F-Zero GX runs natively, from the boot to the ending movies, and was checked mode by mode against the
original's rules and code.

| Mode | What you get |
|---|---|
| **Grand Prix** | the Ruby, Sapphire, Emerald, Diamond and AX cups, Novice to Master class, 30 machines on the track, the winning ceremony and the pilot interview; after a Master-class win the staff roll shows the six photos the game takes during the cup (one of each race and, after a five-race cup, one of the interview) |
| **Story mode** | all nine chapters with their movies, and the ending |
| **Time Attack** | course records, saved ghosts, racing against your own ghost, staff ghosts |
| **VS battle** | 2 players on a split screen, 3 or 4 players in quarters |
| **Practice** | practice runs on the courses |
| **Customize** | the garage (build a machine from parts), the F-ZERO shop (machines, parts, story chapters, AX courses, music, staff ghosts), the emblem editor |
| **Pilot profiles** | the pilots' biographies, their machines to turn and zoom, and the ending movies you have unlocked |
| **Replays** | save a race to the memory card and watch it again |
| **Records and options** | the course records and every OPTIONS screen (controller calibration, button customization, rumble, screen mode) |
| **Unlocks** | tickets, cups, classes, pilots, parts and movies unlock under the original's conditions ([list](STATUS.md#unlock-conditions)) |
| **Secrets** | every known button code (shop, records, gold parts), the hidden features (replay music on L / R, movie subtitles on Z, a spare machine for 5 knock-outs in a race) and the driving techniques snaking and spaceflying, each checked against the original ([list](STATUS.md#cheat-codes)) |
| **Movies and sound** | the story and ending movies play in a native movie player; music, voices and sound effects are mixed natively, with the console's reverb, chorus and delay |

### Launcher and in-game menu

- **The launcher** opens in the game's window before the game starts. Its pages: **Game** (your disc image, the
  game data, and whether the game keeps running or pauses while its window is not in front), **Graphics**,
  **Audio**, **Controls**, **Saves**, **Diagnostics**, **Hotkeys** and **About**. It works with the mouse, the
  keyboard or any connected gamepad. Untick "Show this launcher at start" to go straight into the game.
- **The in-game menu**: press **F1**, or on a gamepad hold **Back** and press **Start**, to open the same pages over
  the game. The game is paused while the menu is open: the picture stays, the sound and rumble stop, and the game goes
  on from there when you close it.
- **Most changes apply at once**, also in the middle of a race: controls, window, resolution, anti-aliasing, aspect
  ratio, frame rate, volume, the sound device (after a new anti-aliasing choice the race resumes once its graphics are
  ready, so in most cases without the pause of making graphics programs). When a sound device chosen by its name is
  unplugged, the default device plays until it is back, and then the sound goes back to it by itself (a device that
  comes back under another name, for example in another USB port, must be chosen again). The graphics API, the disc
  image and the game data folder need a restart, and the menu offers **Restart now**.
- All settings are plain text files in the save folder (`settings.ini`, `input.ini`, `memcard.ini`), which you can also
  edit while the program is closed: [SETTINGS.md](SETTINGS.md#settingsini-key-by-key) lists every key of
  `settings.ini`.

More: [SETTINGS.md](SETTINGS.md).

### Graphics

| Setting | Choices | Default |
|---|---|---|
| Graphics API | **Vulkan 1.3** or **OpenGL 4.1**. If the chosen one cannot start on your PC, the program uses the other one and tells you once. | Vulkan |
| Window mode | window, fullscreen or borderless fullscreen (**F11** switches) | window |
| Window size and display | any size, on any display | 1280 × 960, the primary display |
| Internal resolution | 1× (the console's 640 × 480) up to 8×, or automatic from the window's height | 2× |
| Scaling into the window | smooth, **smooth and even** (each window pixel the average of the picture pixels it covers: no uneven lines when the picture is shrunk a lot), or sharp (nearest pixel) | smooth |
| Edge smoothing | off, **MSAA** 2× / 4× / 8×, or **supersampling** 2× / 4× / 8× (also smooths the edges inside see-through textures such as fences and plants; costs more) | off |
| Post-process smoothing | off, **FXAA** or **SMAA**: smooths the finished picture; works together with edge smoothing | off |
| Sharpening | off, 5 % … 100 %: edges and fine detail stand out more, without halos; the same strength at every internal resolution | off |
| Texture filtering | as the game asks (trilinear), **bilinear** (the detail levels not blended) or **nearest** (pixelated up close); the 3D world only, never menus, text or the HUD | as the game asks |
| Texture sharpness | −2 … +2 detail levels in quarter steps: sharper shows finer texture detail farther away, softer smooths it | as the game asks |
| Anisotropic filtering | as the game asks (4× on track surfaces), off, 2×, 4×, 8× or **16×**: sharp textures on surfaces seen at a flat angle | as the game asks |
| Shadow quality | normal (follows the internal resolution), **high** (2×) or **very high** (4×): sharper machine shadows, and story chapter 2's boulder shadows at full resolution | normal |
| Brightness | −50 … +50: the picture brighter or darker, black and white stay | as the game |
| Console colours | off, or the GameCube's **6-bit colours with dithering** (an approximation) | off |
| Picture shape | keep its shape (black bars), or stretch to the window | keep its shape |
| Vertical sync | on or off | on |
| Aspect ratio | the game's own (4:3 / 16:9), 21:9, 32:9, or automatic (the window's shape): see [Wide and ultrawide screens](#wide-and-ultrawide-screens) | the game's own |
| Frame rate | 60 as on the console, or unlocked up to a limit: see [Frame rate](#frame-rate) | 60 |

Pictures stay sharp at every resolution: the console's deflicker filter, a vertical blur made for TV screens, is left
out. Every setting applies at once, also in a race from the in-game menu; sharpening and brightness show live over the
paused game while their slider is held. Every machine is drawn with the detail its size on the screen asks for, the
same on every PC. The OpenGL renderer uses newer OpenGL features where the driver has them and still runs on plain
OpenGL 4.1 drivers (without anisotropic filtering). What each setting costs:
[SETTINGS.md](SETTINGS.md#the-other-graphics-options-040). More: [RENDERER.md](RENDERER.md).

### Wide and ultrawide screens

- **Graphics > Aspect ratio**: 21:9, 32:9 or "Automatic (the window's shape)". Races then show more of the course at
  the sides instead of stretching the picture. This also works for split-screen VS races, story missions and replays.
  Any other shape can be written into `settings.ini` (`aspect_ratio = W:H`).
- **HUD position**: **Centered** keeps the speed meter, map, times and pilot faces in the 16:9 middle; **Screen edges**
  moves them out to the edges.
- Menus, movies and the screens before and after a race stay at 16:9 with black bars: their pictures are made for 16:9.
  The race photos of a Master-class staff roll show the race's middle 16:9 part, as the console would have taken them.
- The wider picture builds on the game's own Wide Screen mode: choosing a wider aspect switches the game's
  OPTIONS > Screen Mode to Wide Screen. If you set the game back to Normal (4:3), the game's choice wins.
- Races, times, records, ghosts and replays are exactly the same as at 16:9.
- Limits: machines far out at the sides have no sparks and no shadow, and some particles appear only in the middle
  16:9 part (the game itself does not create them outside its view). The game's 4:3 mode is not widened.

More, with the known limits: [WIDESCREEN.md](WIDESCREEN.md).

### Frame rate

- **Graphics > Frame rate**: "60 (as the console)" or "Unlocked, up to the limit". Unlocked draws extra in-between
  pictures during races. The limit is the display's refresh rate (the default) or 120, 144, 165, 240 or 360 pictures a
  second (any value from 30 to 1000 in `settings.ini`). With vertical sync off, G-Sync and FreeSync displays show every
  picture as it comes.
- The game itself still runs 60 steps a second, as on the console, so races, times, records, replays and ghosts are
  exactly the same as at 60.
- Moving smoothly at unlocked rates: the camera, the machines and ghosts with their jet flames, shadows, sparks, boost
  arcs and smoke, the name plates over the machines, the chaser arrow, moving course objects and obstacles, the start
  countdown, lens flares and scrolling textures. The HUD, the menus, the movies, the heat-haze ring of a boost,
  full-screen effects, flip-book animations and the shapes of electric arcs still change 60 times a second.
- **Frame-rate counter** (**F10**, or Graphics > Frame-rate counter; off by default): the pictures shown a second and,
  with "FPS + details", the game's own frames a second, the time one game frame takes, the internal resolution, the
  anti-aliasing in use when it is on (for example "MSAA 4x+FXAA") and the graphics API, in a corner of the window of
  your choice (top right by default). It never appears in screenshots or problem reports.

More: [FRAMERATE.md](FRAMERATE.md).

### Controls

| | Default |
|---|---|
| **4 controller ports**: keyboard and gamepads (Xbox, PlayStation, Switch Pro and most other gamepads SDL knows). A gamepad goes to the next free port when it is plugged in. | keyboard and the first gamepad on controller 1 |
| **Older gamepads (DirectInput)**: also finds generic PC gamepads in D-input mode, many arcade sticks, wheels and GameCube-to-USB adapters in PC mode. On some PCs it makes the controls pause for a moment when Windows reports a device change. | off |
| **Every input can be changed**: two keys and one gamepad input for each GameCube button, stick direction and trigger. Click it and press the new key or button. | [below](#the-default-controls) |
| **Stick dead zone**, how far the analog L / R must be pressed to click, **rumble** and its strength (with a Test button) | 10 %, 95 %, rumble on at 75 % |
| **Live controller picture**: what the game receives, while you set it up; with the mouse pointer moved onto it, a gamepad's buttons only light it up (a button test that does not move through the menu) | |
| **Hotkeys**: in-game menu, frame-rate counter, fullscreen, problem report (with `--problem-reports`), and the gamepad combination for the menu | F1, F10, F11, F12; Back + Start |

#### The default controls

Change them on the launcher's Controls page.

| GameCube | Keyboard (controller 1) | Gamepad | In a race (the game's default) |
|---|---|---|---|
| A | X or Space | bottom face button | accelerate |
| B | Z | left face button | air brake |
| X | C | right face button | side attack (with the stick pushed hard to a side) |
| Y | S | top face button | boost |
| Z | D | right shoulder button | spin attack (while steering) |
| L / R | Q / W | left / right trigger (analog) | slide left / right |
| Start | Enter | Start | pause |
| Control stick | arrow keys | left stick | steer (up / down: the center of gravity in jumps) |
| C-stick | I (up), K (down), J (left), L (right) | right stick | |
| D-pad | T (up), G (down), F (left), H (right) | D-pad | up / down: change the view |

What each button does in a race is the game's own; its OPTIONS > Controller > Customize shows (and can change) it.

More: [INPUT_AND_SAVES.md](INPUT_AND_SAVES.md).

### Saves and backups

- **Memory cards** in slots A and B are folders of `.gci` save files (`save\card_a`, `save\card_b`). New cards have
  251 blocks (16 Mbit) unless you choose another size on the Saves page.
- **Backups**: the last 3 versions of every save are kept (none to 20 on the Saves page, up to 100 in
  `memcard.ini`).
- **Damaged saves are repaired.** Every save is checked when the game loads or writes it, and all saves are checked
  at the next start after a crash. A damaged save is put back from its newest backup, and a message says which save it
  was. You can pick an older backup there instead. The damaged file is never deleted: it stays next to the save as
  `*.bad`.
- **Restore any earlier version** yourself, also a ghost or replay you deleted: on the launcher's Saves page
  ("Restore an earlier version..."), with `Restore a save backup.bat` in the play folder, or with
  `ProjectZero.exe --restore-saves`. The version it replaces is kept as a backup, so nothing is lost.
- **Import saves from a GameCube or Dolphin (experimental)**: game data, garage, ghosts, emblems and replays of the US
  version as `.gci` files, on the launcher's Saves page ("Import .gci files...") or with `ProjectZero.exe
  --import-save FILE`. They are converted onto memory card A; a save it replaces is kept as a backup, and your stick
  calibration stays as it is here. A ghost or replay made on a console was not tried yet.
- The `.gci` files use the standard container, but most of the game data inside is stored in the PC's byte order.
  They are Project Zero's own saves: saves from a GameCube or Dolphin are converted by the import, and there is no way
  back to a GameCube.

More: [INPUT_AND_SAVES.md](INPUT_AND_SAVES.md).

### Where your files are

Everything stays in the `ProjectZero` folder, next to `ProjectZero.exe` (on Linux: next to `ProjectZero`; on macOS: in
`~/Library/Application Support/Project Zero`, and the licences inside the app; the paths below then use `/`):

| Path | What |
|---|---|
| `data\` | the game data extracted from your disc |
| `save\settings.ini`, `save\input.ini`, `save\memcard.ini` | the settings, the controls and the memory card slots (plain text) |
| `save\card_a\`, `save\card_b\` | the memory cards: game data, ghosts, replays, garage machines, emblems |
| `save\backups\` | earlier versions of every save; `Restore a save backup.bat` (on Linux `restore-save-backup.sh`) puts one back |
| `save\logs\`, `save\reports\` | session logs; problem, crash and hang reports |
| `licenses\` | the licence texts of the program and of the code from other projects in it |

Updating keeps the `data` and `save` folders as they are ([the README](../README.md#where-your-files-are-and-updating)).

### When something goes wrong

- **F12 makes a problem report** when the game is started with `--problem-reports` (1.0.1: off without it, and then
  the game keeps nothing of the last moments in memory): a folder with a screenshot, the pictures and the sound of the
  last 30 seconds, your controller input of the last 2 minutes (as an input script), what the game was doing, the log,
  your settings and a copy of your saves. The game keeps running; a small square in the corner turns from yellow to
  green when it is saved.
- **Every session writes a log** (the newest 20 are kept): the program opens no text window, its messages go into
  the log. The window title shows the program's version.
- **Crash and hang reports are automatic**: if the game crashes, or shows no new picture for 10 seconds, it saves a
  report folder with what is needed to find the cause and tells you where it is.
- **Short stalls are logged** with what the game waited for and, in the detailed lines, the five busiest other
  programs (only program names; the Diagnostics page can turn the names off).
- **A clear message instead of a crash** on a processor without FMA3, or when neither Vulkan 1.3 nor OpenGL 4.1 can
  start.

More: [DIAGNOSTICS.md](DIAGNOSTICS.md). How to report a problem: [the README](../README.md#problems-and-reporting).

### Your disc image

Project Zero reads the USA disc of F-Zero GX (`GFZE01`, revision 0) as `.iso`, `.gcm` or `.ciso`; other regions and
revisions are refused.

**Should work with these hashes.** The verified dump of the USA disc (revision 0, `DL-DOL-GFZE-USA`) as listed on
[redump.org](http://redump.org/disc/1555/):

| size | CRC-32 | MD5 | SHA-1 |
|---|---|---|---|
| 1,459,978,240 bytes | `3186fcbe` | `81293462cf48c6a482c33e25c4097ac0` | `cc3beb4ae027eae208d4ffb00eaa13674f56d25e` |

**Tested on these hashes.** Project Zero is developed and tested with this disc image:

| image | size | MD5 | SHA-256 |
|---|---|---|---|
| `.ciso` | 1,438,679,616 bytes | `b07595a271c8edf889feaaec9b98a070` | `3d45ca0cdd5ed408c4dd417bc0a1691ef48b7d59fab123963bd9e934be6ee91e` |
| the same `.ciso` expanded to a full `.iso` | 1,459,978,240 bytes | `1363eac8a80f12817778d3d0d4a55f15` | `eddaf4d13ef7a1ffd813d344fa5d3ab3b74b06b3557b54922ad999cd3fa9e2c6` |

The tested `.ciso` leaves out 11 unused 2 MiB blocks of the disc (they read back as zeros), and a `.ciso` file's own
checksum depends on the program that made it. To check a file: `certutil -hashfile <your image> MD5` (or `SHA1`,
`SHA256`); the program also checks the disc itself at the first start.

### For developers

- **Scripted input**: `--input FILE` plays the controllers from a script (`src/app/input_script.h`), with waits for
  game events (`!wait-...`) and development commands such as `!unlock-all` (`src/app/dev_commands.c`).
  `tests/scenarios` holds about 140 of them (and `tests/scenarios/sweep` 46 breadth runs of hours); most carry
  `# expect:` lines that the tests check in the output.
- **Deterministic headless runs**: `--headless --virtual-time` runs without a window or sound on a virtual clock; two
  runs give byte-identical saves, pictures and sound ([ARCHITECTURE.md](ARCHITECTURE.md#time)).
- **Capture and measure**: `--dump DIR` (frames as PNG), `--audio-out FILE` (the mixed sound as WAV), `--perf` and
  `--perf-csv FILE` (frame timing), `--mem-log FILE` (memory and resources).
- **The game state, frame by frame**: `--state-log` and `--race-input` with `tools/test/state_log.py`
  ([TESTING.md](TESTING.md#the-state-log)). The original game's state digests of 34 races are in the repository
  (recorded from the original game's code with a development tool that is not published): the ctest
  `parity_state_log` checks 600 frames of a time attack race against them (quick tier), and the ctests
  `parity_digest_<scenario>` check the 33 races of the two sweeps (every other course and the story missions) frame by
  frame (long group).
- **Launcher pictures without a window**: `--ui-dump DIR` draws the launcher's pages as PNG files.
- **No-regression check of the Vulkan pictures**: `tools/render/vk_guard.py` ([RENDERER.md](RENDERER.md)).
- **The extractor on its own**: `fzgx-extract <disc image> <output folder>`, or `fzgx-extract --verify <disc image>`.
- Building: [BUILDING.md](BUILDING.md); the tests: [TESTING.md](TESTING.md); how the program is built inside:
  [ARCHITECTURE.md](ARCHITECTURE.md).

`ProjectZero.exe --help` lists every option; [SETTINGS.md](SETTINGS.md#command-line) explains them.
