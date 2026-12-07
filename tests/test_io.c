#define _POSIX_C_SOURCE 200809L
#include "texcel/io.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "platform.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <direct.h>
#include <io.h>
#define unlink _unlink
#define rmdir _rmdir
#define make_directory(path) _mkdir(path)
#else
#include <unistd.h>
#define make_directory(path) mkdir(path, 0700)
#endif
#include <sys/stat.h>

static void contents(const char *path, const char *text) {
    FILE *file = fopen(path, "wb");
    assert(file);
    assert(fwrite(text, 1, strlen(text), file) == strlen(text));
    assert(fclose(file) == 0);
}

/* Use a unique parent so a long legal basename cannot overwrite any unrelated
 * file. On Windows this also exceeds MAX_PATH after resolving the full path. */
static void long_filename_roundtrip(Sheet *sheet) {
    char directory[] = "texcel-long-name-XXXXXX";
    FILE *temporary = texcel_tempfile(directory);
    assert(temporary && fclose(temporary) == 0);
    assert(texcel_remove_file(directory) == 0);
    assert(make_directory(directory) == 0);
    char name[251], path[512], error[256];
    memset(name, 'x', 246);
    memcpy(name + 246, ".csv", 5);
    int length = snprintf(path, sizeof(path), "%s/%s", directory, name);
    assert(length > 0 && (size_t)length < sizeof(path));
    assert(sheet_save_csv(sheet, path, error, sizeof(error)));
    /* Replacement, read and delete must use the same long-path convention. */
    assert(sheet_save_csv(sheet, path, error, sizeof(error)));
    Sheet *copy = sheet_load_csv(path, 0, 0, error, sizeof(error));
    assert(copy && strcmp(sheet_raw(copy, 0, 0), sheet_raw(sheet, 0, 0)) == 0);
    sheet_destroy(copy);
    assert(texcel_remove_file(path) == 0);
    assert(rmdir(directory) == 0);
}

#ifdef _WIN32
/* Build fixture directories through explicit extended names so the test does
 * not depend on registry LongPathsEnabled or an executable manifest. */
static wchar_t *extended_fixture_path(const char *path) {
    wchar_t *wide = texcel_utf8_to_wide(path);
    assert(wide);
    DWORD capacity = GetFullPathNameW(wide, 0, NULL, NULL);
    assert(capacity);
    wchar_t *absolute = calloc((size_t)capacity, sizeof(*absolute));
    assert(absolute);
    DWORD length = GetFullPathNameW(wide, capacity, absolute, NULL);
    free(wide);
    assert(length && length < capacity);
    bool unc = absolute[0] == L'\\' && absolute[1] == L'\\';
    size_t prefix = unc ? 8u : 4u, skip = unc ? 2u : 0u;
    wchar_t *result = calloc(prefix + (size_t)length - skip + 1, sizeof(*result));
    assert(result);
    memcpy(result, unc ? L"\\\\?\\UNC\\" : L"\\\\?\\", prefix * sizeof(*result));
    memcpy(result + prefix, absolute + skip, ((size_t)length - skip + 1) * sizeof(*result));
    free(absolute);
    return result;
}

