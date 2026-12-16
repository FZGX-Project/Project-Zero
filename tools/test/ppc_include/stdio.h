/* Stand-in of the C library header for the console layout dump of tools/test/state_log.py (clang --target=powerpc-unknown-eabi has no C library). Declarations only. */
#pragma once
#include <stddef.h>
#include <stdarg.h>
typedef struct FILE FILE;
FILE* fopen(const char*, const char*);
size_t fread(void*, size_t, size_t, FILE*);
size_t fwrite(const void*, size_t, size_t, FILE*);
int fflush(FILE*);
int fclose(FILE*);
int printf(const char*, ...);
int fprintf(FILE*, const char*, ...);
int sprintf(char*, const char*, ...);
int snprintf(char*, size_t, const char*, ...);
int vsprintf(char*, const char*, va_list);
int vsnprintf(char*, size_t, const char*, va_list);
