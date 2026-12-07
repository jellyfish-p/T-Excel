#ifndef TEXCEL_VALUE_H
#define TEXCEL_VALUE_H

#include <stddef.h>

typedef enum { VALUE_EMPTY, VALUE_NUMBER, VALUE_TEXT, VALUE_ERROR } ValueKind;
typedef enum {
    ERROR_NONE, ERROR_PARSE, ERROR_REF, ERROR_DIV_ZERO, ERROR_VALUE,
    ERROR_NAME, ERROR_CYCLE, ERROR_NUM, ERROR_LIMIT, ERROR_MEMORY
} ErrorCode;

/* Text is borrowed from a cell or its AST; valid until the next sheet mutation. */
typedef struct {
    ValueKind kind;
    double number;
    const char *text;
    ErrorCode error;
} Value;

Value value_empty(void);
Value value_number(double number);
Value value_text(const char *text);
Value value_error(ErrorCode code);
const char *value_error_string(ErrorCode code);
void value_format(Value value, char *buffer, size_t capacity);

#endif
