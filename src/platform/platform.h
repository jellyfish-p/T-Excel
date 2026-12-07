#ifndef TEXCEL_PLATFORM_H
#define TEXCEL_PLATFORM_H
#include <stddef.h>
#include <stdio.h>
#include <wchar.h>

/* Paths are UTF-8 on every platform; all returned streams belong to the caller.
 * Windows resolves long paths at the OS boundary without changing caller buffers.
 * Temp templates end in XXXXXX; successful calls exclusively create the file. */
FILE *texcel_fopen(const char *path, const char *mode);
FILE *texcel_tempfile(char *path_template);
int texcel_replace_file(const char *temporary, const char *destination);
int texcel_remove_file(const char *path);
#ifdef _WIN32
wchar_t *texcel_utf8_to_wide(const char *text);
char *texcel_wide_to_utf8(const wchar_t *text);
#endif
#endif
