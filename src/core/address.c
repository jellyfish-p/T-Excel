#include "texcel/address.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Accumulate one-based coordinates with checked arithmetic before conversion. */
size_t address_parse_prefix(const char *text, CellAddress *out)
{
    if (!text || !out) return 0;
    const char *p = text;
    size_t col = 0, row = 0;
    if (*p == '$') ++p;
    const char *letters = p;
    for (;;) {
        unsigned char c = (unsigned char)*p;
        size_t digit;
        if (c >= 'A' && c <= 'Z') digit = (size_t)(c - 'A') + 1;
        else if (c >= 'a' && c <= 'z') digit = (size_t)(c - 'a') + 1;
        else break;
        if (col > (SIZE_MAX - digit) / 26) return 0;
        col = col * 26 + digit;
        ++p;
    }
    if (p == letters) return 0;
    if (*p == '$') ++p;
    const char *digits = p;
    while (*p >= '0' && *p <= '9') {
        size_t digit = (size_t)(*p - '0');
        if (row > (SIZE_MAX - digit) / 10) return 0;
        row = row * 10 + digit;
        ++p;
    }
    if (p == digits || row == 0) return 0;
    *out = (CellAddress){row - 1, col - 1};
    return (size_t)(p - text);
}

bool address_parse(const char *text, CellAddress *out)
{
    CellAddress parsed;
    size_t count = address_parse_prefix(text, &parsed);
    if (!count || !out || text[count] != '\0') return false;
    *out = parsed;
    return true;
}

/* Bijective base 26 avoids a col + 1 overflow even at SIZE_MAX. */
bool address_column_name(size_t col, char *buffer, size_t capacity)
{
    char reverse[sizeof(size_t) * 8 + 1];
    size_t length = 0;
    do {
        reverse[length++] = (char)('A' + col % 26);
        if (col < 26) break;
        col = col / 26 - 1;
    } while (true);
    if (!buffer || capacity <= length) return false;
    for (size_t i = 0; i < length; ++i) buffer[i] = reverse[length - i - 1];
    buffer[length] = '\0';
    return true;
}

bool address_format(CellAddress address, char *buffer, size_t capacity)
{
    char column[sizeof(size_t) * 8 + 1];
    char result[sizeof(size_t) * 16 + 3];
    if (address.row == SIZE_MAX || !buffer || !capacity) return false;
    if (!address_column_name(address.col, column, sizeof column)) return false;
    int length = snprintf(result, sizeof result, "%s%zu", column, address.row + 1);
    if (length < 0 || (size_t)length >= sizeof result || (size_t)length >= capacity)
        return false;
    memcpy(buffer, result, (size_t)length + 1);
    return true;
}
