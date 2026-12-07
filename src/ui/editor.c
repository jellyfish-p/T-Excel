#include "ui_internal.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <wctype.h>

typedef struct {
    UiRune text[TEXCEL_MAX_INPUT + 1];
    size_t length, cursor, start;
} EditBuffer;

/* The storage contract is measured in UTF-8 bytes, while editing positions are
 * wide characters. Reject conversion failure and truncation before commit. */
static bool encode(const UiRune *wide, char *output, size_t capacity) {
    size_t used = 0;
    for (; *wide; ++wide) {
        char bytes[4]; size_t count = ui_encode(*wide, bytes);
        if (!count || count >= capacity || used >= capacity - count) return false;
        memcpy(output + used, bytes, count); used += count;
    }
    if (used >= capacity) return false;
    output[used] = 0; return true;
}
static bool initialize(EditBuffer *edit, const char *initial, UiRune first, bool replace) {
    if (!replace) {
        while (*initial && edit->length < TEXCEL_MAX_INPUT) {
            UiRune rune; size_t count = ui_decode(initial, &rune);
            if (!count) return false;
            edit->text[edit->length++] = rune; initial += count;
        }
    } else if (ui_printable(first)) {
        edit->text[0] = first; edit->length = 1;
    }
    edit->text[edit->length] = 0; edit->cursor = edit->length;
    return true;
}
static int character_width(UiRune character) {
    int width = ui_width(character); return width < 0 ? 1 : width;
}

/* Shift the left edge by whole characters until the cursor fits. The display
 * helper separately clips the right edge, preserving double-width glyphs. */
static void draw_editor(UI *u, EditBuffer *edit, const char *label) {
    int y = LINES > 2 ? LINES - 2 : 0;
    int prefix = (int)strlen(label);
    if (prefix > COLS / 2)
        prefix = 0;
    int available = COLS - prefix - 1;
    if (available < 1)
        available = 1;
    if (edit->cursor < edit->start)
        edit->start = edit->cursor;
    int cells = 0;
    for (size_t i = edit->start; i < edit->cursor; i++)
        cells += character_width(edit->text[i]);
    while (cells >= available && edit->start < edit->cursor)
        cells -= character_width(edit->text[edit->start++]);
    attrset(u->colors ? COLOR_PAIR(P_GRID) : A_NORMAL);
    mvhline(y, 0, ' ', COLS);
    ui_text(y, 0, COLS, label);
    char visible[TEXCEL_MAX_INPUT + 1];
    if (encode(edit->text + edit->start, visible, sizeof visible))
        ui_text(y, prefix, available, visible);
    move(y, prefix + cells < COLS ? prefix + cells : COLS - 1);
    curs_set(1);
    refresh();
}

static void delete_at_cursor(EditBuffer *edit) {
    if (edit->cursor >= edit->length)
        return;
    memmove(edit->text + edit->cursor, edit->text + edit->cursor + 1,
            (edit->length - edit->cursor) * sizeof *edit->text);
    edit->length--;
}

static void backspace(EditBuffer *edit) {
    if (!edit->cursor)
        return;
    edit->cursor--;
    delete_at_cursor(edit);
}

/* Insert speculatively, then roll back if its encoded size exceeds the cell
 * limit. Cursor movement and deletion remain valid even at the byte limit. */
static void insert(EditBuffer *edit, UiRune key) {
    if (!ui_printable(key) || edit->length == TEXCEL_MAX_INPUT)
        return;
    memmove(edit->text + edit->cursor + 1, edit->text + edit->cursor,
            (edit->length - edit->cursor + 1) * sizeof *edit->text);
    edit->text[edit->cursor++] = key;
    edit->length++;
    char check[TEXCEL_MAX_INPUT + 1];
    if (!encode(edit->text, check, sizeof check)) {
        backspace(edit);
        beep();
    }
}

static void special_key(UI *u, EditBuffer *edit, UiRune key) {
    switch (key) {
    case KEY_RESIZE:
        ui_render(u);
        break;
    case KEY_LEFT:
        if (edit->cursor)
            edit->cursor--;
        break;
    case KEY_RIGHT:
        if (edit->cursor < edit->length)
            edit->cursor++;
        break;
    case KEY_HOME:
        edit->cursor = 0;
        break;
    case KEY_END:
        edit->cursor = edit->length;
        break;
    case KEY_DC:
        delete_at_cursor(edit);
        break;
    case KEY_BACKSPACE:
        backspace(edit);
        break;
    default:
        break;
    }
}

/* Every modal prompt shares cancellation and byte validation. In raw mode,
 * Ctrl+C is ordinary input and cancels immediately without a signal race. */
bool ui_edit(UI *u, const char *label, const char *initial, UiRune first, bool replace,
             char *output, size_t capacity) {
    EditBuffer edit = {0};
    if (!initialize(&edit, initial, first, replace)) {
        snprintf(u->message, sizeof u->message,
                 "Invalid UTF-8: existing bytes preserved. Type to replace this cell.");
        beep();
        return false;
    }
    for (;;) {
        draw_editor(u, &edit, label);
        UiRune key;
        int type = ui_get_key(&key);
        if (type == ERR)
            continue;
        if (type != KEY_CODE_YES && (key == 27 || key == 3)) {
            curs_set(0);
            return false;
        }
        bool commit = type == KEY_CODE_YES ? key == KEY_ENTER : key == '\n' || key == '\r';
        if (commit) {
            if (encode(edit.text, output, capacity)) {
                curs_set(0);
                return true;
            }
            beep();
        } else if (type == KEY_CODE_YES) {
            special_key(u, &edit, key);
        } else if (key == 127 || key == 8) {
            backspace(&edit);
        } else {
            insert(&edit, key);
        }
    }
}
