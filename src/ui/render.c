#include "ui_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Decode one complete UTF-8 character at a time. Screen width, not byte count,
 * controls clipping, so a double-width glyph never crosses a cell boundary. */
void ui_text(int y, int x, int width, const char *s) {
    int used = 0;
    if (y < 0 || y >= LINES || x < 0 || x >= COLS || width <= 0) return;
    move(y, x);
    while (*s && used < width && x + used < COLS) {
        UiRune rune; size_t count = ui_decode(s, &rune);
        if (!count) { rune = '?'; count = 1; }
        int cells = ui_width(rune);
        if (cells < 0) { rune = ' '; cells = 1; }
        if (used + cells > width || x + used + cells > COLS) break;
        ui_put_rune(rune); used += cells; s += count;
    }
}
static void bar(UI *u, int y, int pair) {
    attrset(u->colors ? COLOR_PAIR(pair) : A_NORMAL);
    mvhline(y, 0, ' ', COLS);
}

/* Share geometry between display, editing and mouse hit testing. Leave one
 * column for the insertion cursor; tiny terminals still retain the draft. */
UiInputArea ui_formula_area(void) {
    UiInputArea area = {LINES > UI_FORMULA_ROW ? UI_FORMULA_ROW : 0,
                        COLS > UI_FORMULA_TEXT_COL + 1 ? UI_FORMULA_TEXT_COL : 0, 1};
    if (COLS - area.col > 1) area.width = COLS - area.col - 1;
    return area;
}

void ui_formula_bar(UI *u, const char *text, bool editing) {
    UiInputArea area = ui_formula_area();
    bar(u, area.row, P_GRID);
    if (area.col) {
        char address[32], label[48];
        address_format((CellAddress){u->row, u->col}, address, sizeof address);
        snprintf(label, sizeof label, " %-8s |", address);
        ui_text(area.row, 0, UI_FORMULA_LABEL_COL, label);
        attrset(u->colors ? COLOR_PAIR(editing ? P_ACTIVE : P_HEADER)
                          : (editing ? A_REVERSE | A_BOLD : A_BOLD));
        ui_text(area.row, UI_FORMULA_LABEL_COL, 5, " fx  ");
        attrset(u->colors ? COLOR_PAIR(P_GRID) : A_NORMAL);
    }
    ui_text(area.row, area.col, area.width, text);
}
/* Recompute the viewport after every resize; keep the selected address in
 * view while preserving as much of the previous scroll position as possible. */
static void viewport(UI *u) {
    u->visible_rows = u->rows - 8;
    u->visible_cols = (u->cols - 6) / 13;
    if (u->row < u->top)
        u->top = u->row;
    if (u->row >= u->top + (size_t)u->visible_rows)
        u->top = u->row - u->visible_rows + 1;
    if (u->col < u->left)
        u->left = u->col;
    if (u->col >= u->left + (size_t)u->visible_cols)
        u->left = u->col - u->visible_cols + 1;
}

static void chrome(UI *u) {
    char b[sizeof u->path + 32];
    bar(u, 0, P_GREEN);
    attron(A_BOLD);
    snprintf(b, sizeof b, "  T-Excel   |   %s%s", u->path[0] ? u->path : "Book1.csv",
             u->dirty ? " *" : "");
    ui_text(0, 0, COLS, b);
    attroff(A_BOLD);
    bar(u, 1, P_GREEN);
    ui_text(1, 1, COLS - 2, "^S Save   ^O Open   ^G Go to   F2 / ^E Edit   F9 Recalculate   ^Q Quit");
    ui_formula_bar(u, sheet_raw(*u->sheet, u->row, u->col), false);
}

