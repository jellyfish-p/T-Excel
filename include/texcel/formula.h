#ifndef TEXCEL_FORMULA_H
#define TEXCEL_FORMULA_H

#include "texcel/address.h"
#include "texcel/value.h"
#include <stdbool.h>

typedef struct Formula Formula;
typedef Value (*FormulaResolver)(void *context, size_t cell_id);

/* Accepts an optional leading '='. Owns its AST and a unique reference list,
 * including every range member. NULL reports parse/limit/allocation failure. */
Formula *formula_parse(const char *expression, size_t rows, size_t cols,
                       ErrorCode *error, char *detail, size_t detail_capacity);
void formula_destroy(Formula *formula);
const size_t *formula_dependencies(const Formula *formula, size_t *count);
Value formula_evaluate(const Formula *formula, FormulaResolver resolve, void *context);

#endif
