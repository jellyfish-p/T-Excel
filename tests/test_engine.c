#include "texcel/sheet.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void number(Sheet *sheet, size_t row, size_t col, double expected)
{
    Value value = sheet_value(sheet, row, col);
    assert(value.kind == VALUE_NUMBER && fabs(value.number - expected) < 1e-9);
}
static void error(Sheet *sheet, size_t row, size_t col, ErrorCode expected)
{
    Value value = sheet_value(sheet, row, col);
    assert(value.kind == VALUE_ERROR && value.error == expected);
}
/* A stable generator makes dependency rewrites reproducible. */
static unsigned random_state = 0x71a25u;
static unsigned next_random(void)
{
    random_state = random_state * 1664525u + 1013904223u;
    return random_state;
}
static void set_dag_cell(Sheet *sheet, size_t id)
{
    char input[128], left[32], right[32];
    if (id < 5 || next_random() % 4 == 0) {
        snprintf(input, sizeof input, "%u", next_random() % 100);
    } else {
        size_t a = next_random() % id, b = next_random() % id;
        assert(address_format((CellAddress){a / 5, a % 5}, left, sizeof left));
        assert(address_format((CellAddress){b / 5, b % 5}, right, sizeof right));
        snprintf(input, sizeof input, "=(%s+%s)/2+1", left, right);
    }
    assert(sheet_set(sheet, id / 5, id % 5, input));
}
static void dependency_regressions(void)
{
    Sheet *sheet = sheet_create(4, 5);
    assert(sheet);
    sheet_begin_batch(sheet);
    assert(sheet_set(sheet, 0, 0, "=B1+C1"));
    assert(sheet_set(sheet, 0, 1, "=A1"));
    assert(sheet_set(sheet, 0, 2, "=IF(0,B1,7)"));
    assert(sheet_set(sheet, 0, 3, "=IF(0,A1,42)"));
    assert(sheet_set(sheet, 0, 4, "=COUNT(A1)"));
    sheet_end_batch(sheet);
    for (size_t col = 0; col < 3; ++col) error(sheet, 0, col, ERROR_CYCLE);
    number(sheet, 0, 3, 42);
    number(sheet, 0, 4, 0);
    assert(sheet_set(sheet, 0, 0, "3"));
    number(sheet, 0, 1, 3);
    number(sheet, 0, 2, 7);
    number(sheet, 0, 4, 1);
    assert(sheet_set(sheet, 1, 0, "'a sufficiently long original borrowed text value"));
    assert(sheet_set(sheet, 1, 1, "=A2"));
    assert(sheet_set(sheet, 1, 2, "=B2"));
    for (size_t i = 0; i < 100; ++i) {
        char text[128];
        snprintf(text, sizeof text, "'replacement %zu with enough text to avoid tiny allocations", i);
        assert(sheet_set(sheet, 1, 0, text));
        Value value = sheet_value(sheet, 1, 2);
        assert(value.kind == VALUE_TEXT && strcmp(value.text, text + 1) == 0);
    }
    sheet_destroy(sheet);
    sheet = sheet_create(3000, 1);
    assert(sheet);
    sheet_begin_batch(sheet);
    for (size_t row = 0; row < 2999; ++row) {
        char formula[64];
        snprintf(formula, sizeof formula, "=A%zu+1", row + 2);
        assert(sheet_set(sheet, row, 0, formula));
    }
    assert(sheet_set(sheet, 2999, 0, "1"));
    sheet_end_batch(sheet);
    number(sheet, 0, 0, 3000);
    assert(sheet_set(sheet, 2999, 0, "2"));
    number(sheet, 0, 0, 3001);
    sheet_destroy(sheet);
}
static void incremental_matches_full(void)
{
    Sheet *sheet = sheet_create(40, 5);
    assert(sheet);
    sheet_begin_batch(sheet);
    for (size_t id = 0; id < 200; ++id) set_dag_cell(sheet, id);
    sheet_end_batch(sheet);
    for (size_t step = 0; step < 200; ++step) {
        set_dag_cell(sheet, next_random() % 200);
        Value before[200];
        for (size_t id = 0; id < 200; ++id) before[id] = sheet_value(sheet, id / 5, id % 5);
        sheet_recalculate(sheet);
        for (size_t id = 0; id < 200; ++id) {
            Value after = sheet_value(sheet, id / 5, id % 5);
            assert(after.kind == before[id].kind);
            assert(after.kind == VALUE_NUMBER && after.number == before[id].number);
        }
    }
    sheet_destroy(sheet);
}
int main(void)
{
    Sheet *sheet = sheet_create(10, 8);
    assert(sheet && sheet_rows(sheet) == 10 && sheet_cols(sheet) == 8);
    assert(sheet_value(sheet, 0, 0).kind == VALUE_EMPTY);
    assert(sheet_set(sheet, 0, 0, "12.5"));
    number(sheet, 0, 0, 12.5);
    assert(sheet_set(sheet, 0, 1, "hello"));
    assert(strcmp(sheet_value(sheet, 0, 1).text, "hello") == 0);
    assert(sheet_set(sheet, 0, 2, "'123"));
    assert(sheet_value(sheet, 0, 2).kind == VALUE_TEXT);
    assert(strcmp(sheet_value(sheet, 0, 2).text, "123") == 0);
    assert(sheet_set(sheet, 0, 3, "=A1*2"));
    number(sheet, 0, 3, 25);
    assert(sheet_dependency_count(sheet, 0, 3) == 1);
    assert(sheet_dependent_count(sheet, 0, 0) == 1);
    assert(sheet_set(sheet, 0, 3, "=1"));
    assert(sheet_dependent_count(sheet, 0, 0) == 0);
    assert(sheet_set(sheet, 0, 0, "13"));
    assert(sheet_stats(sheet).formula_evaluations == 0);
    assert(sheet_set(sheet, 0, 0, "13"));
    assert(sheet_stats(sheet).formula_evaluations == 0);
    assert(sheet_stats(sheet).changed_cells == 0);
    char *long_input = malloc(TEXCEL_MAX_INPUT + 2);
    assert(long_input);
    memset(long_input, 'x', TEXCEL_MAX_INPUT + 1);
    long_input[TEXCEL_MAX_INPUT + 1] = '\0';
    assert(!sheet_set(sheet, 0, 0, long_input));
    free(long_input);
    assert(!sheet_set(sheet, 10, 0, "7"));
    number(sheet, 0, 0, 13);
    assert(strcmp(sheet_raw(sheet, 0, 0), "13") == 0);
    sheet_begin_batch(sheet);
    sheet_begin_batch(sheet);
    assert(sheet_set(sheet, 1, 0, "1"));
    assert(sheet_set(sheet, 1, 1, "=A2+1"));
    assert(sheet_set(sheet, 1, 2, "=A2+2"));
    assert(sheet_set(sheet, 1, 3, "=B2+C2"));
    assert(sheet_set(sheet, 1, 4, "=9"));
    sheet_end_batch(sheet);
    sheet_end_batch(sheet);
    number(sheet, 1, 3, 5);
    assert(sheet_set(sheet, 1, 0, "2"));
    number(sheet, 1, 3, 7);
    assert(sheet_stats(sheet).formula_evaluations == 3);
    assert(sheet_set(sheet, 2, 0, "=B3"));
    assert(sheet_set(sheet, 2, 1, "=A3"));
    assert(sheet_set(sheet, 2, 2, "=A3+1"));
    error(sheet, 2, 0, ERROR_CYCLE);
    error(sheet, 2, 1, ERROR_CYCLE);
    error(sheet, 2, 2, ERROR_CYCLE);
    assert(sheet_set(sheet, 2, 1, "5"));
    number(sheet, 2, 0, 5);
    number(sheet, 2, 2, 6);
    assert(sheet_set(sheet, 3, 0, "=Z999"));
    error(sheet, 3, 0, ERROR_REF);
    assert(sheet_set(sheet, 3, 1, "=1/0"));
    error(sheet, 3, 1, ERROR_DIV_ZERO);
    assert(sheet_set(sheet, 3, 2, "=UNKNOWN(1)"));
    error(sheet, 3, 2, ERROR_NAME);
    assert(sheet_set(sheet, 3, 3, "=1+"));
    error(sheet, 3, 3, ERROR_PARSE);
    assert(sheet_set(sheet, 3, 3, "==1"));
    error(sheet, 3, 3, ERROR_PARSE);
    sheet_recalculate(sheet);
    assert(sheet_stats(sheet).formula_evaluations >= 1);
    sheet_destroy(sheet);
    sheet = sheet_create(3000, 1);
    assert(sheet);
    sheet_begin_batch(sheet);
    assert(sheet_set(sheet, 0, 0, "1"));
    for (size_t row = 1; row < 3000; ++row) {
        char formula[64];
        snprintf(formula, sizeof formula, "=A%zu+1", row);
        assert(sheet_set(sheet, row, 0, formula));
    }
    sheet_end_batch(sheet);
    number(sheet, 2999, 0, 3000);
    assert(sheet_set(sheet, 0, 0, "2"));
    number(sheet, 2999, 0, 3001);
    assert(sheet_stats(sheet).formula_evaluations == 2999);
    sheet_destroy(sheet);
    dependency_regressions();
    incremental_matches_full();
    puts("engine tests passed");
    return 0;
}
