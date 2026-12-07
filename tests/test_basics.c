#include "texcel/address.h"
#include "texcel/value.h"

#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    CellAddress address = {9, 9};
    assert(address_parse("$a$1", &address));
    assert(address.row == 0 && address.col == 0);
    assert(address_parse("AA27", &address));
    assert(address.row == 26 && address.col == 26);
    assert(address_parse_prefix("B12+3", &address) == 3);
    assert(address.row == 11 && address.col == 1);
    const char *invalid[] = {"", "A0", "A", "1", "A1x", " A1", "A-1", "$$A1", "A$", "A1 ", "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA1", "A99999999999999999999999999999999999999999999999"};
    for (size_t i = 0; i < sizeof invalid / sizeof invalid[0]; ++i)
        assert(!address_parse(invalid[i], &address));
    assert(!address_parse(NULL, &address));
    assert(!address_parse("A1", NULL));
    char buffer[128];
    assert(address_format((CellAddress){26, 26}, buffer, sizeof buffer));
    assert(strcmp(buffer, "AA27") == 0);
    assert(address_column_name(25, buffer, sizeof buffer) && strcmp(buffer, "Z") == 0);
    assert(address_column_name(701, buffer, sizeof buffer) && strcmp(buffer, "ZZ") == 0);
    assert(address_column_name(702, buffer, sizeof buffer) && strcmp(buffer, "AAA") == 0);
    assert(!address_format((CellAddress){0, 0}, buffer, 2));
    assert(!address_format((CellAddress){SIZE_MAX, 0}, buffer, sizeof buffer));
    assert(!address_column_name(26, buffer, 2));
    assert(!address_column_name(0, NULL, 4));
    for (size_t col = 0; col < 10000; ++col) {
        assert(address_format((CellAddress){col, col}, buffer, sizeof buffer));
        assert(address_parse(buffer, &address));
        assert(address.row == col && address.col == col);
    }
    assert(value_empty().kind == VALUE_EMPTY);
    assert(value_number(INFINITY).error == ERROR_NUM);
    assert(value_number(NAN).kind == VALUE_ERROR);
    const char *borrowed = "hello";
    assert(value_text(borrowed).text == borrowed);
    value_format(value_number(1.23456789012345), buffer, sizeof buffer);
    assert(strcmp(buffer, "1.23456789012") == 0);
    value_format(value_error(ERROR_DIV_ZERO), buffer, sizeof buffer);
    assert(strcmp(buffer, "#DIV/0!") == 0);
    value_format(value_text("hello"), buffer, 4);
    assert(strcmp(buffer, "hel") == 0);
    value_format(value_empty(), buffer, sizeof buffer);
    assert(buffer[0] == '\0');
    value_format(value_text(NULL), buffer, sizeof buffer);
    assert(buffer[0] == '\0');
    value_format(value_number(1), NULL, 0);
    puts("basic tests passed");
    return 0;
}
