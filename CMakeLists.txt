cmake_minimum_required(VERSION 3.28)
project(fzgx-native VERSION 1.0.0 LANGUAGES C CXX)
if(WIN32)
  enable_language(RC) # the program's icon (src/app/ProjectZero.rc)
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  # The Linux build (docs/BUILDING.md "Linux"): the tests' cmake -P scripts need CMake 4 (as on Windows), and the menu
  # modules' sections need clang (src/game/dol/module_sections.h).
  if(CMAKE_VERSION VERSION_LESS 4.0)
    message(FATAL_ERROR "the Linux build needs CMake 4.0 or newer (this is ${CMAKE_VERSION}): docs/BUILDING.md")
  endif()
  if(NOT CMAKE_C_COMPILER_ID MATCHES "Clang" OR NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "the Linux build needs clang (the linux-clang preset): docs/BUILDING.md")
  endif()
  # every program gets a build id (crash reports name it; the symbols archive keeps the full program under it), also
  # where the linker does not write one by default
  add_link_options(-Wl,--build-id=sha1)
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF) # the project has no C++ modules, so the module dependency scan is not needed
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  add_compile_options(-Wall -Wextra)
  # __FILE__ (the assertion and Vulkan error messages) names a source file relative to the repository
  # ("src\game\main\motasglist.c": clang writes a mapped path with the target's separator), not by the folder it was
  # built in, so the program holds no build folder's name.
  # The debug information keeps the full paths (the symbols archive, docs/DIAGNOSTICS.md).
  add_compile_options("-fmacro-prefix-map=${CMAKE_SOURCE_DIR}/=")
  if(APPLE)
    # no a * b + c fused by the compiler, in any file (docs/FLOATS.md "Fused multiply-add"): ARM64 always has the
    # instruction, so clang may use it where the x86-64 programs round twice (src/port/mtx, for one)
    add_compile_options(-ffp-contract=off)
  endif()
  if(MINGW)
    # self-contained executables: no libc++/libunwind DLLs next to the exe
    add_link_options(-static)
  endif()
elseif(MSVC)
  add_compile_options(/W4 /utf-8)
endif()

if(APPLE)
  # (a library that two others of a program need is named twice: Apple's linker warns about each one)
  add_link_options(-Wl,-no_warn_duplicate_libraries)
endif()

option(FZGX_BUILD_GAME "Build the game executable (needs SDL3 and the Vulkan SDK headers)" ON)

# The checking build (docs/OUT_OF_BOUNDS.md): -DFZGX_SANITIZE=address compiles everything with the address sanitizer
# and the array-bounds check (both report and go on), -fstrict-flex-arrays=1 (only [0], [1] and [] count as flexible
# arrays, so a struct's last member array is checked too) and frame pointers. The debug information stays DWARF (the
# sanitizer's own symbolizer reads it). Every program gets the sanitizer's DLL next to it (the add_executable wrapper
# below). Empty (the default): the release build, which none of this touches.
set(FZGX_SANITIZE "" CACHE STRING "The checking build: empty (none) or address (docs/OUT_OF_BOUNDS.md)")
set_property(CACHE FZGX_SANITIZE PROPERTY STRINGS "" address)
set(FZGX_SANITIZE_DLL "")
if(FZGX_SANITIZE STREQUAL "address")
  if(NOT CMAKE_C_COMPILER_ID MATCHES "Clang" OR NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "FZGX_SANITIZE=address needs clang (docs/OUT_OF_BOUNDS.md)")
  endif()
  add_compile_options(-fsanitize=address,array-bounds -fsanitize-recover=address,array-bounds -fstrict-flex-arrays=1
                      -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,array-bounds)
  if(WIN32)
    # the sanitizer's runtime is a DLL on Windows (llvm-mingw: <toolchain>/<target>/bin)
    get_filename_component(fzgx_compiler_dir "${CMAKE_C_COMPILER}" DIRECTORY)
    file(GLOB fzgx_sanitize_dll_candidates "${fzgx_compiler_dir}/../*/bin/libclang_rt.asan_dynamic-x86_64.dll"
                                           "${fzgx_compiler_dir}/libclang_rt.asan_dynamic-x86_64.dll")
    list(SORT fzgx_sanitize_dll_candidates)
    list(GET fzgx_sanitize_dll_candidates 0 FZGX_SANITIZE_DLL)
    if(NOT EXISTS "${FZGX_SANITIZE_DLL}")
      message(FATAL_ERROR "FZGX_SANITIZE=address: libclang_rt.asan_dynamic-x86_64.dll not found next to ${CMAKE_C_COMPILER}")
    endif()
    get_filename_component(FZGX_SANITIZE_DLL "${FZGX_SANITIZE_DLL}" ABSOLUTE)
  endif()
  message(STATUS "fzgx: the checking build (FZGX_SANITIZE=address) ${FZGX_SANITIZE_DLL}")