static void windows_long_directory_roundtrip(Sheet *sheet) {
    static const char component[] = "/abcdefghijklmnopqrstuvwxyz0123456789";
    char directory[] = "texcel-long-path-XXXXXX";
    FILE *temporary = texcel_tempfile(directory);
    assert(temporary && fclose(temporary) == 0);
    assert(texcel_remove_file(directory) == 0);
    char nested[1024];
    snprintf(nested, sizeof(nested), "%s", directory);
    size_t lengths[9];
    for (size_t level = 0; level < 9; ++level) {
        if (level) {
            size_t end = strlen(nested);
            memcpy(nested + end, component, sizeof(component));
        }
        lengths[level] = strlen(nested);
        wchar_t *wide = extended_fixture_path(nested);
        assert(CreateDirectoryW(wide, NULL));
        free(wide);
    }
    char path[1200], error[256];
    snprintf(path, sizeof(path), "%s/中文.csv", nested);
    assert(strlen(path) > MAX_PATH);
    assert(sheet_save_csv(sheet, path, error, sizeof(error)));
    assert(sheet_save_csv(sheet, path, error, sizeof(error)));
    Sheet *copy = sheet_load_csv(path, 0, 0, error, sizeof(error));
    assert(copy && strcmp(sheet_raw(copy, 0, 0), sheet_raw(sheet, 0, 0)) == 0);
    sheet_destroy(copy);
    assert(texcel_remove_file(path) == 0);
    for (size_t level = 9; level > 0; --level) {
        nested[lengths[level - 1]] = '\0';
        wchar_t *wide = extended_fixture_path(nested);
        assert(RemoveDirectoryW(wide));
        free(wide);
    }
    assert(!texcel_utf8_to_wide("\xff"));
    const wchar_t unpaired_surrogate[] = {0xd800, 0};
    assert(!texcel_wide_to_utf8(unpaired_surrogate));
}
#endif

