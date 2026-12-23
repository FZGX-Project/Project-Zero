<!--
README.md is the repository's landing page on GitHub, written for players: what the program is, how to get it, start
it and report a problem. Everything detailed lives in docs/ (FEATURES, SETTINGS, BUILDING, TESTING, ARCHITECTURE, ...)
and is linked from here. Maintainers: describe only what the current code does: no plans, no version schedule, no private paths or names, no badges.
- When a version adds, removes or changes something a player sees, update "Features" here (one line per area),
  docs/FEATURES.md, tools/package/HOW_TO_PLAY.txt and docs/STATUS.md "Versions" in the same commit (docs/CODING.md).
- Every new version: "Latest version" under "Download and install".
- Screenshots: docs/images/SCREENSHOTS.md lists every picture slot and how to swap a placeholder for the real PNG.
-->

<h1 align="center">Project Zero</h1>

<p align="center">
  <strong>F-Zero GX, decompiled and rebuilt as a native PC game.</strong>
</p>

<p align="center">
  <!-- SHOT hero-race.png: a Grand Prix race inside the pack of 30 machines, 16:9 (docs/images/SCREENSHOTS.md #1) -->
  <img src="docs/images/hero-race.png" width="100%" alt="Screenshot: a Grand Prix race with 30 machines">
</p>

> [!IMPORTANT]
> **You need your own copy of the game.** Project Zero plays F-Zero GX for the Nintendo GameCube, USA release
> (`GFZE01`). At the first start it asks for your own, legally obtained disc image, checks it, and extracts what it
> needs into a folder on your computer. Pictures, models, sounds, music, movies, courses and the game's long texts
> (pilot biographies, story and interview texts) are read from your own disc.
>
> F-Zero is a trademark of Nintendo. Project Zero is a fan project and is not affiliated with or endorsed by Nintendo,
> SEGA or Amusement Vision.

## What is Project Zero?

Project Zero is a native PC port of F-Zero GX, made by decompiling the game: its code was turned back from the disc's
GameCube program into C source code, and that source code is built as a normal Windows, Linux or macOS program. It is **not an
emulator**: nothing imitates a GameCube. The game draws with Vulkan or OpenGL, plays every mode of the original, and
adds PC options such as higher resolutions, ultrawide screens, anti-aliasing and unlocked frame rates, while races,
times, ghosts and replays stay exactly as on the console.

## Features

- **The whole game**: Grand Prix (every cup and class, the ceremonies and interviews), Story mode with its movies,
  Time Attack with ghosts, VS battle for 2 to 4 players, Practice, the garage, the shop, the emblem editor, pilot
  profiles, replays, every unlock and every known secret code.
- **Graphics**: Vulkan or OpenGL, internal resolution up to 8×, MSAA, supersampling, FXAA and SMAA, sharpening,
  texture filtering, sharper shadows, brightness, fullscreen or window of any size.
- **Wide screens**: 21:9, 32:9 or the window's own shape in races, with the HUD centered or at the edges.
- **Unlocked frame rates** up to your display's refresh rate (or a limit you choose), with a frame-rate counter.
- **Launcher and in-game menu**: every setting before the game starts and over the paused game (F1); most changes apply
  at once.
- **Controls**: four controller ports, keyboard and gamepads, every input can be changed, rumble.
- **Saves**: memory cards as folders of save files, automatic backups, damaged saves repaired, earlier versions can be
  restored; GameCube and Dolphin saves can be imported (experimental).
- **Problem reports** with one key (F12), when you start the game with `--problem-reports`, and automatic crash reports.

All of it in detail: [docs/FEATURES.md](docs/FEATURES.md).

## What you need

<table>
  <tr>
    <th></th>
    <th align="center">Windows</th>
    <th align="center">Linux</th>
    <th align="center">macOS (experimental)</th>
  </tr>
  <tr>
    <th align="center">Operating system</th>
    <td align="center">Windows 11</td>
    <td align="center">• Linux on x86-64 with glibc 2.39+.<br>• Steam Deck (SteamOS 3).<br>• Ubuntu 24.04+ and its family (Pop!_OS 24.04+, Linux Mint 22+)</td>
    <td align="center">macOS 14 or newer on a Mac with Apple Silicon</td>
  </tr>
  <tr>
    <th align="center">Processor</th>
    <td align="center">x86-64 with FMA3: Intel Core from 2013+, AMD from 2012+. Without FMA3 the program says so and stops.</td>
    <td align="center">x86-64 with FMA3: Intel Core from 2013+, AMD from 2012+. Without FMA3 the program says so and stops.</td>
    <td align="center">any Apple Silicon chip (no Intel)</td>
  </tr>
  <tr>
    <th align="center">Graphics</th>
    <td align="center">A driver with Vulkan 1.3, or OpenGL 4.1 (Please install the newest driver for your graphics card)</td>
    <td align="center">A driver with Vulkan 1.3, or OpenGL 4.1 (Please install the newest driver for your graphics card)</td>
    <td align="center">Macs from late 2020+ should run the game</td>
  </tr>
  <tr>
    <th align="center">Disk space</th>
    <td align="center" colspan="3">about 1.4 GB for the game data</td>
  </tr>
  <tr>
    <th align="center">The game</th>
    <td align="center" colspan="3">your own F-Zero GX disc image, USA (<code>GFZE01</code>, revision 0), as <code>.iso</code>, <code>.gcm</code> or <code>.ciso</code></td>
  </tr>
  <tr>
    <th align="center">Controls</th>
    <td align="center" colspan="3">Keyboard, and/or up to four gamepads</td>
  </tr>
</table>

The Linux download is built for the systems above (glibc 2.39 or newer). On an older Linux you can
[build the game from source](docs/BUILDING.md#linux-development) instead (untested): among other tools it needs
clang 18 or newer, which an older system may not have as a package.

Compressed image formats (`.rvz`, `.gcz`, `.wia`) are not read: convert them to a plain `.iso` first. Other regions
and revisions of the disc are refused.

The disc image hashes the program is made for and was tested with: [FEATURES.md](docs/FEATURES.md#your-disc-image).

## Download and install

**Latest version:** 1.0.1

**On Windows:**

1. Download `ProjectZero-<version>-windows-x64.zip` from the
   [Releases page](https://github.com/FZGX-Project/Project-Zero/releases).
2. Extract the whole zip (right-click it, **Extract All...**) to a folder you can write to, for example
   `C:\Games`: not into Program Files, and better not into a folder OneDrive keeps in sync. You get a folder
   `ProjectZero` with `ProjectZero.exe`, `SDL3.dll`, `HOW_TO_PLAY.txt`, `Restore a save backup.bat` and a `licenses`
   folder, and no game data files.
3. Double-click **`ProjectZero.exe`**.

> [!NOTE]
> The program is not signed. At the first start Windows may show "Windows protected your PC": click **More info**,
> then **Run anyway**. The `.bat` file may get the same warning.

**On Linux and the Steam Deck:**

1. Download `ProjectZero-<version>-linux-x86_64.tar.gz` from the
   [Releases page](https://github.com/FZGX-Project/Project-Zero/releases).
2. Extract the whole archive to a folder you can write to, for example `~/Games` (in the file manager: right-click it,
   **Extract > Extract archive here**; or `tar -xzf ProjectZero-<version>-linux-x86_64.tar.gz` in a terminal). You
   get a folder `ProjectZero` with the program `ProjectZero`, `lib/libSDL3.so.0`, `HOW_TO_PLAY.txt`,
   `restore-save-backup.sh`, `add-to-menu.sh`, `ProjectZero.png` and a `licenses` folder, and no game data files.
3. Start **`ProjectZero`** (click it in the file manager, or `./ProjectZero` in a terminal in the folder). On a Steam
   Deck, do the first start in Desktop Mode.

`add-to-menu.sh` puts the game into your desktop's application menu. On the Steam Deck, add `ProjectZero` to Steam with
**Add a Non-Steam Game** (choose "All Files" in the file picker: the program has no file ending) and play it in Game
Mode. Linux's `HOW_TO_PLAY.txt` explains both.

**On a Mac (Apple Silicon, experimental):**

> [!WARNING]
> macOS support is experimental: tests could only be made on a MacBook Neo, where performance is minimal.

1. Download `ProjectZero-<version>-macos-arm64.zip` from the
   [Releases page](https://github.com/FZGX-Project/Project-Zero/releases) and open it. You get a folder `ProjectZero`
   with `ProjectZero.app`, `HOW_TO_PLAY.txt` and a `licenses` folder, and no game data files.
2. Move **`ProjectZero.app`** where you like, for example into the Applications folder, and open it.

> [!NOTE]
> The app is not signed with a paid Apple developer account, so macOS stops it the first time. Click **Done**, open
> **System Settings > Privacy & Security**, scroll down to the line about ProjectZero and click **Open Anyway**.

### First start

<p align="center"><img src="docs/images/launcher-game.png" width="80%" alt="The launcher's Game page at the first start, before the game data is extracted"><br><sub>The Game page at the first start</sub></p>

1. The launcher opens. On the **Game** page, click **Browse...** next to "Disc image" and choose your disc image. The
   launcher says whether it is F-Zero GX for the USA.
2. Click **Extract the game data**. The data is extracted once into the `data` folder next to the program (on a Mac
   into your Library folder; about 1.4 GB, under a minute).
3. Click **Start game**. It stays grayed out until the game data is there.

> [!TIP]
> If the game does not start, or shows wrong pictures, try OpenGL: **Graphics > Graphics API** in the launcher. If the
> window does not even open, write `backend = opengl` under `[graphics]` in `save\settings.ini` (on Linux
> `save/settings.ini`). On Linux, Vulkan is the faster one: keep OpenGL for when Vulkan does not work.

On a MacBook, hold **fn** for the F keys.

`HOW_TO_PLAY.txt` in the folder is the full player guide. Every setting is explained in
[docs/SETTINGS.md](docs/SETTINGS.md).

## Controls and hotkeys

<p align="center"><img src="docs/images/launcher-controls.png" width="80%" alt="The launcher's Controls page with the live controller picture"><br><sub>The Controls page: every input can be changed; on the right, what the game receives right now</sub></p>

The default keys and gamepad buttons, and what each does in a race:
[FEATURES.md](docs/FEATURES.md#the-default-controls).

| Hotkey | Action |
|---|---|
| **F1** (gamepad: hold **Back**, press **Start**) | the in-game menu: every setting over the paused game |
| **F10** | frame-rate counter on / off |
| **F11** | fullscreen on / off |
| **F12** | problem report (only with `--problem-reports`) |

## Where your files are, and updating

Everything stays in the `ProjectZero` folder, next to the program (`ProjectZero.exe`, on Linux `ProjectZero`): the
game data in `data`, your settings, saves, backups, logs and reports in `save`. On a Mac both folders are in
`~/Library/Application Support/Project Zero` (in the Finder: **Go > Go to Folder...**). Every file and folder:
[FEATURES.md](docs/FEATURES.md#where-your-files-are).

**Updating:** extract the new release's zip (on Linux its `.tar.gz`) into the folder that holds your `ProjectZero`
folder; on a Mac, replace `ProjectZero.app`. The program files are replaced; the `data` and `save` folders stay as they
are. Saves are the same on Windows, Linux and macOS: a `save` folder can be copied from one to the other.

## Known limitations

- **Systems**: Windows 11, 64-bit; Linux on x86-64, tested on the Steam Deck and on a desktop PC with Pop!_OS (other
  distributions of the same age should work, but were not tested); macOS on Apple Silicon is experimental: tests
  could only be made on a MacBook Neo, where performance is minimal (other Macs should work, but were not tested).
  Intel Macs are not supported.
- **macOS**: as on Linux, a hang report has no stack of the game's thread and the short stalls are not logged.
- **Linux**: OpenGL needs more of the graphics card than Vulkan does (Vulkan is the default); with an NVIDIA card, a
  high internal resolution on a wide screen and an unlocked frame rate, OpenGL can slow down a little on the start
  grid of a Grand Prix. A hang report on Linux has no stack of the game's thread, and the short stalls are not
  logged ([details](docs/DIAGNOSTICS.md)).
- **Only the USA disc** (`GFZE01`, revision 0); other regions and revisions are refused.
- **Wide screens**: machines far out at the sides have no sparks and no shadow, and some particles appear only in the
  middle 16:9 part. Menus, movies and the screens around a race stay 16:9; the game's 4:3 mode is not widened
  ([details](docs/WIDESCREEN.md#known-limitations)).
- **Unlocked frame rates**: the HUD, the menus, the movies and some effects still change 60 times a second
  ([details](docs/FRAMERATE.md#for-players)).
- **OpenGL**: with an unlocked frame rate, the title screen's demo race and the course view before a countdown can use
  up to about 1.4 GB more memory for a while ([P-922](docs/PROBLEMS.md#p-922)); at internal resolution 6× with a 32:9
  picture, the end of each Grand Prix race has one slow frame ([P-002](docs/PROBLEMS.md#p-002)); supersampling 4× can
  end with a hang report when several copies of the program run at once ([P-950](docs/PROBLEMS.md#p-950)).
- **The gamepad's Back + Start** usually also gives the game its Start press: in a race the game's own pause screen
  opens behind the menu. F1, or the Guide button chosen on the Hotkeys page, does not do that
  ([P-970](docs/PROBLEMS.md#p-970)).
- **Moving the sound to another device** (choosing another one, unplugging it or plugging it back in) holds the game
  for a moment, up to about 0.3 s ([P-980](docs/PROBLEMS.md#p-980)).
- **Saves**: importing GameCube and Dolphin saves is experimental (a ghost or replay made on a console was not tried),
  and Project Zero's saves cannot be taken back to a GameCube.

## Problems and reporting

- **F12** saves a problem report into `save\reports` (on Linux and macOS `save/reports`) when the game was started
  with `--problem-reports`; without it (from 1.0.1, the default) F12 does nothing, and the game keeps no pictures, sound
  or input of the last moments in memory. Crash and hang reports are saved there by themselves (with the pictures,
  sound and input only with `--problem-reports`). Every session writes a log into `save\logs` (`save/logs`). What they hold: [docs/DIAGNOSTICS.md](docs/DIAGNOSTICS.md).
- Report a problem on [GitHub Issues](https://github.com/FZGX-Project/Project-Zero/issues): what you did, what you
  saw, and the program's version (the window title or the launcher's About page). There is no promise of an answer or
  a fix.

> [!WARNING]
> **Issues are public: everyone can read what you attach.** The session log names the program's folders (with your
> Windows user name when the folder is inside your user folder) and, if you turned on "Name other programs" on the
> Diagnostics page (off by default from 1.0.1), other programs running on your PC. A problem report folder also holds a screenshot, the pictures
> and sound of the last 30 seconds, your controller input, your settings (`settings.ini` holds your disc image's
> path, which may contain your user name) and a copy of your saves (with your pilot name). A crash or hang folder
> holds what happened (with the program's folder), what the game was doing, the log, the pictures, sound and input (with
> `--problem-reports`), a
> list of every module loaded into the game (other programs' too, whatever the setting) and a minidump (a copy of part
> of the program's memory, which can contain anything the program had in memory), but no settings and no saves. Look through a folder first and attach
> only what you are fine with everyone seeing: often the session log alone is enough.

## Documentation

| Document | What it covers |
|---|---|
| [FEATURES.md](docs/FEATURES.md) | everything a player gets, in detail |
| [SETTINGS.md](docs/SETTINGS.md) | the launcher, the in-game menu, `settings.ini` key by key, the command line |
| [INPUT_AND_SAVES.md](docs/INPUT_AND_SAVES.md) | controllers, memory cards, backups, restoring and importing saves |
| [WIDESCREEN.md](docs/WIDESCREEN.md) and [FRAMERATE.md](docs/FRAMERATE.md) | wide screens; fixed 60 and unlocked frame rates |
| [DIAGNOSTICS.md](docs/DIAGNOSTICS.md) | session logs, problem reports, crash and hang reports |
| [PROBLEMS.md](docs/PROBLEMS.md) | the problems found by the tests, fixed or still not fixed |
| [BUILDING.md](docs/BUILDING.md) and [TESTING.md](docs/TESTING.md) | building from source; the tests |
| [ARCHITECTURE.md](docs/ARCHITECTURE.md) | how the port works inside, and the repository's layout |
| [STATUS.md](docs/STATUS.md) | versions, numbers, cheat codes, unlock conditions |
| [CREDITS.md](docs/CREDITS.md) | references and credits |

## Building from source

The build needs llvm-mingw's clang, CMake, Ninja, the Vulkan SDK and SDL3 on Windows; clang, CMake, Ninja, the
Vulkan headers and SDL3 on Linux; and Apple's command line tools, CMake, Ninja, the Vulkan SDK and SDL3 on macOS: step
by step in [docs/BUILDING.md](docs/BUILDING.md). Build from a git clone of a release's tag: a build of a source archive (a zip of
the repository without git) shows `nogit` as its version. This repository does not take outside contributions or pull
requests; you are welcome to fork it and make your own changes under the [GPL-2.0](LICENSE)
([CONTRIBUTING.md](CONTRIBUTING.md)).

## Screenshots

<table>
  <tr>
    <td width="50%" align="center"><!-- SHOT versus-4p.png (docs/images/SCREENSHOTS.md #5) -->
      <img src="docs/images/versus-4p.png" alt="Screenshot: VS battle with four players on one screen"><br><sub>VS battle: up to four players on one screen</sub></td>
    <td width="50%" align="center"><!-- SHOT story-mode.png (docs/images/SCREENSHOTS.md #6) -->
      <img src="docs/images/story-mode.png" alt="Screenshot: a Story mode chapter"><br><sub>Story mode: all nine chapters and their movies</sub></td>
  </tr>
  <tr>
    <td width="50%" align="center"><!-- SHOT garage.png (docs/images/SCREENSHOTS.md #7) -->
      <img src="docs/images/garage.png" alt="Screenshot: the garage, building a machine from parts"><br><sub>The garage: build your own machine from parts</sub></td>
    <td width="50%" align="center"><!-- SHOT time-attack-ghost.png (docs/images/SCREENSHOTS.md #8) -->
      <img src="docs/images/time-attack-ghost.png" alt="Screenshot: Time Attack against a saved ghost"><br><sub>Time Attack: race against your own ghost</sub></td>
  </tr>
  <tr>
    <td width="50%" align="center"><!-- SHOT ingame-menu.png (docs/images/SCREENSHOTS.md #9) -->
      <img src="docs/images/ingame-menu.png" alt="Screenshot: the in-game menu over the paused game"><br><sub>The in-game menu over the paused game (F1)</sub></td>
    <td width="50%" align="center">
      <img src="docs/images/launcher-graphics.png" alt="The launcher's Graphics page"><br><sub>The launcher before the game starts (Graphics page)</sub></td>
  </tr>
</table>

<p align="center"><!-- SHOT race-ultrawide-21x9.png (docs/images/SCREENSHOTS.md #2) -->
  <img src="docs/images/race-ultrawide-21x9.png" width="100%" alt="Screenshot: a race at 21:9 with the HUD centered"><br><sub>Ultrawide 21:9, the HUD centered</sub></p>

<p align="center"><!-- SHOT race-32x9-hud-edges.png (docs/images/SCREENSHOTS.md #3) -->
  <img src="docs/images/race-32x9-hud-edges.png" width="100%" alt="Screenshot: a race at 32:9 with the HUD at the screen edges"><br><sub>Super ultrawide 32:9, the HUD at the screen edges</sub></p>

<p align="center"><!-- SHOT resolution-1x-vs-4x.png (docs/images/SCREENSHOTS.md #4) -->
  <img src="docs/images/resolution-1x-vs-4x.png" width="100%" alt="Screenshot: the same moment at 1x and 4x internal resolution"><br><sub>The same moment at the console's resolution (1×) and at 4×</sub></p>

<p align="center"><!-- SHOT anti-aliasing-off-vs-on.png (docs/images/SCREENSHOTS.md #14) -->
  <img src="docs/images/anti-aliasing-off-vs-on.png" width="100%" alt="Screenshot: the same moment without and with anti-aliasing"><br><sub>Without and with anti-aliasing</sub></p>

<p align="center"><!-- SHOT fps-counter.png (docs/images/SCREENSHOTS.md #10) -->
  <img src="docs/images/fps-counter.png" width="50%" alt="Screenshot: the frame-rate counter in the corner of the window"><br><sub>The frame-rate counter (F10) at an unlocked frame rate</sub></p>

## Credits

Project Zero bundles volk, Vulkan Memory Allocator, Dear ImGui, pl_mpeg, the GameCube processor's estimate tables from
the Dolphin emulator, FXAA 3.11 (NVIDIA, from Falcor) and SMAA, and ships SDL3 (on macOS also MoltenVK); their licences are in the `licenses`
folder and on the launcher's About page. The knowledge it builds on (names, file formats, behavior) comes from the
F-Zero GX community and other projects. All of them, with links: [docs/CREDITS.md](docs/CREDITS.md) and
[third_party/README.md](third_party/README.md).

## License and legal

Copyright (C) 2026 FZGX-Project.

The code in this repository is licensed under the **GNU General Public License, version 2** (see [LICENSE](LICENSE)).
Bundled third-party libraries keep their own licenses (see `third_party/`). The source code of every release is its
tag in this repository: https://github.com/FZGX-Project/Project-Zero.

F-Zero and F-Zero GX are trademarks of Nintendo. Project Zero is not affiliated with or endorsed by Nintendo, SEGA or
Amusement Vision. You need your own legally obtained copy of the game. Pictures, models, sounds, music, movies, courses
and the game's long texts (pilot biographies, story and interview texts) are read from your own disc. The program
itself contains the game's menu texts and number tables, as decompiled code.

> [!NOTE]
> **Made with AI assistance.** The decompilation and the port were written by AI agents (Anthropic's Claude), directed
> and heavily and intensely play-tested by the project's maintainer; those commits carry a `Co-Authored-By` line.
> Nothing is taken on trust: every function was written against the original's assembly and reviewed again, tests
> check the running game's state against the original's frame by frame, and the tests play every mode.
