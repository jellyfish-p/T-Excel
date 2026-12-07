#include "texcel/value.h"

#include <math.h>
#include <stdio.h>

Value value_empty(void) { return (Value){.kind = VALUE_EMPTY}; }

/* Nonfinite arithmetic results are spreadsheet errors, never numeric cells. */
Value value_number(double number)
{
    if (!isfinite(number)) return value_error(ERROR_NUM);
    return (Value){.kind = VALUE_NUMBER, .number = number};
}

Value value_text(const char *text)
{
    return (Value){.kind = VALUE_TEXT, .text = text ? text : ""};
}

Value value_error(ErrorCode code)
{
    return (Value){.kind = VALUE_ERROR, .error = code};
}

const char *value_error_string(ErrorCode code)
{
    switch (code) {
    case ERROR_NONE: return "";
    case ERROR_PARSE: return "#PARSE!";
    case ERROR_REF: return "#REF!";
    case ERROR_DIV_ZERO: return "#DIV/0!";
    case ERROR_VALUE: return "#VALUE!";
    case ERROR_NAME: return "#NAME?";
    case ERROR_CYCLE: return "#CYCLE!";
    case ERROR_NUM: return "#NUM!";
    case ERROR_LIMIT: return "#LIMIT!";
    case ERROR_MEMORY: return "#MEMORY!";
    default: return "#VALUE!";
    }
}

/* snprintf supplies consistent truncation and always terminates writable output. */
void value_format(Value value, char *buffer, size_t capacity)
{
    if (!buffer || !capacity) return;
    switch (value.kind) {
    case VALUE_NUMBER:
        if (!isfinite(value.number)) snprintf(buffer, capacity, "%s", value_error_string(ERROR_NUM));
        else snprintf(buffer, capacity, "%.12g", value.number);
        break;
    case VALUE_TEXT: snprintf(buffer, capacity, "%s", value.text ? value.text : ""); break;
    case VALUE_ERROR: snprintf(buffer, capacity, "%s", value_error_string(value.error)); break;
    case VALUE_EMPTY: default: buffer[0] = '\0'; break;
    }
}
