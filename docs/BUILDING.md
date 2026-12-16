# Building from source

How to build `ProjectZero.exe` yourself and make a folder to play from. Windows x64 only for now, with clang from
llvm-mingw. Players who only want to play take the ready-made zip from the repository's Releases page instead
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

## Other platforms

Windows x64 is the only platform for now; Linux and macOS support is coming later. The code keeps platform specifics
behind small interfaces, but it is built and tested on Windows only.
