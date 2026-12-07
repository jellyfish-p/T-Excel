#include "texcel/formula.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

typedef struct { Value cells[16]; size_t reads[16]; } Context;
static Value resolve(void *opaque, size_t id)
{
    Context *context = opaque;
    assert(id < 16);
    ++context->reads[id];
    return context->cells[id];
}
static Value evaluate(const char *input, Context *context)
{
    ErrorCode error = ERROR_NONE;
    char detail[128];
    Formula *formula = formula_parse(input, 4, 4, &error, detail, sizeof detail);
    if (!formula) return value_error(error);
    Value result = formula_evaluate(formula, resolve, context);
    formula_destroy(formula);
    return result;
}
static void number(const char *input, double expected, Context *context)
{
    Value value = evaluate(input, context);
    assert(value.kind == VALUE_NUMBER);
    assert(fabs(value.number - expected) < 1e-9);
}
static void error(const char *input, ErrorCode expected, Context *context)
{
    Value value = evaluate(input, context);
    assert(value.kind == VALUE_ERROR && value.error == expected);
}
int main(void)
{
    Context context = {0};
    number("-2^2", -4, &context);
    number("2^3^2", 512, &context);
    number("(2+3)*4", 20, &context);
    number("50%*8", 4, &context);
    number("2>=1", 1, &context);
    number("2<>2", 0, &context);
    number("TRUE", 1, &context);
    number("FALSE", 0, &context);
    number("SUM(1,2,3)", 6, &context);
    number("AVERAGE(1,2,3)", 2, &context);
    number("MIN(3,-2,8)", -2, &context);
    number("MAX(3,-2,8)", 8, &context);
    number("COUNT(1,2,3)", 3, &context);
    number("ABS(-4)", 4, &context);
    number("ROUND(1.235,2)", 1.24, &context);
    number("ROUND(1.6)", 2, &context);
    number("AND(TRUE,1,2)", 1, &context);
    number("OR(FALSE,0,2)", 1, &context);
    number("NOT(TRUE)", 0, &context);
    context.cells[0] = value_number(4);
    context.cells[4] = value_text("ignored");
    context.cells[8] = value_empty();
    context.cells[12] = value_number(8);
    number("SUM(A1:A4)", 12, &context);
    number("AVERAGE(A1:A4)", 6, &context);
    number("MIN(A1:A4)", 4, &context);
    number("MAX(A1:A4)", 8, &context);
    number("COUNT(A1:A4)", 2, &context);
    context.cells[4] = value_error(ERROR_DIV_ZERO);
    number("COUNT(A1:A4)", 2, &context);
    error("SUM(A1:A4)", ERROR_DIV_ZERO, &context);
    context.cells[1] = value_error(ERROR_REF);
    memset(context.reads, 0, sizeof context.reads);
    number("IF(TRUE,A1,B1)", 4, &context);
    assert(context.reads[0] == 1 && context.reads[1] == 0);
    number("IF(FALSE,B1,7)", 7, &context);
    assert(context.reads[1] == 0);
    number("IF(TRUE,9)", 9, &context);
    /* Formula text borrows the AST; inspect while the formula is alive. */
    ErrorCode parse_error;
    Formula *formula = formula_parse("\"hello \"\"world\"\"\"", 4, 4, &parse_error, NULL, 0);
    assert(formula);
    Value text = formula_evaluate(formula, resolve, &context);
    assert(text.kind == VALUE_TEXT && strcmp(text.text, "hello \"world\"") == 0);
    formula_destroy(formula);
    formula = formula_parse("A1+A1+SUM(A1:A2)", 4, 4, &parse_error, NULL, 0);
    assert(formula);
    size_t count = 0;
    const size_t *deps = formula_dependencies(formula, &count);
    assert(count == 2 && deps);
    assert((deps[0] == 0 && deps[1] == 4) || (deps[0] == 4 && deps[1] == 0));
    formula_destroy(formula);
    error("Z1", ERROR_REF, &context);
    error("1/0", ERROR_DIV_ZERO, &context);
    error("UNKNOWN(1)", ERROR_NAME, &context);
    error("1+", ERROR_PARSE, &context);
    error("IF()", ERROR_VALUE, &context);
    error("ABS(1,2)", ERROR_VALUE, &context);
    error("ROUND(1,2,3)", ERROR_VALUE, &context);
    error("NOT()", ERROR_VALUE, &context);
    unsigned state = 0x143f7u;
    const char alphabet[] = "AB019.$+-*/^%<>=(),:\" abcXYZ_!";
    for (size_t trial = 0; trial < 1000; ++trial) {
        char input[49];
        state = state * 1664525u + 1013904223u;
        size_t length = state % 48;
        for (size_t i = 0; i < length; ++i) {
            state = state * 1664525u + 1013904223u;
            input[i] = alphabet[state % (sizeof alphabet - 1)];
        }
        input[length] = '\0';
        Formula *random_formula = formula_parse(input, 4, 4, &parse_error, NULL, 0);
        if (random_formula) {
            (void)formula_evaluate(random_formula, resolve, &context);
            formula_destroy(random_formula);
        }
    }
    puts("formula tests passed");
    return 0;
}
