#define _POSIX_C_SOURCE 200809L
#include "platform.h"
#include <errno.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <stdint.h>

wchar_t *texcel_utf8_to_wide(const char *text) {
    if (!text) return NULL;
    int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, NULL, 0);
    if (!count) return NULL;
    wchar_t *wide = malloc((size_t)count * sizeof *wide);
    if (wide && !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, wide, count)) {
        free(wide); wide = NULL;
    }
    return wide;
}
char *texcel_wide_to_utf8(const wchar_t *text) {
    if (!text) return NULL;
    int count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, -1, NULL, 0, NULL, NULL);
    if (!count) return NULL;
    char *utf8 = malloc((size_t)count);
    if (utf8 && !WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, -1, utf8, count, NULL, NULL)) {
        free(utf8); utf8 = NULL;
    }
    return utf8;
}

/* Resolve relative/drive-relative paths before applying the extended-length
 * namespace. This keeps every file operation Unicode-safe beyond MAX_PATH
 * without depending on a machine-wide registry setting or an app manifest.
 * Explicit device/extended paths already name their namespace and stay intact. */
static wchar_t *file_path(const char *path) {
    if (!path || !*path) { errno = EINVAL; return NULL; }
    wchar_t *wide = texcel_utf8_to_wide(path);
    if (!wide) return NULL;
    for (wchar_t *p = wide; *p; ++p) if (*p == L'/') *p = L'\\';
    if (wcsncmp(wide, L"\\\\?\\", 4) == 0 || wcsncmp(wide, L"\\\\.\\", 4) == 0)
        return wide;

    DWORD capacity = GetFullPathNameW(wide, 0, NULL, NULL);
    if (!capacity || capacity > 32767u) { free(wide); return NULL; }
    wchar_t *absolute = malloc((size_t)capacity * sizeof(*absolute));
    if (!absolute) { free(wide); return NULL; }
    DWORD length = GetFullPathNameW(wide, capacity, absolute, NULL);
    free(wide);
    if (!length || length >= capacity) { free(absolute); return NULL; }
    if (length < MAX_PATH) return absolute;

    bool unc = absolute[0] == L'\\' && absolute[1] == L'\\';
    size_t prefix = unc ? 8u : 4u;
    size_t skip = unc ? 2u : 0u;
    size_t total = prefix + (size_t)length - skip;
    if (total >= 32767u) { free(absolute); errno = ENAMETOOLONG; return NULL; }
    wchar_t *extended = malloc((total + 1) * sizeof(*extended));
    if (extended) {
        memcpy(extended, unc ? L"\\\\?\\UNC\\" : L"\\\\?\\", prefix * sizeof(*extended));
        memcpy(extended + prefix, absolute + skip,
               ((size_t)length - skip + 1) * sizeof(*extended));
    }
    free(absolute);
    return extended;
}

FILE *texcel_fopen(const char *path, const char *mode) {
    wchar_t *wide_path = file_path(path), *wide_mode = texcel_utf8_to_wide(mode);
    FILE *file = wide_path && wide_mode ? _wfopen(wide_path, wide_mode) : NULL;
    free(wide_path); free(wide_mode);
    return file;
}
FILE *texcel_tempfile(char *path) {
    size_t length = strlen(path);
    if (length < 6 || strcmp(path + length - 6, "XXXXXX")) return NULL;
    static LONG sequence;
    for (unsigned attempt = 0; attempt < 128; ++attempt) {
        unsigned long long seed = GetTickCount64() ^ ((unsigned long long)GetCurrentProcessId() << 24)
                                  ^ ((unsigned long long)(unsigned long)InterlockedIncrement(&sequence) * 2654435761u);
        for (size_t i = 0; i < 6; ++i) {
            path[length - 6 + i] = "0123456789abcdefghijklmnopqrstuvwxyz"[seed % 36];
            seed /= 36;
        }
        wchar_t *wide = file_path(path);
        if (!wide) return NULL;
        HANDLE handle = CreateFileW(wide, GENERIC_READ | GENERIC_WRITE, 0, NULL,
                                     CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        DWORD error = GetLastError();
        free(wide);
        if (handle == INVALID_HANDLE_VALUE) {
            if (error == ERROR_FILE_EXISTS || error == ERROR_ALREADY_EXISTS) continue;
            return NULL;
        }
        int fd = _open_osfhandle((intptr_t)handle, _O_BINARY | _O_RDWR);
        if (fd < 0) { CloseHandle(handle); texcel_remove_file(path); return NULL; }
        FILE *file = _fdopen(fd, "wb");
        if (!file) { _close(fd); texcel_remove_file(path); }
        return file;
    }
    return NULL;
}
int texcel_replace_file(const char *temporary, const char *destination) {
    wchar_t *from = file_path(temporary), *to = file_path(destination);
    int result = from && to && MoveFileExW(from, to, MOVEFILE_REPLACE_EXISTING) ? 0 : -1;
    free(from); free(to);
    return result;
}
int texcel_remove_file(const char *path) {
    wchar_t *wide = file_path(path);
    int result = wide && DeleteFileW(wide) ? 0 : -1;
    free(wide);
    return result;
}
#else
#include <unistd.h>
FILE *texcel_fopen(const char *path, const char *mode) { return fopen(path, mode); }
FILE *texcel_tempfile(char *path) {
    int fd = mkstemp(path);
    if (fd < 0) return NULL;
    FILE *file = fdopen(fd, "wb");
    if (!file) { close(fd); unlink(path); }
    return file;
}
int texcel_replace_file(const char *from, const char *to) { return rename(from, to); }
int texcel_remove_file(const char *path) { return unlink(path); }
#endif
