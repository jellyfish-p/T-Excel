#ifndef TEXCEL_SHEET_H
#define TEXCEL_SHEET_H

#include "texcel/address.h"
#include "texcel/value.h"
#include <stdbool.h>
#include <stddef.h>

#define TEXCEL_MAX_INPUT 4096
#define TEXCEL_DEFAULT_ROWS 1000
#define TEXCEL_DEFAULT_COLS 52
#define TEXCEL_MAX_CELLS 1000000

typedef struct Sheet Sheet;
typedef struct {
    size_t changed_cells;
    size_t evaluated_cells;
    size_t formula_evaluations;
    size_t cycle_cells;
    size_t revision;
} RecalcStats;

Sheet *sheet_create(size_t rows, size_t cols);
void sheet_destroy(Sheet *sheet);
size_t sheet_rows(const Sheet *sheet);
size_t sheet_cols(const Sheet *sheet);
/* Store raw text; strings starting '=' are formulas; leading apostrophe forces text.
 * Syntax/reference errors are stored as cell error values, not rejected edits.
 * Allocation/coordinate/length failures leave the old cell intact. */
bool sheet_set(Sheet *sheet, size_t row, size_t col, const char *input);
const char *sheet_raw(const Sheet *sheet, size_t row, size_t col);
Value sheet_value(const Sheet *sheet, size_t row, size_t col);
const char *sheet_error_detail(const Sheet *sheet, size_t row, size_t col);
/* Nestable batches defer recalculation. Read computed values after the final end. */
void sheet_begin_batch(Sheet *sheet);
void sheet_end_batch(Sheet *sheet);
void sheet_recalculate(Sheet *sheet);
RecalcStats sheet_stats(const Sheet *sheet);
size_t sheet_dependency_count(const Sheet *sheet, size_t row, size_t col);
size_t sheet_dependent_count(const Sheet *sheet, size_t row, size_t col);
void sheet_used_extent(const Sheet *sheet, size_t *rows, size_t *cols);

#endif
