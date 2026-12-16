/* module_sections.h - puts the writable statics of a menu module into the module's own linker sections, so that the
 * module starts with fresh data every time it is loaded (modules.h: modules_fresh_data).
 *
 * port: on the console main.rel reads a menu module (fze.<name>.rel) from the disc every time its mode starts: the
 * module's .data has the initial values of the file again and its .bss is zeroed. Natively the modules are part of
 * the executable and their C statics would keep the values of the previous visit. The build force-includes this
 * header into every .c file of src/game/<name>/ (src/game/CMakeLists.txt, fzgx_module_sources: -include plus
 * -DFZGX_MODULE=<name>); the pragma makes clang place every non-const object with static storage of the file
 * (globals, file statics, function-local statics) in the module's sections. Nothing in the source files changes.
 *
 *   PE/COFF (Windows)  .data$fzm_<name>_m and .bss$fzm_<name>_m: grouped sections; the linker (lld, link.exe) merges
 *                      them into .data/.bss ordered by the text after '$', so modules.c brackets each module with
 *                      marker variables in .data$fzm_<name>_a / _z and .bss$fzm_<name>_a / _z.
 *   ELF (Linux)        fzm_<name>_data and fzm_<name>_bss: section names that are C identifiers, the linker defines
 *                      __start_<section> / __stop_<section> (declared weak in modules.c: a module without .bss has
 *                      no section).
 *   Mach-O (macOS)     __DATA,fzmd_<name> and __DATA,fzmb_<name> (section names have at most 16 characters); the
 *                      linker defines section$start$__DATA$fzmd_<name> / section$end$__DATA$fzmd_<name>.
 *
 * const objects stay in the read-only data (nothing to restore). Not covered: file-scope compound literals that are
 * not const (clang puts them in plain .data; do not use them in module code - tools/check_module_sections.py, ctest
 * game_module_sections, finds them). Other compilers build without the mechanism (FZGX_MODULE_SECTIONS undefined);
 * MSVC could use #pragma data_seg / bss_seg with the COFF names.
 * No source file includes it (the build does, above). More: docs/ARCHITECTURE.md "Menu modules". */
/* Subsystem document: docs/game/program.md */
#ifndef FZGX_DOL_MODULE_SECTIONS_H
#define FZGX_DOL_MODULE_SECTIONS_H

#if defined(FZGX_MODULE) && defined(__clang__)

#define FZM_STR_(x) #x
#define FZM_STR(x) FZM_STR_(x)
#define FZM_PRAGMA_(x) _Pragma(#x)
#define FZM_PRAGMA(x) FZM_PRAGMA_(x)

#if defined(_WIN32)
FZM_PRAGMA(clang section data = ".data$fzm_" FZM_STR(FZGX_MODULE) "_m" bss = ".bss$fzm_" FZM_STR(FZGX_MODULE) "_m")
#elif defined(__APPLE__)
FZM_PRAGMA(clang section data = "__DATA,fzmd_" FZM_STR(FZGX_MODULE) bss = "__DATA,fzmb_" FZM_STR(FZGX_MODULE))
#else
FZM_PRAGMA(clang section data = "fzm_" FZM_STR(FZGX_MODULE) "_data" bss = "fzm_" FZM_STR(FZGX_MODULE) "_bss")
#endif

#endif

#endif
