/* Stand-in of the C library header for the console layout dump of tools/test/state_log.py (clang --target=powerpc-unknown-eabi has no C library). Declarations only. */
#pragma once
#include <stddef.h>
void* memcpy(void*,const void*,size_t);void* memset(void*,int,size_t);int memcmp(const void*,const void*,size_t);size_t strlen(const char*);char* strcpy(char*,const char*);int strcmp(const char*,const char*);char* strncpy(char*,const char*,size_t);char* strcat(char*,const char*);void* memmove(void*,const void*,size_t);int strncmp(const char*,const char*,size_t);char* strchr(const char*,int);
