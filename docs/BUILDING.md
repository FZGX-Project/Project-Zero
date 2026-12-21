# Building from source

How to build `ProjectZero.exe` yourself and make a folder to play from: Windows x64, with clang from llvm-mingw. The
other systems have their own parts below: [Linux](#linux-development) and [macOS](#macos). Players who only want to
play take the ready-made download from the repository's Releases page instead
([README](../README.md#download-and-install)).

## What you need

| Tool | Needed for | Known to work |
|---|---|---|
| [llvm-mingw](https://github.com/mstorsjo/llvm-mingw) (UCRT, x86_64) | the compiler (`clang`, `clang++`); it also brings the OpenGL header and `llvm-strip`, `llvm-readobj` and `llvm-strings` for the play folder (and the licence notices of its runtime and OpenGL headers) | 20261006 (clang 23.1.3) |
| [CMake](https://cmake.org) 3.28 or newer | the build | 4.4.4 |
| [Ninja](https://ninja-build.org) | the build (the presets use it) | 1.13.2 |
| [Vulkan SDK](https://vulkan.lunarg.com) (LunarG) | the Vulkan headers and `glslc`, which compiles the shaders (the build stops without it); `glslangValidator` checks the OpenGL shaders when it is there; the play folder takes the Vulkan headers' licence notice from it | 1.4.363.0 |
| [SDL3](https://github.com/libsdl-org/SDL/releases), the MinGW development package (`SDL3-devel-<version>-mingw.zip`) | window, input and sound; the play folder takes `SDL3.dll` and its licence text from it | 3.4.18 |
| [Git](https://git-scm.com) for Windows | the source, the version stamp (without git the version says `nogit`) and Git Bash for the play-folder script | |
| Python 3 (optional, standard library only) | some tests; without it they are left out | |

Everything else (volk, Vulkan Memory Allocator, Dear ImGui, pl_mpeg, the GameCube processor's estimate tables, FXAA
and SMAA) is in `third_party/`; the build downloads nothing.

**Build from a git clone.** The version stamp (the window title, the About page, the session log) comes from git: the
version, the commit and its date. A build of a source archive (a zip of the repository without its `.git` folder)
says `nogit` instead of the commit, and the play-folder script refuses to make a release folder from it. To build a
release, clone the repository and check out its tag (for example `git checkout v1.0.0`).

## Step by step

1. **Install the tools** above. Put llvm-mingw's `bin` folder **first** on your `PATH` (another `clang` found earlier,
   for example Visual Studio's, targets MSVC instead; the project is built and tested with llvm-mingw only), and CMake
   and Ninja too. The Vulkan SDK installer sets `VULKAN_SDK`; open a new terminal after installing it. Unpack SDL3
   anywhere, for example `C:\SDKs`.

   ```powershell
   # PowerShell, for this terminal (adjust the folders to where you put the tools)
   $env:PATH = "C:\Tools\llvm-mingw\bin;C:\Tools\cmake\bin;C:\Tools\ninja;$env:PATH"
   ```

2. **Get the source**:

   ```bash
   git clone https://github.com/FZGX-Project/Project-Zero.git
   cd Project-Zero
   git config core.hooksPath .githooks   # the guard that refuses game data in commits (once per clone)
   ```

3. **Configure** (point `CMAKE_PREFIX_PATH` at the `x86_64-w64-mingw32` folder inside the SDL3 package; an environment
   variable `SDL3_ROOT` naming that folder works too):

   ```bash
   cmake --preset windows-clang -DCMAKE_PREFIX_PATH=C:/SDKs/SDL3-3.4.18/x86_64-w64-mingw32
   ```

4. **Build**:

   ```bash
   cmake --build --preset windows-clang
   ```

   The program is `build/windows-clang/src/app/ProjectZero.exe`, with `SDL3.dll` copied next to it. The build gives no
   warnings; a new one is a mistake to fix.

5. **Make a play folder** (Git Bash, from the repository's folder; nothing else on the `PATH` is needed: the script
   takes `llvm-strip`, `llvm-readobj` and `llvm-strings` from the build's compiler folder):

   ```bash
   bash tools/package/make_play_folder.sh build/windows-clang C:/Games/ProjectZero
   ```

   It makes or updates the folder: it copies `ProjectZero.exe` (without its debug information), `SDL3.dll`,
   `HOW_TO_PLAY.txt` and `Restore a save backup.bat`, puts the licence texts into `licenses\`, and keeps the full
   program in `symbols\<build id>\` for reading crash reports (docs/DIAGNOSTICS.md "Reading a crash report"; the
   script never removes a symbols folder: delete those you no longer need by hand). Run it again after every build to
   update the folder: the `data` and `save` folders stay. With `--symbols <archive>` the full program goes to
   `<archive>/<build id>/` instead and the folder gets no `symbols\`.

   The folder of a release and its zip (needs a build of a committed tree from a git clone; the folder must be missing
   or empty, and with `--zip` it must be called `ProjectZero`, the zip's top folder):

   ```bash
   bash tools/package/make_play_folder.sh --release --symbols <archive> \
     --zip ProjectZero-<version>-windows-x64.zip build/windows-clang <empty folder>/ProjectZero
   ```

   `bash tools/package/make_play_folder.sh --help` explains both forms.

You can also start `ProjectZero.exe` from the build folder; it then keeps its `data` and `save` folders there (or
wherever `--data` and `--save` say).

## Other build options

- **Debug build**: `cmake --preset windows-clang-debug ...` and `cmake --build --preset windows-clang-debug`; the
  output goes to `build/windows-clang-debug/`. The default preset is RelWithDebInfo.
- **Only the disc extractor** (no SDL3 or Vulkan SDK needed): add `-DFZGX_BUILD_GAME=OFF`. The extractor is
  `build/<preset>/tools/extract/fzgx-extract.exe`.
- **The sweep tests** (breadth runs of hours): `-DFZGX_SWEEP_TESTS=ON`, in a build folder of its own
  ([TESTING.md](TESTING.md#the-tiers)).
- **The checking build** (AddressSanitizer, to find reads and writes past an object): `-DFZGX_SANITIZE=address` in a
  build folder of its own ([OUT_OF_BOUNDS.md](OUT_OF_BOUNDS.md)).
- The CMake target of the program is called `fzgx`; its file is `ProjectZero.exe`.
- A new `.c` file under `src/game` is picked up by the next build on its own; if a build does not see it, run the
  configure step (`cmake --preset windows-clang`) again.

## Common build problems

| Message | What to do |
|---|---|
| `glslc not found (Vulkan SDK)` | install the Vulkan SDK and open a new terminal, so that `VULKAN_SDK` is set |
| `Could not find a package configuration file provided by "SDL3"` | set `CMAKE_PREFIX_PATH` (or `SDL3_ROOT`) to the SDL3 package's `x86_64-w64-mingw32` folder; use the **mingw** package, not the VC one |
| `OpenGL backend: not built (no <GL/glcorearb.h>)` | the compiler is not llvm-mingw's clang (for example MSVC or clang-cl): put llvm-mingw's `bin` first on the `PATH` and configure again in a new build folder |
| warning: `has no #pragma clang section; menu modules keep their statics` | the C compiler is not clang: use llvm-mingw's clang |
| the window title says `nogit` | the source is not a git clone (or git is not on the `PATH`): clone the repository |
| ctest says "100% tests passed" but many tests were skipped | the game tests need `FZGX_DATA` ([TESTING.md](TESTING.md#running-the-tests)) |

## The automatic build (GitHub Actions)

`.github/workflows/windows.yml` runs for every push of a branch or a version tag (`v*`) of the public repository, or
when started by hand: it builds the program on GitHub's Windows machines and runs the `ci` tests, the tests that need
no game data and no graphics card ([TESTING.md](TESTING.md#the-tiers)). It keeps only the test results and logs,
for 7 days, never a program: players get the tested release from the Releases page, not a build of GitHub's.

- `tools/ci/fetch_tools.ps1` fetches the tools of the table above (llvm-mingw, CMake, Ninja, the SDL3 development
  package and the Vulkan SDK, at the versions in the "Known to work" column), each checked by its SHA-256; its header
  says how to run it against a folder of files you already have.
- `tools/ci/build_and_test.sh <build folder> <results folder>` is the build and test part. It runs the same on your PC
  (with the tools on the `PATH` and `SDL3_ROOT` and `VULKAN_SDK` set): it checks that no game data is in the
  repository, configures and builds with the `windows-clang` preset, refuses a version text with `-dirty`, runs
  `ctest -L "^ci$"` with every `FZGX_*` variable unset, and fails when a ci test was skipped or did not run.

## Linux (development)

Players' builds are for Windows x64, Linux x86-64 (the Linux play folder: below) and [macOS](#macos). Linux builds
and runs the tests ([TESTING.md](TESTING.md#the-tiers)): on the Steam Deck the ci tier and the quick tier pass (with
the game data), and on a desktop PC (Pop!_OS, NVIDIA) every tier passes, the full tier and the long group included,
but for the tests that need parts only Windows has yet (the stall catcher, the heap histogram, Vulkan's validation
layer). What is not there yet: the stack capture of a hang (docs/DIAGNOSTICS.md).

What you need: clang 18 or newer (the distribution's package; GCC does not build the menu modules), CMake 4.0 or newer
(the tests' scripts need it; the configure step stops on an older one), Ninja, Python 3, git, the Vulkan headers and
`glslc`, the OpenGL header `GL/glcorearb.h` and SDL 3 built from source with the development packages of X11, Wayland
and the sound systems (SDL's `docs/README-linux.md` lists them for each distribution). On Ubuntu 24.04 for example:

```bash
sudo apt install build-essential clang pkg-config git python3 curl unzip xz-utils libvulkan-dev glslc \
  mesa-common-dev libgl-dev libasound2-dev libpulse-dev libpipewire-0.3-dev libx11-dev libxext-dev libxrandr-dev \
  libxcursor-dev libxfixes-dev libxi-dev libxss-dev libxtst-dev libxkbcommon-dev libdrm-dev libgbm-dev \
  libegl1-mesa-dev libdbus-1-dev libibus-1.0-dev libudev-dev libwayland-dev libdecor-0-dev wayland-protocols
```

`tools/ci/fetch_tools_linux.sh <cache folder> <tools folder>` fetches CMake 4.4.4, Ninja 1.13.2 and SDL 3.4.18's
source (the versions of the Windows build), each checked by its SHA-256, builds SDL into `<tools folder>/sdl3` and
writes `<tools folder>/tools_env.sh`, which puts CMake and Ninja on the `PATH` and sets `SDL3_ROOT`. Then, from the
repository's folder:

```bash
. ~/pz-tools/tools_env.sh   # the tools folder you gave the script
cmake --preset linux-clang -DCMAKE_PREFIX_PATH="$SDL3_ROOT"
cmake --build --preset linux-clang
```

The program is `build/linux-clang/src/app/ProjectZero`. `bash tools/ci/build_and_test_linux.sh <build folder>
<results folder>` does what `tools/ci/build_and_test.sh` does on Windows (the game data check, the build of a
committed tree, the ci tests with every `FZGX_*` variable unset, every ci test passed). On Linux the ci list leaves out
the tests of Windows' own parts (the console and window subsystems, message boxes, the program's resource, the play
folder): `tests/ci_tests.cmake` names them.

On a system that cannot take the packages, such as the Steam Deck (SteamOS replaces its read-only system at every
update), `bash tools/ci/setup_distrobox.sh <cache folder> <tools folder>` makes an Ubuntu 24.04 container with
distrobox (SteamOS 3.5 and newer have it), installs the packages above and Mesa's Vulkan drivers in it and runs
`fetch_tools_linux.sh` there. The container shares the home folder, so keep the repository and both folders under it;
then build and test inside it (`distrobox enter pz-build`, the script's header has an example). The programs it builds
also start outside the container.

Over SSH (the Steam Deck from another computer), SteamOS ends a job started with `nohup` or `setsid` when the SSH
session closes: start a long build or test run as a user unit instead, `systemd-run --user --unit=pz-tests bash -c
'...'`, and follow it with `journalctl --user -u pz-tests -f`. Two `distrobox enter` at the same moment on a stopped
container can fail with an error about its `.fifo` file; the second one works when run again.

Without a desktop session (SSH, cloud machines) SDL finds no video device and the OpenGL tests are skipped; with
`SDL_VIDEO_DRIVER=offscreen` (EGL without a display) they run. On Mesa's CPU drivers (llvmpipe, lavapipe) the scene
tests' Vulkan and OpenGL pictures (`render_gx_scene_*gl*_same`) differ in a few pixels by 1 to 4 levels.

Every Linux program gets a GNU build id (`-Wl,--build-id=sha1`); crash and hang reports name it next to the program's
path, as they name the CodeView id on Windows.

The Linux play folder: `bash tools/package/make_play_folder_linux.sh [--symbols <archive>] <build folder> <folder>`
makes it, or updates one (its `data` and `save` stay): `ProjectZero` without its debug information (its symbol table
stays, so reports still name functions), `lib/libSDL3.so.0` (the program's run path is `$ORIGIN/lib`, and the build
copies SDL there too, so the build's program starts the same way), `HOW_TO_PLAY.txt`
(`tools/package/HOW_TO_PLAY_LINUX.txt`), `restore-save-backup.sh`, `ProjectZero.png` (the 256 x 256 picture of
`src/app/ProjectZero.ico`: the window's icon), `add-to-menu.sh` (`tools/package/add-to-menu.sh`: the desktop's menu
entry, named by the program's application id `io.github.FZGX_Project.ProjectZero`, which the program gives SDL on
Linux so the desktop matches its window to the entry) and `licenses` (the Windows folder's texts without the MinGW-w64
runtime's). The full program is kept by its build id in `<folder>/symbols` or the archive. A program
built in the Ubuntu 24.04 container needs glibc 2.39 or newer to start (SteamOS has it; a build on a newer system
needs that system's glibc). A release's folder and its archive, as on Windows (the build of a committed tree, in the
container; the folder must be new or empty and called `ProjectZero`):

```bash
bash tools/package/make_play_folder_linux.sh --release --symbols <archive> \
  --tar <dir>/ProjectZero-<version>-linux-x86_64.tar.gz <build folder> <dir>/ProjectZero
```

The test `package_linux_play_folder` (quick) checks the folder, the menu entry and a release's archive.

## macOS

For Macs with Apple Silicon (no Intel Macs) and macOS 14 or newer. What you need: the command line tools
(`xcode-select --install`: Apple's clang, git, Python 3), CMake 4.0 or newer, Ninja, SDL 3 and the Vulkan SDK for macOS
(`glslc`, the Vulkan headers and MoltenVK, [RENDERER.md](RENDERER.md#macos-moltenvk)).
`tools/ci/fetch_tools_macos.sh --accept-vulkan-sdk-licences <cache folder> <tools folder>` fetches the last four at the
versions of the Windows build, each checked by its SHA-256, into the tools folder only (nothing is installed for the
whole system; the option says that you accept the [Vulkan SDK's licences](https://vulkan.lunarg.com/license)), and
writes `<tools folder>/tools_env.sh`. Then, from the repository's
folder:

```bash
. ~/pz-tools/tools_env.sh   # the tools folder you gave the script
cmake --preset macos-clang -DCMAKE_PREFIX_PATH="$SDL3_ROOT"
cmake --build --preset macos-clang
```

The program is `build/macos-clang/src/app/ProjectZero`; it keeps `data` and `save` next to itself, as on Linux.
`bash tools/ci/build_and_test_macos.sh <build folder> <results folder>` does what `tools/ci/build_and_test.sh` does on
Windows.

The app: `bash tools/package/make_app_macos.sh --symbols <archive> <build folder> <folder>` makes `ProjectZero.app`
(the program without its debug information, SDL 3 and MoltenVK in `Contents/Frameworks`, the icon from
`src/app/ProjectZero.ico`), `HOW_TO_PLAY.txt` (`tools/package/HOW_TO_PLAY_MACOS.txt`) and `licenses`. Run from the app,
the program keeps `data` and `save` in `~/Library/Application Support/Project Zero` (src/app/main.cpp `player_folder`):
the app's own files are signed and must not change. The full program is kept in `<archive>/<build id>` for crash
reports; the build id is the program's Mach-O UUID. A release's folder and its archive (the build of a committed tree;
the folder must be new or empty and called `ProjectZero`):

```bash
bash tools/package/make_app_macos.sh --release --symbols <archive> \
  --zip <dir>/ProjectZero-<version>-macos-arm64.zip <build folder> <dir>/ProjectZero
```

The app is signed ad hoc, which Apple Silicon needs to run a program at all, and not notarized, which needs a paid
Apple developer account: macOS asks the player to allow it at the first start (`HOW_TO_PLAY.txt` says how). The test
`package_macos_app` (quick) checks a release's folder, the app and its archive.

## Keeping the Windows program unchanged

A change made for another system must leave the Windows program as it was: the code of Linux and macOS goes behind
`#ifdef __linux__` / `__APPLE__` or `if(LINUX)` / `if(APPLE)`, never into a part that Windows builds as well. The check:

```bash
bash tools/ci/check_windows_unchanged.sh <base commit> [<commit>]
```

builds the Windows program of both commits the same way (each exported with `git archive` to the same folder) and
compares every object file, library, program and DLL of the two builds, except the time stamps the compiler and the
linker write (`tools/ci/compare_windows_builds.py` says which). A file whose only difference is its debug information
(the line numbers below a line added for another system, in a file Windows builds too) has the same code and data:
that passes, and such files are listed. It ends with "ok: the Windows build of ... has the same code and data as that
of ..." or names the files that differ (the program's files apart from the tests'). Run it for every change
made for another system, against the commit it starts from; a change that is meant to change the Windows program
(a fix for both) is checked the usual way instead (the full tier on Windows, [TESTING.md](TESTING.md#the-tiers)).

It runs in Git Bash on Windows with the tools of [What you need](#what-you-need), or on Linux or macOS with llvm-mingw's
release for that system (the same version) and SDL3's MinGW development package: on Linux
`tools/ci/fetch_tools_linux.sh --windows-check` fetches both, and the script's header lists what else it needs.

A line number that the program itself holds also counts as a difference: `VK_CHECK`
(src/render/vulkan/vk_device.cpp) prints its own in its error message, and a line added above it moves it. The macOS
port did that to `vk_device.cpp`: with that one file as it was before, the rest of the port gives the same code and data,
and the file's own Windows code differs in those line numbers only (both object files disassembled, 2026-12-18).
