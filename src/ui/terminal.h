#ifndef TEXCEL_TERMINAL_H
#define TEXCEL_TERMINAL_H
#include "text.h"
#ifdef _WIN32
#include "terminal_win32.h"
#else
#include <curses.h>
static inline int ui_get_key(UiRune *key) {
    wint_t wide;
    int type = get_wch(&wide);
    if (type != ERR) *key = (UiRune)wide;
    return type;
}
static inline void ui_put_rune(UiRune rune) {
    wchar_t wide[2] = {(wchar_t)rune, 0};
    addwstr(wide);
}
#endif
#endif
