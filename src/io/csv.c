#define _POSIX_C_SOURCE 200809L
#include "texcel/io.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "platform.h"

static void fail(char *error, size_t cap, const char *message) {
    if (error && cap) snprintf(error, cap, "%s", message);
}

typedef struct {
    Sheet *sheet;
    size_t rows, cols;
    char *error;
    size_t capacity;
} Reader;

static bool put_field(Reader *reader, size_t row, size_t col, char *field) {
    if (row >= TEXCEL_MAX_CELLS || col >= TEXCEL_MAX_CELLS) {
        fail(reader->error, reader->capacity, "CSV exceeds cell limit");
        return false;
    }
    if (row + 1 > reader->rows) reader->rows = row + 1;
    if (col + 1 > reader->cols) reader->cols = col + 1;
    if (reader->rows > TEXCEL_MAX_CELLS / reader->cols) {
        fail(reader->error, reader->capacity, "CSV exceeds cell limit");
        return false;
    }
    if (reader->sheet && !sheet_set(reader->sheet, row, col, field)) {
        fail(reader->error, reader->capacity, "Cannot store CSV cell");
        return false;
    }
    return true;
}

/* The same bounded parser validates the entire file before allocating a sheet.
 * Quoted fields may contain CR/LF; quotes elsewhere are syntax errors. */
static bool read_csv(FILE *file, Reader *reader) {
    enum { START, PLAIN, QUOTED, CLOSED } state = START;
    char field[TEXCEL_MAX_INPUT + 1];
    size_t length = 0, row = 0, col = 0;
    bool pending = false;
    unsigned char prefix[3];
    size_t count = fread(prefix, 1, 3, file);
    if (!(count == 3 && prefix[0] == 0xef && prefix[1] == 0xbb && prefix[2] == 0xbf)) {
        if (fseek(file, 0, SEEK_SET) != 0) goto io_error;
    }
    for (;;) {
        int ch = fgetc(file);
        if (ch == EOF) {
            if (ferror(file)) goto io_error;
            if (state == QUOTED) goto syntax_error;
            if (pending) {
                field[length] = '\0';
                if (!put_field(reader, row, col, field)) return false;
            }
            return true;
        }
        if (ch == '\0') goto syntax_error;
        pending = true;
        if (state == QUOTED) {
            if (ch == '"') { state = CLOSED; continue; }
        } else if (state == CLOSED && ch == '"') {
            state = QUOTED;
        } else if (ch == ',' || ch == '\r' || ch == '\n') {
            field[length] = '\0';
            if (!put_field(reader, row, col, field)) return false;
            length = 0;
            state = START;
            if (ch == ',') ++col;
            else {
                ++row;
                col = 0;
                pending = false;
                if (ch == '\r') {
                    int next = fgetc(file);
                    if (next != '\n' && next != EOF && ungetc(next, file) == EOF) goto io_error;
                    if (next == EOF && ferror(file)) goto io_error;
                }
            }
            continue;
        } else if (state == CLOSED) goto syntax_error;
        else if (ch == '"') {
            if (state != START) goto syntax_error;
            state = QUOTED;
            continue;
        } else state = PLAIN;
        if (length >= TEXCEL_MAX_INPUT) {
            fail(reader->error, reader->capacity, "CSV cell exceeds maximum input length");
            return false;
        }
        field[length++] = (char)ch;
    }
syntax_error:
    fail(reader->error, reader->capacity, "Invalid CSV quoting or NUL byte");
    return false;
io_error:
    fail(reader->error, reader->capacity, "Cannot read or rewind CSV file");
    return false;
}

