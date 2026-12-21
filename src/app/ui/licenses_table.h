// The code from other projects in ProjectZero.exe and SDL3.dll whose licences ask for their notices to go with copies
// of the program: one row each. The About page (settings_ui.cpp) shows the first three columns, the play folder's
// "licenses" folder holds one file per row (tools/package/make_play_folder.sh writes them, the file name in the fourth
// column) and the program's own licence (kProgramLicenseFile, a copy of LICENSE). tools/package/check_play_folder.py
// (ctest package_licenses_table, package_play_folder) reads this table: every folder of third_party/ must be the source
// of a row, and a play folder must hold exactly these files.
//
// Columns: the part, what the program uses it for, its licence (as the About page names it), the file in "licenses"
// (a plain name: letters, digits, '.', '_', '-'), where the code comes from: "third_party/<folder>" of the source, or
// "SDL 3 package" (SDL3.dll and its LICENSE.txt), "toolchain" (the compiler's own parts linked into the program:
// the MinGW-w64 runtime, the OpenGL headers it ships), "Vulkan SDK" (the Vulkan headers), or a text file of
// tools/package that holds the notices (the play folder's file is a byte copy of it: the notices of the code from
// other projects that SDL 3 builds into SDL3.dll, which SDL's package does not carry). Each row's literals stay on
// one line each (the checker reads five string literals per row). The LLVM runtimes the compiler links in (libc++,
// libc++abi, libunwind, compiler-rt) are under the Apache License 2.0 with LLVM Exceptions, which asks for no notice in
// a compiled program: docs/CREDITS.md names them.
#pragma once

namespace fzgx::app::ui {

struct LicenseRow {
  const char* part;
  const char* used_for;
  const char* license;
  const char* file;    // in the play folder's "licenses"
  const char* source;  // third_party/<folder>, "SDL 3 package", "toolchain", "Vulkan SDK" or tools/package/<file>
};

// The program's own licence in the play folder's "licenses" (a copy of the source's LICENSE).
inline constexpr const char* kProgramLicenseFile = "Project-Zero-GPL-2.0.txt";

inline constexpr LicenseRow kLicenses[] = {
    {"SDL 3", "window, input, sound", "zlib", "SDL3-zlib.txt", "SDL 3 package"},
    {"Parts inside SDL3.dll: HIDAPI (Alan Ott), yuv2rgb (Adrien Descamps), Khronos and Direct3D 12 headers",
     "SDL's direct gamepad access, YUV pictures, graphics names", "BSD-3-Clause, Apache-2.0, MIT",
     "SDL3-built-in-parts.txt", "tools/package/SDL3-built-in-parts.txt"},
    {"Dear ImGui 1.93.0 (Omar Cornut)", "this launcher and the in-game menu", "MIT", "Dear-ImGui-MIT.txt",
     "third_party/imgui"},
    {"volk (Arseny Kapoulkine)", "loading Vulkan", "MIT", "volk-MIT.txt", "third_party/volk"},
    {"Vulkan Memory Allocator (AMD)", "GPU memory", "MIT", "Vulkan-Memory-Allocator-MIT.txt", "third_party/vma"},
    {"Vulkan headers (Khronos)", "Vulkan names and constants", "MIT", "Vulkan-Headers-Khronos-MIT.txt", "Vulkan SDK"},
    {"OpenGL headers glcorearb.h and khrplatform.h (Khronos)", "OpenGL names and constants", "MIT",
     "OpenGL-header-glcorearb-Khronos-MIT.txt", "toolchain"},
    {"pl_mpeg (Dominic Szablewski)", "the movies' MPEG-1 video", "MIT", "pl_mpeg-MIT.txt", "third_party/pl_mpeg"},
    {"GameCube CPU estimate tables (Dolphin)", "the console's exact float results", "GPL-2.0-or-later",
     "Gekko-estimate-tables-Dolphin-GPL-2.0-or-later.txt", "third_party/gekko_estimates"},
    {"FXAA 3.11 (NVIDIA, Falcor 4.4)", "post-process smoothing FXAA", "BSD-3-Clause",
     "FXAA-NVIDIA-Falcor-BSD-3-Clause.txt", "third_party/fxaa"},
    {"SMAA (Jimenez, Echevarria, Masia, Navarro, Gutierrez)", "post-process smoothing SMAA", "MIT", "SMAA-MIT.txt",
     "third_party/smaa"},
    {"MinGW-w64 runtime (mingw-w64 project; gdtoa, NetBSD, Sun and other parts)",
     "the C runtime's start-up and number formatting in ProjectZero.exe and SDL3.dll",
     "ZPL-2.1 and BSD / MIT-style notices", "MinGW-w64-runtime.txt", "toolchain"},
};

#ifdef __APPLE__
// macOS: MoltenVK comes with the program; the "toolchain" rows are of parts only Windows and Linux have. (Apart from
// the table above, which the Windows folder is checked against; tools/package/make_app_macos.sh writes the files.)
inline constexpr LicenseRow kMoltenVkLicense = {"MoltenVK 1.4.2 (The Brenwill Workshop) with SPIRV-Cross and cereal",
                                                "Vulkan on Apple's Metal", "Apache-2.0, BSD-3-Clause",
                                                "MoltenVK-Apache-2.0.txt", "tools/package/MoltenVK-notices.txt"};
#endif

}  // namespace fzgx::app::ui
