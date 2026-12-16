# Decompiled game code (C11). Every .c file below this folder is part of the game; new units are
# picked up automatically (re-run CMake configure if a build does not see a new file).
file(GLOB_RECURSE FZGX_GAME_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.c)
add_library(fzgx_game STATIC ${FZGX_GAME_SOURCES})
target_include_directories(fzgx_game PUBLIC ${PROJECT_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(fzgx_game PUBLIC fzgx_port)
# Floats as on the console (docs/FLOATS.md, docs/CODING.md): the compiler never fuses a * b + c by itself
# (-ffp-contract=off; the game code writes every fused multiply-add of the original with game.h's ppc_fmadds & co.),
# and on x86-64 fmaf / fma are single FMA3 instructions (-mfma; MSVC /arch:AVX2), not library calls. The program checks
# the processor at startup, before any game code runs (src/app/cpu_check.cpp, compiled without these flags). ARM64
# has fused multiply-add instructions in its base instruction set. fzgx_game_floats carries the flags, for other
# targets that compile game code.
add_library(fzgx_game_floats INTERFACE)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64|x64|X64)$")
  set(FZGX_X86_64 ON)
else()
  set(FZGX_X86_64 OFF)
endif()
if(CMAKE_C_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")  # cl, clang-cl
  if(FZGX_X86_64)
    target_compile_options(fzgx_game_floats INTERFACE $<$<COMPILE_LANGUAGE:C>:/arch:AVX2>)
  endif()
  if(CMAKE_C_COMPILER_ID MATCHES "Clang")
    target_compile_options(fzgx_game_floats INTERFACE $<$<COMPILE_LANGUAGE:C>:-ffp-contract=off>)
  else()
    target_compile_options(fzgx_game_floats INTERFACE $<$<COMPILE_LANGUAGE:C>:/fp:precise>)  # no contraction
  endif()
elseif(CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options(fzgx_game_floats INTERFACE $<$<COMPILE_LANGUAGE:C>:-ffp-contract=off>)
  if(FZGX_X86_64)
    target_compile_options(fzgx_game_floats INTERFACE $<$<COMPILE_LANGUAGE:C>:-mfma>)
  endif()
endif()
target_link_libraries(fzgx_game PRIVATE fzgx_game_floats)
if(CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options(fzgx_game PRIVATE $<$<COMPILE_LANGUAGE:C>:-Wno-unused-parameter -Wno-missing-field-initializers>)
  # Globals the original sets and never reads (game.c, replay/_prolog.c) are kept as decompiled: newer clang (23) warns
  # about them with -Wunused-but-set-global, which older compilers do not know (hence the check).
  include(CheckCCompilerFlag)
  check_c_compiler_flag(-Wunused-but-set-global FZGX_C_HAS_WUNUSED_BUT_SET_GLOBAL)
  if(FZGX_C_HAS_WUNUSED_BUT_SET_GLOBAL)
    target_compile_options(fzgx_game PRIVATE $<$<COMPILE_LANGUAGE:C>:-Wno-unused-but-set-global>)
  endif()
endif()

# Fresh data for the menu modules (fze.<name>.rel, src/game/<name>/): on the console a module is read from the disc
# every time its mode starts, with the initial .data and a zeroed .bss. The statics of each module's files go to the
# module's own linker sections (dol/module_sections.h, force-included with -DFZGX_MODULE=<name>); dol/modules.c
# restores them before the module's _prolog (docs/ARCHITECTURE.md "Menu modules"). Needs clang
# (#pragma clang section). main.rel (src/game/main) and main.dol (src/game/dol) are loaded once and keep theirs.
set(FZGX_MENU_MODULES title sel option customize car_colchg movie story replay pilotpoint winning profile interview)
option(FZGX_MODULE_FRESH_DATA "menu modules start with fresh statics on every load (OFF only to compare)" ON)
if(NOT FZGX_MODULE_FRESH_DATA)
  set(FZGX_MODULE_SECTIONS OFF)
elseif(CMAKE_C_COMPILER_ID MATCHES "Clang")
  set(FZGX_MODULE_SECTIONS ON)
else()
  set(FZGX_MODULE_SECTIONS OFF)
  message(WARNING "fzgx: ${CMAKE_C_COMPILER_ID} has no #pragma clang section; menu modules keep their statics "
                  "between two loads (see src/game/dol/module_sections.h)")
endif()
set(FZGX_MODULE_SECTIONS ${FZGX_MODULE_SECTIONS} CACHE INTERNAL "menu module statics in per-module sections")
# fzgx_module_sources(<module> <files...>): compiles C files as part of a menu module's data (used for the module
# folders here and for tests/game/test_module_data).
function(fzgx_module_sources module)
  if(NOT FZGX_MODULE_SECTIONS)
    return()
  endif()
  set(header ${PROJECT_SOURCE_DIR}/src/game/dol/module_sections.h)
  if(CMAKE_C_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    set(force_include "/FI${header}")
  else()
    set(force_include "-include;${header}")
  endif()
  set_property(SOURCE ${ARGN} APPEND PROPERTY COMPILE_OPTIONS ${force_include})
  set_property(SOURCE ${ARGN} APPEND PROPERTY COMPILE_DEFINITIONS FZGX_MODULE=${module})
  set_property(SOURCE ${ARGN} APPEND PROPERTY OBJECT_DEPENDS ${header})
  if(FZGX_SANITIZE STREQUAL "address")
    set_property(SOURCE ${ARGN} APPEND PROPERTY COMPILE_OPTIONS "-mllvm;-asan-globals=0")  # see below
  endif()
endfunction()
# The checking build (FZGX_SANITIZE=address, docs/OUT_OF_BOUNDS.md): the menu modules' statics get no sanitizer red
# zones (-asan-globals=0). With them the sanitizer moves the initialised statics out of their #pragma clang section
# (each module load would then keep the last load's values, silently), and modules.c's copies of the whole sections
# would run into the red zones. Reads past those statics are then seen only by the array-bounds check (a direct
# subscript).
if(FZGX_SANITIZE STREQUAL "address")
  set_property(SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/dol/modules.c APPEND PROPERTY COMPILE_OPTIONS "-mllvm;-asan-globals=0")
endif()
foreach(module IN LISTS FZGX_MENU_MODULES)
  file(GLOB module_sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/${module}/*.c)
  fzgx_module_sources(${module} ${module_sources})
endforeach()
if(FZGX_MODULE_SECTIONS)
  target_compile_definitions(fzgx_game PUBLIC FZGX_MODULE_SECTIONS=1)
endif()