elseif(NOT FZGX_SANITIZE STREQUAL "")
  message(FATAL_ERROR "FZGX_SANITIZE=${FZGX_SANITIZE}: only address is known (docs/OUT_OF_BOUNDS.md)")
endif()

# Windows: every program gets the DLLs it links (SDL3) copied next to it after the build, so it runs from
# any shell (a missing DLL makes Windows show a modal error window and the process hang until it is closed).
# add_executable is wrapped so that programs added anywhere in the tree get the step.
if(WIN32)
  function(add_executable name)
    _add_executable(${ARGV})
    if(NOT "IMPORTED" IN_LIST ARGN AND NOT "ALIAS" IN_LIST ARGN)
      set(dlls "$<TARGET_RUNTIME_DLLS:${name}>")
      add_custom_command(TARGET ${name} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E "$<IF:$<BOOL:${dlls}>,copy_if_different,true>" ${dlls}
                "$<$<BOOL:${dlls}>:$<TARGET_FILE_DIR:${name}>>"
        COMMAND_EXPAND_LISTS)
      if(FZGX_SANITIZE_DLL)
        add_custom_command(TARGET ${name} POST_BUILD
          COMMAND ${CMAKE_COMMAND} -E copy_if_different ${FZGX_SANITIZE_DLL} $<TARGET_FILE_DIR:${name}>)
      endif()
    endif()
  endfunction()
endif()

add_subdirectory(tools/extract)

if(FZGX_BUILD_GAME)
  # SDL3: window, input, audio. Point CMAKE_PREFIX_PATH (or SDL3_DIR) at an SDL3 install.
  find_package(SDL3 REQUIRED CONFIG)
  # Vulkan: headers only (functions are loaded at run time with volk).
  find_package(Vulkan REQUIRED)
  if(APPLE)
    # macOS has no Vulkan: MoltenVK (the Vulkan SDK has it) comes with the program, which loads it through its run path
    # (src/render/vulkan/vk_moltenvk.cpp). The programs of the build find it in the SDK; ProjectZero has its own copy
    # (src/app/CMakeLists.txt).
    find_file(FZGX_MOLTENVK libMoltenVK.dylib HINTS "$ENV{VULKAN_SDK}/lib" REQUIRED)
    get_filename_component(FZGX_MOLTENVK_DIR "${FZGX_MOLTENVK}" DIRECTORY)
    list(APPEND CMAKE_BUILD_RPATH "${FZGX_MOLTENVK_DIR}")
  endif()

  add_library(fzgx_third_party STATIC third_party/volk/volk.c)
  target_include_directories(fzgx_third_party PUBLIC third_party/volk third_party/vma)
  target_link_libraries(fzgx_third_party PUBLIC Vulkan::Headers)
  if(WIN32)
    target_compile_definitions(fzgx_third_party PUBLIC VK_USE_PLATFORM_WIN32_KHR)
  endif()

  # Dear ImGui (third_party/imgui, unchanged): the launcher and the in-game menu (docs/SETTINGS.md). The app uses the
  # core and the SDL3 platform backend, the renderer the Vulkan renderer backend (through volk). The OpenGL 3
  # renderer backend joins with the OpenGL backend.
  set(FZGX_IMGUI ${PROJECT_SOURCE_DIR}/third_party/imgui)
  add_library(fzgx_imgui STATIC ${FZGX_IMGUI}/imgui.cpp ${FZGX_IMGUI}/imgui_draw.cpp ${FZGX_IMGUI}/imgui_tables.cpp
                                ${FZGX_IMGUI}/imgui_widgets.cpp ${FZGX_IMGUI}/backends/imgui_impl_sdl3.cpp
                                ${FZGX_IMGUI}/backends/imgui_impl_vulkan.cpp)
  target_include_directories(fzgx_imgui PUBLIC ${FZGX_IMGUI} ${FZGX_IMGUI}/backends)
  target_compile_definitions(fzgx_imgui PUBLIC IMGUI_IMPL_VULKAN_USE_VOLK IMGUI_DISABLE_OBSOLETE_FUNCTIONS)
  target_link_libraries(fzgx_imgui PUBLIC fzgx_third_party SDL3::SDL3)
  if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(fzgx_imgui PRIVATE -w)  # third-party code, compiled as it is
  endif()

  add_subdirectory(src/port)
  add_subdirectory(src/render)
  add_subdirectory(src/game)
  add_subdirectory(src/app)
endif()

enable_testing()
add_subdirectory(tests)

