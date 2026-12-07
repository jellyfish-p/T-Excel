#ifndef TEXCEL_IO_H
#define TEXCEL_IO_H

#include "texcel/sheet.h"

/* CSV stores raw formulas; load creates a new sheet so failed loads are atomic.
 * UTF-8, quoted commas/newlines and escaped double quotes are supported. */
bool sheet_save_csv(const Sheet *sheet, const char *path, char *error, size_t capacity);
Sheet *sheet_load_csv(const char *path, size_t min_rows, size_t min_cols,
                      char *error, size_t capacity);
bool sheet_export_values(const Sheet *sheet, const char *path, char *error, size_t capacity);

#endif
