#include "texcel/io.h"
#include "texcel/ui.h"
#include "app/demo.h"
#include <locale.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "platform.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#define isatty _isatty
#define STDIN_FILENO 0
#define STDOUT_FILENO 1
#else
#include <unistd.h>
#endif

static void usage(const char *program)
{
    printf("T-Excel %s - C17 spreadsheet with incremental calculation\n\n"
           "Usage: %s [--demo | --empty | file.csv]\n"
           "       %s --eval 'SUM(1,2,3)'\n"
           "       %s --check file.csv\n"
           "       %s --export-values input.csv output.csv\n\n"
           "No arguments starts an editable sales-plan demo.\n"
           "F1 help | F2 edit | Ctrl+S save | Ctrl+O open | Ctrl+Q quit\n"
           "--check prints populated cells and returns 2 for formula errors.\n"
           "CSV saves raw formulas; this program does not read XLSX files.\n",
           TEXCEL_VERSION, program, program, program, program);
}

static int evaluate_argument(const char *input)
{
    Sheet *sheet = sheet_create(TEXCEL_DEFAULT_ROWS, TEXCEL_DEFAULT_COLS);
    if (!sheet) { fputs("Cannot allocate sheet\n", stderr); return 1; }
    char formula[TEXCEL_MAX_INPUT + 1];
    size_t length = strlen(input), prefix = *input == '=' ? 0u : 1u;
    if (length > TEXCEL_MAX_INPUT - prefix) {
        fputs("Formula exceeds input limit\n", stderr); sheet_destroy(sheet); return 1;
    }
    if (prefix) formula[0] = '=';
    memcpy(formula + prefix, input, length + 1);
    if (!sheet_set(sheet, 0, 0, formula)) { sheet_destroy(sheet); return 1; }
    Value value = sheet_value(sheet, 0, 0);
    char buffer[TEXCEL_MAX_INPUT + 1];
    value_format(value, buffer, sizeof(buffer));
    puts(buffer);
    int result = value.kind == VALUE_ERROR ? 2 : 0;
    if (result) fprintf(stderr, "%s\n", sheet_error_detail(sheet, 0, 0));
    sheet_destroy(sheet);
    return result;
}

static Sheet *load(const char *path)
{
    char error[256];
    Sheet *sheet = sheet_load_csv(path, TEXCEL_DEFAULT_ROWS, TEXCEL_DEFAULT_COLS, error, sizeof(error));
    if (!sheet) fprintf(stderr, "%s: %s\n", path, error);
    return sheet;
}

static int check_file(const char *path)
{
    Sheet *sheet = load(path);
    if (!sheet) return 1;
    size_t rows, cols, errors = 0, populated = 0;
    sheet_used_extent(sheet, &rows, &cols);
    for (size_t row = 0; row < rows; ++row) {
        for (size_t col = 0; col < cols; ++col) {
            if (!*sheet_raw(sheet, row, col)) continue;
            char address[64], text[TEXCEL_MAX_INPUT + 1];
            address_format((CellAddress){row, col}, address, sizeof(address));
            Value value = sheet_value(sheet, row, col);
            value_format(value, text, sizeof(text));
            printf("%s\t%s\n", address, text);
            ++populated;
            if (value.kind == VALUE_ERROR) ++errors;
        }
    }
    RecalcStats stats = sheet_stats(sheet);
    printf("%zu populated cells, %zu formulas evaluated, %zu errors\n",
           populated, stats.formula_evaluations, errors);
    sheet_destroy(sheet);
    return errors ? 2 : 0;
}

static int export_file(const char *input, const char *output)
{
    Sheet *sheet = load(input);
    if (!sheet) return 1;
    char error[256];
    bool ok = sheet_export_values(sheet, output, error, sizeof(error));
    if (!ok) fprintf(stderr, "%s: %s\n", output, error);
    sheet_destroy(sheet);
    return ok ? 0 : 1;
}

static int interactive(const char *path, bool empty)
{
#ifndef TEXCEL_HAS_UI
    (void)path; (void)empty;
    fputs("This build has no terminal UI. Configure with -DTEXCEL_BUILD_UI=ON.\n", stderr);
    return 1;
#else
    if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) {
        fputs("The spreadsheet UI needs an interactive terminal. Use --check or --eval in scripts.\n", stderr);
        return 1;
    }
    Sheet *sheet = path ? load(path) : sheet_create(TEXCEL_DEFAULT_ROWS, TEXCEL_DEFAULT_COLS);
    if (!sheet) return 1;
    if (!path && !empty && !demo_populate(sheet)) {
        fputs("Cannot populate demo\n", stderr); sheet_destroy(sheet); return 1;
    }
    int result = ui_run(&sheet, path);
    sheet_destroy(sheet);
    return result;
#endif
}

static int run_arguments(int argc, char **argv)
{
    /* Wide input follows the user's locale; formula decimals always use '.'. */
    setlocale(LC_CTYPE, "");
    if (argc == 1) return interactive(NULL, false);
    if (argc == 2 && strcmp(argv[1], "--help") == 0) { usage(argv[0]); return 0; }
    if (argc == 2 && strcmp(argv[1], "--version") == 0) { puts("T-Excel " TEXCEL_VERSION); return 0; }
    if (argc == 3 && strcmp(argv[1], "--eval") == 0) return evaluate_argument(argv[2]);
    if (argc == 3 && strcmp(argv[1], "--check") == 0) return check_file(argv[2]);
    if (argc == 4 && strcmp(argv[1], "--export-values") == 0) return export_file(argv[2], argv[3]);
    if (argc == 2 && strcmp(argv[1], "--empty") == 0) return interactive(NULL, true);
    if (argc == 2 && strcmp(argv[1], "--demo") == 0) return interactive(NULL, false);
    if (argc == 2 && argv[1][0] != '-') return interactive(argv[1], false);
    usage(argv[0]);
    return 1;
}

#ifdef _WIN32
int wmain(int argc, wchar_t **wide_argv) {
    char **argv = calloc((size_t)argc + 1, sizeof *argv);
    if (!argv) return 1;
    int converted = 0;
    for (; converted < argc; ++converted) {
        argv[converted] = texcel_wide_to_utf8(wide_argv[converted]);
        if (!argv[converted]) break;
    }
    UINT saved_output_cp = GetConsoleOutputCP();
    if (saved_output_cp) SetConsoleOutputCP(CP_UTF8);
    int result = converted == argc ? run_arguments(argc, argv) : 1;
    /* Complete UTF-8 output before restoring the host console's code page;
     * stdio is allowed to retain buffered bytes until process shutdown. */
    if (fflush(stdout) == EOF) result = 1;
    if (fflush(stderr) == EOF) result = 1;
    if (saved_output_cp) SetConsoleOutputCP(saved_output_cp);
    for (int i = 0; i < converted; ++i) free(argv[i]);
    free(argv); return result;
}
#else
int main(int argc, char **argv) { return run_arguments(argc, argv); }
#endif
