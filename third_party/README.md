# Bundled third-party libraries

All are GPL-2.0 compatible (permissive licenses, and GPL-2.0-or-later for `gekko_estimates/`); each keeps its own license.

| folder | library | used for | license |
|---|---|---|---|
| `volk/` | [volk](https://github.com/zeux/volk) (header version 350), Arseny Kapoulkine | loading the Vulkan functions at run time | MIT (`volk/LICENSE.md`) |
| `vma/` | [Vulkan Memory Allocator](https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator) 3.4.0, AMD | Vulkan memory | MIT (in `vma/vk_mem_alloc.h`) |
| `pl_mpeg/` | [pl_mpeg](https://github.com/phoboslab/pl_mpeg) (`pl_mpeg.h` of commit c871f2b, 2025-12-30), Dominic Szablewski | the MPEG-1 video decoder of the Sofdec movie player (`src/port/cri/mwsfd.cpp`) | MIT (`pl_mpeg/LICENSE`) |
| `imgui/` | [Dear ImGui](https://github.com/ocornut/imgui) 1.93.0 (core + SDL3 / Vulkan / OpenGL 3 backends), Omar Cornut | the launcher and the in-game settings menu (`src/app`) | MIT (`imgui/LICENSE.txt`) |
| `gekko_estimates/` | the GameCube CPU's estimate tables (`frsqrte`, `fres`) and its 25-bit frC rounding, from the [Dolphin emulator](https://dolphin-emu.org) (`FloatUtils.cpp`, `Interpreter_FPUtils.h`), translated to C | the game's reciprocal square roots computed as on the console (`src/game/game.h` `ppc_frsqrte`, docs/FLOATS.md) | GPL-2.0-or-later (`gekko_estimates/README.md`) |
| `fxaa/` | NVIDIA's FXAA 3.11 from [Falcor](https://github.com/NVIDIAGameWorks/Falcor) 4.4 (`Source/RenderPasses/Antialiasing/FXAA/FXAA.slang`), NVIDIA Corporation, ported to GLSL (`fxaa.glsl`) | the post-process smoothing FXAA (`src/render/shaders/fxaa.frag` and its OpenGL copy include it) | BSD-3-Clause (`fxaa/LICENSE.md`, Falcor's; NVIDIA's notice at the top of `fxaa.glsl`) |
| `smaa/` | [SMAA](https://github.com/iryoku/smaa) (`SMAA.hlsl`, `Textures/AreaTex.h`, `Textures/SearchTex.h` of commit 71c806a), Jorge Jimenez, Jose I. Echevarria, Belen Masia, Fernando Navarro, Diego Gutierrez | the post-process smoothing SMAA (`src/render/shaders/smaa.vert` / `smaa.frag` and their OpenGL copies include it; the textures: `src/render/vulkan/vk_postaa.cpp`, `src/render/gl/gl_postaa.cpp`) | MIT (`smaa/LICENSE.txt`) |

Parts of the toolchain and SDKs linked into the program (not in this folder; their notices go into the play folder's
`licenses` by `tools/package/make_play_folder.sh`): the MinGW-w64 runtime (from llvm-mingw, in `ProjectZero.exe` and
`SDL3.dll`; `licenses/MinGW-w64-runtime.txt`), LLVM's runtimes libc++, libc++abi, libunwind and compiler-rt (Apache-2.0
with LLVM Exceptions: no notice needed, no file), the Khronos Vulkan headers (Vulkan SDK;
`licenses/Vulkan-Headers-Khronos-MIT.txt`), `glcorearb.h` and `khrplatform.h` (llvm-mingw's include folder;
`licenses/OpenGL-header-glcorearb-Khronos-MIT.txt`) and SDL 3 (`SDL3.dll`, next to the program;
`licenses/SDL3-zlib.txt`; the notices of the code from other projects that SDL 3 builds into `SDL3.dll`:
`licenses/SDL3-built-in-parts.txt`, kept in the repository as `tools/package/SDL3-built-in-parts.txt`,
docs/CREDITS.md). A new folder here needs a row in `src/app/ui/licenses_table.h` and its file in
`tools/package/make_play_folder.sh` (the ctest `package_licenses_table` fails otherwise).

Local changes: `pl_mpeg.h` has `plm_video_set_intra_dc_precision()` (intra DC precision of 9-11 bits, which the game's
movies use), and `plm_video_decode()` returns the last reference frame at the end of a stream also when B-frames follow
it in coding order (it was lost); all changes are marked "fzgx-native" in the file. `pl_mpeg/pl_mpeg.c` only compiles
the implementation (it includes `<stddef.h>` first, for `size_t` on Linux).

`fxaa/fxaa.glsl` is a GLSL port of Falcor's `FXAA.slang` with the changes listed at its top (the language, Falcor's
`luminance()` replaced by `fxaa_luma()` with the same Rec. 709 weights, the pixel shader as a function, the macro names
`FXAA_QUALITY__*` as `FXAA_QUALITY_*`, the picture's own alpha kept); `fxaa/LICENSE.md` is Falcor's licence file. The
SMAA files are the originals with LF line ends; `smaa/Textures/AreaTex.h` holds the same 179200 bytes as the original
(SHA-256 of the bytes 35065cef2a02cabcad711d6bf430239ae64e27d71c4e4fa06f29cce2c992f0d2), written 16 to a line without
spaces: the original layout (12 to a line, ", " between them) makes a file of 1.15 MB, over the repository's limit of
1 MiB per file (`scripts/check-no-game-data.sh`).
