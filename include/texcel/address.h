#ifndef TEXCEL_ADDRESS_H
#define TEXCEL_ADDRESS_H

#include <stdbool.h>
#include <stddef.h>

typedef struct { size_t row, col; } CellAddress;

/* Parse a full A1 reference (optional $ anchors); coordinates are zero based. */
bool address_parse(const char *text, CellAddress *out);
/* Parse a reference prefix, for the formula lexer. Return bytes consumed. */
size_t address_parse_prefix(const char *text, CellAddress *out);
bool address_format(CellAddress address, char *buffer, size_t capacity);
bool address_column_name(size_t col, char *buffer, size_t capacity);

#endif
