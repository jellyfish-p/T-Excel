#include "ui_internal.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <wctype.h>

typedef struct {
    UiRune text[TEXCEL_MAX_INPUT + 1];
    size_t length, cursor, start;
} EditBuffer;
typedef enum { EDIT_PROMPT, EDIT_FORMULA } EditTarget;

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

static UiInputArea input_area(EditTarget target, const char *label) {
    if (target == EDIT_FORMULA) return ui_formula_area();
    int prefix = (int)strlen(label);
    if (prefix > COLS / 2) prefix = 0;
    UiInputArea area = {LINES > 2 ? LINES - 2 : 0, prefix, COLS - prefix - 1};
    if (area.width < 1) area.width = 1;
    return area;
}

static void edit_hint(UI *u) {
    if (LINES < 6) return;
    char address[32], hint[128];
    address_format((CellAddress){u->row, u->col}, address, sizeof address);
    snprintf(hint, sizeof hint, "Editing %s  |  Enter commits  |  Esc / Ctrl+C cancels", address);
    attrset(u->colors ? COLOR_PAIR(P_GRID) : A_NORMAL);
    mvhline(LINES - 2, 0, ' ', COLS);
    ui_text(LINES - 2, 1, COLS - 2, hint);
    attrset(u->colors ? COLOR_PAIR(P_HEADER) : A_NORMAL);
    mvhline(LINES - 1, 0, ' ', COLS);
    ui_text(LINES - 1, 1, COLS - 2, "Left / Right move cursor  |  Home / End  |  Backspace / Delete");
}

/* Shift the left edge by whole characters until the cursor fits. The display
 * helper separately clips the right edge, preserving double-width glyphs.
 * Formula editing paints the same bar as selection display; the grid retains
 * committed values until Enter makes the draft a single sheet mutation. */
static void draw_editor(UI *u, EditBuffer *edit, EditTarget target, const char *label) {
    UiInputArea area = input_area(target, label);
    if (edit->cursor < edit->start)
        edit->start = edit->cursor;
    int cells = 0;
    for (size_t i = edit->start; i < edit->cursor; i++)
        cells += character_width(edit->text[i]);
    while (cells >= area.width && edit->start < edit->cursor)
        cells -= character_width(edit->text[edit->start++]);
    char visible[TEXCEL_MAX_INPUT + 1] = "";
    (void)encode(edit->text + edit->start, visible, sizeof visible);
    if (target == EDIT_FORMULA) {
        ui_formula_bar(u, visible, true);
        edit_hint(u);
    } else {
        attrset(u->colors ? COLOR_PAIR(P_GRID) : A_NORMAL);
        mvhline(area.row, 0, ' ', COLS);
        ui_text(area.row, 0, COLS, label);
        ui_text(area.row, area.col, area.width, visible);
    }
    move(area.row, area.col + cells < COLS ? area.col + cells : COLS - 1);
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

/* Map a click to a Unicode boundary in the visible draft, never into the
 * trailing display column of a wide character. Grid clicks cannot change the
 * cell being edited or commit a draft accidentally. */
static void mouse_cursor(EditBuffer *edit, EditTarget target, const char *label) {
    MEVENT event;
    UiInputArea area = input_area(target, label);
    if (getmouse(&event) != OK || !(event.bstate & BUTTON1_CLICKED) ||
        event.y != area.row || event.x < area.col || event.x >= COLS) return;
    int column = event.x - area.col, used = 0;
    size_t cursor = edit->start;
    while (cursor < edit->length) {
        int width = character_width(edit->text[cursor]);
        if (used + width > column) break;
        used += width;
        ++cursor;
    }
    edit->cursor = cursor;
}

static void special_key(UI *u, EditBuffer *edit, UiRune key,
                        EditTarget target, const char *label) {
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
    case KEY_MOUSE:
        mouse_cursor(edit, target, label);
        break;
    default:
        break;
    }
}

/* Every modal prompt shares cancellation and byte validation. In raw mode,
 * Ctrl+C is ordinary input and cancels immediately without a signal race. */
static bool run_editor(UI *u, EditTarget target, const char *label, const char *initial,
                       UiRune first, bool replace, char *output, size_t capacity) {
    EditBuffer edit = {0};
    if (!initialize(&edit, initial, first, replace)) {
        snprintf(u->message, sizeof u->message,
                 "Invalid UTF-8: existing bytes preserved. Type to replace this cell.");
        beep();
        return false;
    }
    for (;;) {
        draw_editor(u, &edit, target, label);
        UiRune key;
        int type = ui_get_key(&key);
        if (type == ERR)
            continue;
        if (type != KEY_CODE_YES && (key == 27 || key == 3)) {
            if (target == EDIT_FORMULA)
                snprintf(u->message, sizeof u->message, "Edit cancelled.");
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
            special_key(u, &edit, key, target, label);
        } else if (key == 127 || key == 8) {
            backspace(&edit);
        } else {
            insert(&edit, key);
        }
    }
}

bool ui_prompt(UI *u, const char *label, const char *initial, char *output, size_t capacity) {
    return run_editor(u, EDIT_PROMPT, label, initial, 0, false, output, capacity);
}

bool ui_edit_cell(UI *u, UiRune first, bool replace, char *output, size_t capacity) {
    return run_editor(u, EDIT_FORMULA, "", sheet_raw(*u->sheet, u->row, u->col),
                      first, replace, output, capacity);
}