int main(void) {
    char path[] = "texcel-csv-test-XXXXXX";
    FILE *temporary = texcel_tempfile(path);
    assert(temporary);
    assert(fclose(temporary) == 0);
    char error[256];
    Sheet *sheet = sheet_create(5, 5);
    assert(sheet);
    sheet_begin_batch(sheet);
    assert(sheet_set(sheet, 0, 0, "中文 UTF-8"));
    assert(sheet_set(sheet, 0, 1, "hello,\"world\""));
    assert(sheet_set(sheet, 1, 0, "line one\r\nline two\n最后"));
    assert(sheet_set(sheet, 1, 1, "=1+2"));
    assert(sheet_set(sheet, 2, 0, "'=SUM(1,2)"));
    assert(sheet_set(sheet, 2, 1, "=IF(1,\"中文,\"\"引号\"\"\",0)"));
    sheet_end_batch(sheet);
    assert(sheet_save_csv(sheet, path, error, sizeof error));
    Sheet *copy = sheet_load_csv(path, 5, 6, error, sizeof error);
    assert(copy);
    assert(sheet_rows(copy) == 5 && sheet_cols(copy) == 6);
    for (size_t r = 0; r < 3; ++r)
        for (size_t c = 0; c < 2; ++c)
            assert(strcmp(sheet_raw(sheet, r, c), sheet_raw(copy, r, c)) == 0);
    assert(sheet_value(copy, 1, 1).number == 3);
    sheet_destroy(copy);
    assert(sheet_export_values(sheet, path, error, sizeof error));
    copy = sheet_load_csv(path, 0, 0, error, sizeof error);
    assert(copy && strcmp(sheet_raw(copy, 1, 1), "3") == 0);
    sheet_destroy(copy);

    contents(path, "\xef\xbb\xbf甲,,乙\r\n1,2,");
    copy = sheet_load_csv(path, 0, 0, error, sizeof error);
    assert(copy && sheet_rows(copy) == 2 && sheet_cols(copy) == 3);
    assert(strcmp(sheet_raw(copy, 0, 0), "甲") == 0);
    assert(strcmp(sheet_raw(copy, 0, 1), "") == 0);
    assert(strcmp(sheet_raw(copy, 1, 2), "") == 0);
    sheet_destroy(copy);
    contents(path, "");
    copy = sheet_load_csv(path, 3, 4, error, sizeof error);
    assert(copy && sheet_rows(copy) == 3 && sheet_cols(copy) == 4);
    assert(sheet_save_csv(copy, path, error, sizeof error));
    FILE *empty = fopen(path, "rb");
    assert(empty && fgetc(empty) == EOF);
    assert(fclose(empty) == 0);
    sheet_destroy(copy);
    contents(path, "\xef\xbb\xbf");
    copy = sheet_load_csv(path, 0, 0, error, sizeof error);
    assert(copy);
    sheet_destroy(copy);

    const char *invalid[] = {"\"unterminated", "a\"b", "\"x\"tail", "\"x\" \n"};
    for (size_t i = 0; i < sizeof invalid / sizeof invalid[0]; ++i) {
        contents(path, invalid[i]);
        assert(!sheet_load_csv(path, 0, 0, error, sizeof error));
        assert(error[0]);
    }
    char *long_input = malloc(TEXCEL_MAX_INPUT + 2);
    assert(long_input);
    memset(long_input, 'x', TEXCEL_MAX_INPUT + 1);
    long_input[TEXCEL_MAX_INPUT + 1] = '\0';
    contents(path, long_input);
    free(long_input);
    assert(!sheet_load_csv(path, 0, 0, error, sizeof error));
    /* Reject NUL rather than silently truncating a cell's persisted input. */
    FILE *binary = fopen(path, "wb");
    assert(binary);
    assert(fwrite("a\0b", 1, 3, binary) == 3);
    assert(fclose(binary) == 0);
    assert(!sheet_load_csv(path, 0, 0, error, sizeof error));
    /* A sparse-looking CSV still requires a bounded rectangular sheet. */
    FILE *oversized = fopen(path, "wb");
    assert(oversized);
    for (size_t r = 0; r < 1001; ++r) {
        for (size_t c = 1; c < 1000; ++c) assert(fputc(',', oversized) != EOF);
        assert(fputc('\n', oversized) != EOF);
    }
    assert(fclose(oversized) == 0);
    assert(!sheet_load_csv(path, 0, 0, error, sizeof error));
    /* The exact per-field boundary remains legal. */
    char boundary[TEXCEL_MAX_INPUT + 1];
    memset(boundary, 'x', TEXCEL_MAX_INPUT);
    boundary[TEXCEL_MAX_INPUT] = '\0';
    contents(path, boundary);
    copy = sheet_load_csv(path, 0, 0, error, sizeof error);
    assert(copy && strlen(sheet_raw(copy, 0, 0)) == TEXCEL_MAX_INPUT);
    sheet_destroy(copy);
    contents(path, "x");
    assert(!sheet_load_csv(path, TEXCEL_MAX_CELLS, 2, error, sizeof error));
    assert(!sheet_save_csv(sheet, "/no-such-texcel-directory/file.csv", error, sizeof error));
    assert(strcmp(sheet_raw(sheet, 0, 0), "中文 UTF-8") == 0);
    /* Force rename failure after writing: the existing destination survives,
     * and no temporary file is leaked into its parent directory. */
    char directory[] = "texcel-csv-dir-XXXXXX";
    temporary = texcel_tempfile(directory);
    assert(temporary);
    assert(fclose(temporary) == 0);
    assert(unlink(directory) == 0);
    assert(make_directory(directory) == 0);
    char destination[256];
    snprintf(destination, sizeof destination, "%s/existing", directory);
    assert(make_directory(destination) == 0);
    assert(!sheet_save_csv(sheet, destination, error, sizeof error));
#ifdef _WIN32
    struct _stat info;
    assert(_stat(destination, &info) == 0 && (info.st_mode & _S_IFMT) == _S_IFDIR);
#else
    struct stat info;
    assert(stat(destination, &info) == 0 && S_ISDIR(info.st_mode));
#endif
    assert(rmdir(destination) == 0);
    assert(rmdir(directory) == 0);
    char unicode_path[256];
    snprintf(unicode_path, sizeof unicode_path, "%s-中文-\xf0\x9f\x99\x82.csv", path);
    assert(sheet_save_csv(sheet, unicode_path, error, sizeof error));
    assert(sheet_set(sheet, 0, 0, "上海"));
    assert(sheet_save_csv(sheet, unicode_path, error, sizeof error));
    copy = sheet_load_csv(unicode_path, 0, 0, error, sizeof error);
    assert(copy && strcmp(sheet_raw(copy, 0, 0), "上海") == 0);
    sheet_destroy(copy);
    assert(texcel_remove_file(unicode_path) == 0);
    long_filename_roundtrip(sheet);
#ifdef _WIN32
    windows_long_directory_roundtrip(sheet);
#endif
    sheet_destroy(sheet);
    assert(unlink(path) == 0);
    puts("CSV tests passed");
    return 0;
}