static void grid(UI *u) {
    char b[1024];
    bar(u, 3, P_HEADER);
    for (int c = 0; c < u->visible_cols; c++) {
        size_t col = u->left + (size_t)c;
        if (col >= sheet_cols(*u->sheet))
            break;
        attrset(u->colors ? COLOR_PAIR(col == u->col ? P_ACTIVE : P_HEADER)
                          : (col == u->col ? A_REVERSE | A_BOLD : A_REVERSE));
        mvhline(3, 6 + c * 13, ' ', 13);
        address_column_name(col, b, sizeof b);
        ui_text(3, 6 + c * 13 + 5, 7, b);
    }
    for (int r = 0; r < u->visible_rows; r++) {
        size_t row = u->top + (size_t)r;
        if (row >= sheet_rows(*u->sheet))
            break;
        attrset(u->colors ? COLOR_PAIR(row == u->row ? P_ACTIVE : P_HEADER)
                          : (row == u->row ? A_REVERSE | A_BOLD : A_REVERSE));
        mvhline(4 + r, 0, ' ', 6);
        snprintf(b, sizeof b, "%5zu", row + 1);
        ui_text(4 + r, 0, 5, b);
        for (int c = 0; c < u->visible_cols; c++) {
            size_t col = u->left + (size_t)c;
            if (col >= sheet_cols(*u->sheet))
                break;
            bool active = row == u->row && col == u->col;
            attrset(u->colors ? COLOR_PAIR(active ? P_ACTIVE : P_GRID)
                              : (active ? A_REVERSE : A_NORMAL));
            if (active)
                attron(A_BOLD);
            mvhline(4 + r, 6 + c * 13, ' ', 12);
            Value value = sheet_value(*u->sheet, row, col);
            value_format(value, b, sizeof b);
            if (value.kind == VALUE_ERROR) {
                if (u->colors)
                    attrset(COLOR_PAIR(active ? P_ERROR_ACTIVE : P_ERROR) | A_BOLD);
                else
                    attron(A_BOLD);
            }
            /* Numeric output is ASCII; text continues through the Unicode-aware
             * clipper so display width never depends on its UTF-8 byte length. */
            int offset = value.kind == VALUE_NUMBER && strlen(b) < 11 ? 11 - (int)strlen(b) : 0;
            ui_text(4 + r, 7 + c * 13 + offset, 11 - offset, b);
            attrset(u->colors ? COLOR_PAIR(P_HEADER) : A_DIM);
            mvadd_wch(4 + r, 18 + c * 13, WACS_VLINE);
        }
    }
}

/* Status reflects the current cell and most recent recalculation. The count is
 * read from the engine rather than inferred from visible formula strings. */
static void status(UI *u) {
    char b[sizeof u->path + 32], a[32];
    address_format((CellAddress){u->row, u->col}, a, sizeof a);
    bar(u, LINES - 4, P_HEADER);
    ui_text(LINES - 4, 1, COLS - 2, " [ Sheet1 ]   CSV");
    RecalcStats s = sheet_stats(*u->sheet);
    snprintf(b, sizeof b, " %s  |  %s  |  dependencies %zu / dependents %zu  |  calculated %zu",
             u->dirty ? "Modified" : "Ready", a, sheet_dependency_count(*u->sheet, u->row, u->col),
             sheet_dependent_count(*u->sheet, u->row, u->col), s.formula_evaluations);
    bar(u, LINES - 3, P_STATUS);
    ui_text(LINES - 3, 0, COLS, b);
    bar(u, LINES - 2, P_GRID);
    ui_text(LINES - 2, 1, COLS - 2, u->message);
    bar(u, LINES - 1, P_HEADER);
    ui_text(LINES - 1, 1, COLS - 2,
            "F1 Help  |  Click fx / F2 / ^E edit  |  Type to replace  |  Del clear");
}

/* Do not calculate grid coordinates until the minimum layout fits. Prompts
 * remain available in small terminals, including save and confirmed quit. */
void ui_render(UI *u) {
    getmaxyx(stdscr, u->rows, u->cols);
    erase();
    if (u->rows < 12 || u->cols < 48) {
        ui_text(0, 0, COLS, "T-Excel: resize terminal to at least 48 x 12.");
        ui_text(2, 0, COLS, "Ctrl+Q exits; Ctrl+S saves.");
    } else {
        viewport(u);
        chrome(u);
        grid(u);
        status(u);
    }
    curs_set(0);
    refresh();
}
