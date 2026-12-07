#define _XOPEN_SOURCE 700
#include "text.h"
#include <locale.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

/* UTF-8 is the storage format, independent of the process locale on both OSes.
 * Reject overlong encodings, isolated continuations, UTF-16 surrogates and
 * truncated sequences before an editor can silently replace existing text. */
size_t ui_decode(const char *text, UiRune *rune) {
    if (!text || !rune) return 0;
    const unsigned char *bytes = (const unsigned char *)text;
    unsigned char first = bytes[0];
    if (first < 0x80) { *rune = first; return 1; }
    size_t length = first >= 0xc2 && first <= 0xdf ? 2 :
                    first >= 0xe0 && first <= 0xef ? 3 :
                    first >= 0xf0 && first <= 0xf4 ? 4 : 0;
    if (!length) return 0;
    UiRune value = first & (length == 2 ? 0x1fu : length == 3 ? 0x0fu : 0x07u);
    for (size_t i = 1; i < length; ++i) {
        if (!bytes[i] || (bytes[i] & 0xc0u) != 0x80u) return 0;
        value = (value << 6) | (bytes[i] & 0x3fu);
    }
    if ((length == 2 && value < 0x80) || (length == 3 && value < 0x800) ||
        (length == 4 && value < 0x10000) || value > 0x10ffff ||
        (value >= 0xd800 && value <= 0xdfff)) return 0;
    *rune = value;
    return length;
}

size_t ui_encode(UiRune rune, char output[4]) {
    if (!output || rune > 0x10ffff || (rune >= 0xd800 && rune <= 0xdfff)) return 0;
    if (rune < 0x80) { output[0] = (char)rune; return 1; }
    size_t length = rune < 0x800 ? 2 : rune < 0x10000 ? 3 : 4;
    for (size_t i = length - 1; i > 0; --i) {
        output[i] = (char)(0x80u | (rune & 0x3fu));
        rune >>= 6;
    }
    output[0] = (char)((length == 2 ? 0xc0u : length == 3 ? 0xe0u : 0xf0u) | rune);
    return length;
}

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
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
int ui_width(UiRune rune) {
    if (rune > 0x10ffff || (rune >= 0xd800 && rune <= 0xdfff)) return -1;
    return wcwidth((wchar_t)rune);
}
#endif

/* ncurses wide input needs a UTF-8 LC_CTYPE. Try the user's locale first and
 * then common UTF-8 locales; never change LC_NUMERIC used by formulas. */
bool ui_initialize_text(void) {
#ifdef _WIN32
    return true;
#else
    const char *const locales[] = {"", "C.UTF-8", "en_US.UTF-8", "UTF-8"};
    for (size_t i = 0; i < sizeof(locales) / sizeof(locales[0]); ++i) {
        if (!setlocale(LC_CTYPE, locales[i])) continue;
        mbstate_t state = {0};
        wchar_t wide = 0;
        if (mbrtowc(&wide, "\xe4\xb8\xad", 3, &state) == 3 && wide == 0x4e2d) return true;
    }
    return false;
#endif
}

int ui_printable(UiRune rune) { return rune >= 32 && ui_width(rune) >= 0; }
