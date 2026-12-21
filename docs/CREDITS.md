# Credits and references

All code in this repository was written for this project. The following projects and people were
used as **references for knowledge** (names, formats, behaviour); no code was copied from them
unless a section below says so.

| reference | used for | license |
|---|---|---|
| [rayanht/fzgx](https://github.com/rayanht/fzgx) - F-Zero GX matching decompilation (GFZE01) | symbol names, translation-unit boundaries, structure knowledge, location of the encrypted main program | CC0-1.0 (reference only by choice) |
| CosmoCortney - Line__Crypt | knowledge that `enemy_line/line__.bin` holds the encrypted main program | - |
| bobjrsenior - SMB_LZ_Tool | Amusement Vision LZ format knowledge | Unlicense |
| Raphael Tetreault - Manifold project | F-Zero GX/AX stage, collision and asset format knowledge | - |
| [Dolphin emulator](https://dolphin-emu.org) | reference for undocumented hardware/SDK behaviour (read only); one exception: its measured tables of the CPU's `frsqrte` / `fres` estimates and its 25-bit operand rounding are vendored in `third_party/gekko_estimates/` | GPL-2.0+ |
| [decomp-toolkit](https://github.com/encounter/decomp-toolkit) | DOL/REL analysis tool (used as a tool, not linked) | MIT / Apache-2.0 |
| [m2c](https://github.com/matt-kempster/m2c) | machine-code-to-C decompiler used to produce first drafts | GPL-3.0 (tool only) |
| [Ghidra](https://ghidra-sre.org) | disassembly / analysis | Apache-2.0 (tool only) |
| [Arcturus5404/GxUtils](https://github.com/Arcturus5404/GxUtils) | GMA/TPL format notes (packer bugs) | GPL-3.0 (reference only) |
| [eigenform/fgx-re](https://github.com/eigenform/fgx-re) | save-file format notes | - |

## Code from other projects in the program

| code | used for | license |
|---|---|---|
| FXAA 3.11 from [NVIDIA Falcor](https://github.com/NVIDIAGameWorks/Falcor) 4.4 (`Source/RenderPasses/Antialiasing/FXAA/FXAA.slang`), NVIDIA Corporation; ported to GLSL for this project (`third_party/fxaa/fxaa.glsl`, the changes listed at its top) | the post-process smoothing FXAA (docs/RENDERER.md "Post-process smoothing (FXAA, SMAA)") | BSD-3-Clause (NVIDIA's notice at the top of `third_party/fxaa/fxaa.glsl`, Falcor's `third_party/fxaa/LICENSE.md`; shipped next to the program as `licenses/FXAA-NVIDIA-Falcor-BSD-3-Clause.txt`) |
| [SMAA](https://github.com/iryoku/smaa) (`SMAA.hlsl` and its area and search textures, commit 71c806a), Jorge Jimenez, Jose I. Echevarria, Belen Masia, Fernando Navarro, Diego Gutierrez; used unchanged (`third_party/smaa/`) | the post-process smoothing SMAA | MIT (`third_party/smaa/LICENSE.txt`; shipped as `licenses/SMAA-MIT.txt`) |
| the GameCube CPU's estimate tables (`frsqrte`, `fres`) and its 25-bit operand rounding from the [Dolphin emulator](https://dolphin-emu.org) (`FloatUtils.cpp`, `Interpreter_FPUtils.h`), translated to C (`third_party/gekko_estimates/`) | the game's reciprocals and reciprocal square roots computed as on the console (docs/FLOATS.md) | GPL-2.0-or-later (the notice at the top of `third_party/gekko_estimates/gekko_estimates.h`, `third_party/gekko_estimates/README.md`; shipped as `licenses/Gekko-estimate-tables-Dolphin-GPL-2.0-or-later.txt`) |
| the MinGW-w64 runtime (the mingw-w64 project; gdtoa by David M. Gay, NetBSD, Sun and other parts), linked by the compiler (llvm-mingw) into `ProjectZero.exe` and `SDL3.dll` | the C runtime's start-up and number formatting | ZPL-2.1 and BSD / MIT-style notices (the toolchain's `COPYING.MinGW-w64-runtime.txt`, shipped byte for byte as `licenses/MinGW-w64-runtime.txt`) |
| MoltenVK 1.4.2 (The Brenwill Workshop, Khronos), with SPIRV-Cross, SPIRV-Tools and cereal inside; macOS only, from LunarG's Vulkan SDK | Vulkan on Apple's Metal | Apache-2.0, cereal BSD-3-Clause (`licenses/MoltenVK-Apache-2.0.txt`) |
| the Khronos Vulkan headers (from the Vulkan SDK) | the Vulkan names and constants | Apache-2.0 OR MIT, used under MIT (their notice from `vulkan_core.h` with the MIT text, shipped as `licenses/Vulkan-Headers-Khronos-MIT.txt`) |
| the Khronos OpenGL headers `glcorearb.h` and `khrplatform.h` (from llvm-mingw's include folder) | the OpenGL names and constants | MIT-style (the notices of both headers, shipped as `licenses/OpenGL-header-glcorearb-Khronos-MIT.txt`) |

LLVM's runtimes (libc++, libc++abi, libunwind, compiler-rt) are linked into the program by the compiler too; their
licence, the Apache License 2.0 with LLVM Exceptions, asks for no notice in a compiled program.

Bundled third-party libraries are listed with their licenses in `third_party/README.md`. The play folder
(`tools/package/make_play_folder.sh`) has the licence texts and notices of the program (GPL-2.0, as
`licenses/Project-Zero-GPL-2.0.txt`) and of every part from another project in `ProjectZero.exe`, and SDL's own
licence for `SDL3.dll`, in its folder `licenses`; the About page lists them from `src/app/ui/licenses_table.h`, the
same table `tools/package/check_play_folder.py` checks the folder against (ctest `package_licenses_table`,
`package_play_folder`).

`SDL3.dll` is the file of SDL's own package `SDL3-devel-3.4.18-mingw.zip`, unchanged (the same SHA-256,
`4659d5a1e240e7d58fb92808f84afeb53395818cec62385d4796b72977a7d859`). SDL 3 builds code from other projects into it;
SDL 3.4.18's source and the DLL's strings and tables show which:

| code inside `SDL3.dll` | used for | license | notice in the play folder |
|---|---|---|---|
| HIDAPI (Alan Ott, Signal 11 Software; the libusb/hidapi team), its Windows part | SDL's direct access to gamepads over USB and Bluetooth | one of three licences at the user's choice; used under the BSD-style licence (the GPL-3.0 choice does not fit the program's GPL-2.0) | `licenses/SDL3-built-in-parts.txt` |
| yuv2rgb (Adrien Descamps) | converting YUV pictures to RGB | BSD-3-Clause | `licenses/SDL3-built-in-parts.txt` |
| the Khronos Vulkan, EGL and OpenGL ES headers (SDL's own copies) | the names, constants and record layouts of these interfaces | Apache-2.0 (Vulkan, EGL, and the OpenGL ES platform headers `gl2platform.h` / `gl3platform.h`), MIT (the other OpenGL ES headers), MIT-style (`khrplatform.h`) | `licenses/SDL3-built-in-parts.txt` |
| the Direct3D 12 headers (Microsoft) | the names, constants and record layouts of Direct3D 12 | MIT | `licenses/SDL3-built-in-parts.txt` |
| code under the zlib licence (Valve's controller code, Gareth McCaughan's sort, several gamepads' and wheels' drivers by their authors, Andreas Schiffler's surface rotation) | SDL's gamepads, sorting, surfaces | zlib | none needed (SDL's own licence, `licenses/SDL3-zlib.txt`) |
| public-domain code (stb_image, miniz, dlmalloc, the CRC and hash functions, the date algorithms) | PNG and JPEG reading, PNG writing, memory, sums | public domain | none needed |

SDL's own math functions from Sun's libm (`src/libm`) are not in this build (its constant tables are absent from the
DLL: this build uses the math functions of the compiler and the C library). The notices are kept in the repository as
`tools/package/SDL3-built-in-parts.txt` (SDL's package does not carry them); `make_play_folder.sh` copies the file
and `check_play_folder.py` checks the copy byte for byte.
