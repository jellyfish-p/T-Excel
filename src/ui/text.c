#define _XOPEN_SOURCE 700
#include "text.h"
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
size_t ui_decode(const char *text, UiRune *rune) {
    unsigned char first = (unsigned char)*text;
    if (!first) { *rune = 0; return 1; }
    int length = first < 0x80 ? 1 : first >= 0xc2 && first < 0xe0 ? 2 :
                 first >= 0xe0 && first < 0xf0 ? 3 : first >= 0xf0 && first <= 0xf4 ? 4 : 0;
    if (!length) return 0;
    for (int i = 1; i < length; ++i) if (!text[i]) return 0;
    wchar_t wide[2];
    int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, length, wide, 2);
    if (!count) return 0;
    *rune = count == 1 ? (UiRune)wide[0] :
            0x10000u + (((UiRune)wide[0] - 0xd800u) << 10) + ((UiRune)wide[1] - 0xdc00u);
    return (size_t)length;
}
size_t ui_encode(UiRune rune, char output[4]) {
    if (rune > 0x10ffffu || (rune >= 0xd800 && rune <= 0xdfff)) return 0;
    wchar_t wide[2]; int count = 1;
    if (rune < 0x10000) wide[0] = (wchar_t)rune;
    else { rune -= 0x10000; wide[0] = (wchar_t)(0xd800u + (rune >> 10));
           wide[1] = (wchar_t)(0xdc00u + (rune & 1023)); count = 2; }
    return (size_t)WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, count, output, 4, NULL, NULL);
}
int ui_width(UiRune rune) {
    if (!rune) return 0;
    if (rune > 0x10ffff || rune < 32 || (rune >= 0x7f && rune < 0xa0) ||
        (rune >= 0xd800 && rune <= 0xdfff)) return -1;
    if (rune == 0x200d || (rune >= 0xfe00 && rune <= 0xfe0f) ||
        (rune >= 0xe0100 && rune <= 0xe01ef)) return 0;
    if (rune >= 0x10000) {
        return (rune >= 0x20000 && rune <= 0x3fffd) ||
               (rune >= 0x1f300 && rune <= 0x1faff) ? 2 : 1;
    }
    wchar_t wide = (wchar_t)rune;
    WORD type = 0;
    if (GetStringTypeW(CT_CTYPE3, &wide, 1, &type)) {
        if (type & (C3_NONSPACING | C3_VOWELMARK)) return 0;
        if (type & C3_HALFWIDTH) return 1;
        if (type & (C3_FULLWIDTH | C3_IDEOGRAPH)) return 2;
    }
    /* Hangul/CJK ranges not consistently marked FULLWIDTH by older NLS tables. */
    if ((rune >= 0x1100 && rune <= 0x115f) || rune == 0x2329 || rune == 0x232a ||
        (rune >= 0x2e80 && rune <= 0xa4cf && rune != 0x303f) ||
        (rune >= 0xac00 && rune <= 0xd7a3) || (rune >= 0xf900 && rune <= 0xfaff) ||
        (rune >= 0xfe10 && rune <= 0xfe19) || (rune >= 0xfe30 && rune <= 0xfe6f) ||
        (rune >= 0xff01 && rune <= 0xff60) || (rune >= 0xffe0 && rune <= 0xffe6)) return 2;
    return 1;
}
#else
size_t ui_decode(const char *text, UiRune *rune) {
    mbstate_t state = {0}; wchar_t wide;
    size_t available = 0;
    while (available < (size_t)MB_CUR_MAX && text[available]) ++available;
    size_t count = mbrtowc(&wide, text, available ? available : 1, &state);
    if (count == (size_t)-1 || count == (size_t)-2) return 0;
    *rune = (UiRune)wide;
    return count ? count : 1;
}
size_t ui_encode(UiRune rune, char output[4]) {
    if (rune > 0x10ffff || (rune >= 0xd800 && rune <= 0xdfff)) return 0;
    mbstate_t state = {0}; char encoded[MB_LEN_MAX];
    size_t count = wcrtomb(encoded, (wchar_t)rune, &state);
    if (count == (size_t)-1 || count > 4) return 0;
    memcpy(output, encoded, count);
    return count;
}
int ui_width(UiRune rune) { return rune <= 0x10ffff ? wcwidth((wchar_t)rune) : -1; }
#endif
int ui_printable(UiRune rune) { return rune >= 32 && ui_width(rune) >= 0; }
