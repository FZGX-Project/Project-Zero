# The CMake toolchain file of the Windows build on Linux, used only by tools/ci/check_windows_unchanged.sh to compare
# two Windows builds made the same way (players' programs are built on Windows, docs/BUILDING.md). It needs llvm-mingw's
# Linux release of the version the Windows build uses (docs/BUILDING.md "What you need"), its bin folder on PATH (the
# x86_64-w64-mingw32-clang, -clang++ and -windres programs), and SDL3_ROOT naming the x86_64-w64-mingw32 folder of
# SDL3's MinGW development package. The script passes the Vulkan headers and glslc itself.
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR AMD64)
find_program(FZGX_CROSS_CLANG x86_64-w64-mingw32-clang)
if(NOT FZGX_CROSS_CLANG)
  message(FATAL_ERROR "windows-cross.cmake: x86_64-w64-mingw32-clang is not on PATH (llvm-mingw's bin folder)")
endif()
get_filename_component(fzgx_cross_bin "${FZGX_CROSS_CLANG}" DIRECTORY)
set(CMAKE_C_COMPILER "${fzgx_cross_bin}/x86_64-w64-mingw32-clang")
set(CMAKE_CXX_COMPILER "${fzgx_cross_bin}/x86_64-w64-mingw32-clang++")
set(CMAKE_RC_COMPILER "${fzgx_cross_bin}/x86_64-w64-mingw32-windres")
get_filename_component(fzgx_cross_root "${fzgx_cross_bin}/.." ABSOLUTE)
set(CMAKE_FIND_ROOT_PATH "${fzgx_cross_root}/x86_64-w64-mingw32")
if(DEFINED ENV{SDL3_ROOT})
  list(APPEND CMAKE_FIND_ROOT_PATH "$ENV{SDL3_ROOT}")
endif()
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
