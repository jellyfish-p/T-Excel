#ifndef UI_INTERNAL_H
#define UI_INTERNAL_H
#ifndef _XOPEN_SOURCE
#define _XOPEN_SOURCE 700
#endif
#ifndef _XOPEN_SOURCE_EXTENDED
#define _XOPEN_SOURCE_EXTENDED 1
#endif
#include "texcel/io.h"
#include "texcel/ui.h"
#include "terminal.h"
#include <stdbool.h>
#include <stddef.h>
#include <wchar.h>
typedef struct {
    Sheet **sheet;
    size_t row, col, top, left;
    int rows, cols, visible_rows, visible_cols;
    bool dirty, colors;
    char path[4097], message[512];
} UI;
enum { P_GRID = 1, P_GREEN, P_HEADER, P_ACTIVE, P_STATUS, P_ERROR, P_ERROR_ACTIVE };
void ui_text(int y, int x, int width, const char *s);
void ui_render(UI *u);
bool ui_edit(UI *u, const char *label, const char *initial, UiRune first, bool replace,
             char *output, size_t cap);
#endif
