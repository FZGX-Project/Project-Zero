/* The implementation of pl_mpeg (pl_mpeg.h, MIT) for the native Sofdec player (src/port/cri/mwsfd.cpp): only the
 * MPEG-1 video decoder is used; no stdio file access. */
#define PL_MPEG_IMPLEMENTATION
#define PLM_NO_STDIO
/* pl_mpeg.h's declarations use size_t after including only <stdint.h>, which declares it with llvm-mingw's headers
 * but not with glibc's (Linux). */
#include <stddef.h>
#include "pl_mpeg.h"