Sheet *sheet_load_csv(const char *path, size_t min_rows, size_t min_cols,
                      char *error, size_t capacity) {
    fail(error, capacity, "");
    if (!path) { fail(error, capacity, "Missing CSV path"); return NULL; }
    FILE *file = texcel_fopen(path, "rb");
    if (!file) { fail(error, capacity, "Cannot open CSV file"); return NULL; }
    Reader reader = {NULL, 0, 0, error, capacity};
    Sheet *sheet = NULL;
    if (!read_csv(file, &reader)) goto done;
    size_t rows = reader.rows > min_rows ? reader.rows : min_rows;
    size_t cols = reader.cols > min_cols ? reader.cols : min_cols;
    if (!rows) rows = 1;
    if (!cols) cols = 1;
    if (cols > TEXCEL_MAX_CELLS || rows > TEXCEL_MAX_CELLS / cols) {
        fail(error, capacity, "Requested sheet exceeds cell limit"); goto done;
    }
    if (fseek(file, 0, SEEK_SET) != 0) {
        fail(error, capacity, "Cannot rewind CSV file"); goto done;
    }
    sheet = sheet_create(rows, cols);
    if (!sheet) { fail(error, capacity, "Cannot allocate CSV sheet"); goto done; }
    reader.sheet = sheet;
    sheet_begin_batch(sheet);
    bool ok = read_csv(file, &reader);
    sheet_end_batch(sheet);
    if (!ok) { sheet_destroy(sheet); sheet = NULL; }
done:
    if (fclose(file) != 0 && sheet) {
        fail(error, capacity, "Cannot close CSV file");
        sheet_destroy(sheet); sheet = NULL;
    }
    return sheet;
}

static bool write_field(FILE *file, const char *text) {
    bool quoted = strpbrk(text, ",\"\r\n") != NULL;
    if (quoted && fputc('"', file) == EOF) return false;
    for (; *text; ++text) {
        if (*text == '"' && fputc('"', file) == EOF) return false;
        if (fputc((unsigned char)*text, file) == EOF) return false;
    }
    return !quoted || fputc('"', file) != EOF;
}

/* A temporary sibling must not append to the destination's basename: a legal
 * 250-byte filename would otherwise exceed the filesystem component limit.
 * Preserve the parent (and Windows drive-relative prefix) so rename stays on
 * the same volume and retains its all-or-nothing replacement behavior. */
static char *temporary_sibling(const char *path) {
    static const char name[] = ".texcel-XXXXXX";
    const char *separator = strrchr(path, '/');
#ifdef _WIN32
    const char *backslash = strrchr(path, '\\');
    if (backslash && (!separator || backslash > separator)) separator = backslash;
#endif
    size_t prefix = separator ? (size_t)(separator - path) + 1 : 0;
#ifdef _WIN32
    if (!prefix && path[0] && path[1] == ':') prefix = 2;
#endif
    if (prefix > (size_t)-1 - sizeof(name)) return NULL;
    char *temporary = malloc(prefix + sizeof(name));
    if (!temporary) return NULL;
    memcpy(temporary, path, prefix);
    memcpy(temporary + prefix, name, sizeof(name));
    return temporary;
}

/* Write beside the destination, then atomically replace it only after close. */
static bool save_csv(const Sheet *sheet, const char *path, bool values,
                     char *error, size_t capacity) {
    fail(error, capacity, "");
    if (!sheet || !path || !*path) { fail(error, capacity, "Missing sheet or CSV path"); return false; }
    char *temp = temporary_sibling(path);
    if (!temp) { fail(error, capacity, "Cannot allocate temporary path"); return false; }
    FILE *file = texcel_tempfile(temp);
    if (!file) { free(temp); fail(error, capacity, "Cannot create temporary CSV file"); return false; }
    size_t rows = 0, cols = 0;
    sheet_used_extent(sheet, &rows, &cols);
    bool ok = true;
    for (size_t r = 0; ok && r < rows; ++r) {
        for (size_t c = 0; ok && c < cols; ++c) {
            char buffer[TEXCEL_MAX_INPUT + 64];
            const char *text = sheet_raw(sheet, r, c);
            if (values) {
                Value value = sheet_value(sheet, r, c);
                if (value.kind == VALUE_TEXT) text = value.text;
                else { value_format(value, buffer, sizeof buffer); text = buffer; }
            }
            if (c && fputc(',', file) == EOF) ok = false;
            if (ok) ok = write_field(file, text ? text : "");
        }
        if (ok && fputs("\r\n", file) == EOF) ok = false;
    }
    if (fclose(file) != 0) ok = false;
    if (ok && texcel_replace_file(temp, path) != 0) ok = false;
    if (!ok) { texcel_remove_file(temp); fail(error, capacity, "Cannot write or replace CSV file"); }
    free(temp);
    return ok;
}

bool sheet_save_csv(const Sheet *sheet, const char *path, char *error, size_t capacity) {
    return save_csv(sheet, path, false, error, capacity);
}
bool sheet_export_values(const Sheet *sheet, const char *path, char *error, size_t capacity) {
    return save_csv(sheet, path, true, error, capacity);
}
