#include "ui_internal.h"
#include <locale.h>
#include <stdio.h>
#include <string.h>
#include <wctype.h>

static bool confirm(UI *u, const char *message) {
    char answer[32];
    return ui_prompt(u, message, "", answer, sizeof answer) &&
           (answer[0] == 'y' || answer[0] == 'Y');
}

/* A failed write retains both the dirty marker and the old filename, so retrying
 * cannot silently discard a pending edit or redirect the next save. */
static void save(UI *u) {
    char path[4097];
    snprintf(path, sizeof path, "%s", u->path);
    if (!path[0] && !ui_prompt(u, "Save CSV path: ", "", path, sizeof path))
        return;
    if (!path[0] || !sheet_save_csv(*u->sheet, path, u->message, sizeof u->message))
        return;
    snprintf(u->path, sizeof u->path, "%s", path);
    u->dirty = false;
    snprintf(u->message, sizeof u->message, "Saved CSV.");
}

/* Loading constructs a separate sheet. Only a completely successful parse may
 * replace the caller-owned object and reset the viewport and dirty state. */
static void open_sheet(UI *u) {
    char path[4097];
    if (u->dirty && !confirm(u, "Discard unsaved changes and open? y/N: "))
        return;
    if (!ui_prompt(u, "Open CSV path: ", u->path, path, sizeof path) || !path[0])
        return;
    Sheet *next = sheet_load_csv(path, TEXCEL_DEFAULT_ROWS, TEXCEL_DEFAULT_COLS, u->message,
                                 sizeof u->message);
    if (!next)
        return;
    sheet_destroy(*u->sheet);
    *u->sheet = next;
    snprintf(u->path, sizeof u->path, "%s", path);
    u->dirty = false;
    u->row = u->col = u->top = u->left = 0;
    snprintf(u->message, sizeof u->message, "Opened CSV.");
}

static void go_to(UI *u) {
    char input[128];
    CellAddress dest;
    if (!ui_prompt(u, "Go to cell: ", "", input, sizeof input))
        return;
    if (address_parse(input, &dest) && dest.row < sheet_rows(*u->sheet) &&
        dest.col < sheet_cols(*u->sheet)) {
        u->row = dest.row;
        u->col = dest.col;
    } else {
        snprintf(u->message, sizeof u->message, "Address is outside this sheet.");
    }
}

/* The editor copies borrowed raw text before a mutation can invalidate it.
 * Key type, rather than its numeric value, distinguishes F2 from Unicode. */
static void edit_current(UI *u, UiRune key, bool replace) {
    char input[TEXCEL_MAX_INPUT + 1];
    if (!ui_edit_cell(u, key, replace, input, sizeof input))
        return;
    if (strcmp(input, sheet_raw(*u->sheet, u->row, u->col)) == 0)
        return;
    if (!sheet_set(*u->sheet, u->row, u->col, input)) {
        snprintf(u->message, sizeof u->message, "Cannot update cell (memory or input limit).");
        return;
    }
    u->dirty = true;
    const char *detail = sheet_error_detail(*u->sheet, u->row, u->col);
    snprintf(u->message, sizeof u->message, "%s", detail && *detail ? detail : "Cell updated.");
}

static void help(void) {
    const char *lines[] = {
        "T-Excel keyboard reference",
        "",
        "Arrows / Tab / Enter    Move between cells",
        "F2 / Ctrl+E / click fx  Edit in formula bar; Enter commits",
        "Esc / Ctrl+C           Cancel editing, keep original content",
        "Type                   Replace in formula bar; Del clears",
        "Ctrl+S                 Save cells and formulas as UTF-8 CSV",
        "Ctrl+O                 Open CSV; confirms unsaved changes",
        "Ctrl+G                 Go to an A1 address",
        "F9                     Recalculate all formulas",
        "Page Up / Page Down    Move one visible page",
        "Home / End             First / last column of current row",
        "Ctrl+Q / Ctrl+C        Quit; confirms unsaved changes",
        "",
        "Formulas start with =. A leading apostrophe forces text.",
        "CSV preserves formulas; it does not store formatting or Excel workbooks.",
        "",
        "Press any key to return. Ctrl+Z is ignored."};
    erase();
    for (size_t i = 0; i < sizeof lines / sizeof *lines && (int)i < LINES; i++)
        ui_text((int)i, 1, COLS - 2, lines[i]);
    refresh();
    UiRune key;
    while (ui_get_key(&key) == ERR) {
    }
}

static void palette(UI *u) {
    u->colors = has_colors();
    if (u->colors) {
        start_color();
        u->colors = COLORS >= 8 && COLOR_PAIRS > P_ERROR_ACTIVE;
    }
    if (!u->colors)
        return;
    init_pair(P_GRID, COLOR_BLACK, COLOR_WHITE);
    init_pair(P_GREEN, COLOR_WHITE, COLOR_GREEN);
    init_pair(P_HEADER, COLOR_BLACK, COLOR_WHITE);
    init_pair(P_ACTIVE, COLOR_WHITE, COLOR_GREEN);
    init_pair(P_STATUS, COLOR_WHITE, COLOR_GREEN);
    init_pair(P_ERROR, COLOR_RED, COLOR_WHITE);
    init_pair(P_ERROR_ACTIVE, COLOR_RED, COLOR_GREEN);
    if (COLORS >= 256) {
        init_pair(P_GREEN, 15, 22);
        init_pair(P_GRID, 232, 255);
        init_pair(P_HEADER, 238, 252);
        init_pair(P_ACTIVE, 15, 28);
        init_pair(P_STATUS, 15, 22);
        init_pair(P_ERROR, 160, 255);
        init_pair(P_ERROR_ACTIVE, 196, 28);
    }
    bkgd(COLOR_PAIR(P_GRID));
}

/* Raw input delivers Ctrl+C consistently to every modal loop rather than
 * asynchronously interrupting curses. Ctrl+Z is consequently an ignored key. */
static bool setup(UI *u) {
    if (!initscr())
        return false;
    raw();
    noecho();
    keypad(stdscr, TRUE);
#ifdef NCURSES_VERSION
    /* Esc also prefixes function-key sequences. Keep that decoding window
     * short so a lone Esc returns from the formula bar without a long pause. */
    set_escdelay(50);
#endif
    timeout(100);
    curs_set(0);
    palette(u);
    mousemask(BUTTON1_CLICKED, NULL);
    return true;
}

static void mouse_select(UI *u) {
    MEVENT event;
    if (getmouse(&event) != OK || !(event.bstate & BUTTON1_CLICKED) ||
        LINES < 12 || COLS < 48)
        return;
    if (event.y == UI_FORMULA_ROW && event.x >= UI_FORMULA_LABEL_COL && event.x < COLS) {
        edit_current(u, 0, false);
        return;
    }
    if (event.y < 4 || event.y >= LINES - 4 || event.x < 6 || event.x >= COLS)
        return;
    size_t row = u->top + (size_t)(event.y - 4);
    size_t col = u->left + (size_t)((event.x - 6) / 13);
    if (row < sheet_rows(*u->sheet) && col < sheet_cols(*u->sheet)) {
        u->row = row;
        u->col = col;
    }
}

/* Bound all movement here, independently of viewport size. Rendering follows
 * the resulting address and never changes the logical selection itself. */
static bool navigate(UI *u, UiRune key) {
    size_t rows = sheet_rows(*u->sheet);
    size_t cols = sheet_cols(*u->sheet);
    size_t page = u->visible_rows > 0 ? (size_t)u->visible_rows : 1;
    switch (key) {
    case KEY_UP:
        if (u->row)
            u->row--;
        break;
    case KEY_DOWN:
    case KEY_ENTER:
        if (u->row + 1 < rows)
            u->row++;
        break;
    case KEY_LEFT:
    case KEY_BTAB:
        if (u->col)
            u->col--;
        break;
    case KEY_RIGHT:
        if (u->col + 1 < cols)
            u->col++;
        break;
    case KEY_HOME:
        u->col = 0;
        break;
    case KEY_END:
        u->col = cols - 1;
        break;
    case KEY_PPAGE:
        u->row = u->row > page ? u->row - page : 0;
        break;
    case KEY_NPAGE:
        u->row += page;
        if (u->row >= rows)
            u->row = rows - 1;
        break;
    case KEY_MOUSE:
        mouse_select(u);
        break;
    case KEY_RESIZE:
        break;
    default:
        return false;
    }
    return true;
}

static void special_key(UI *u, UiRune key) {
    if (navigate(u, key))
        return;
    switch (key) {
    case KEY_F(1):
        help();
        break;
    case KEY_F(2):
        edit_current(u, key, false);
        break;
    case KEY_F(9):
        sheet_recalculate(*u->sheet);
        snprintf(u->message, sizeof u->message, "Recalculated all formulas.");
        break;
    case KEY_DC:
        if (sheet_raw(*u->sheet, u->row, u->col)[0] && sheet_set(*u->sheet, u->row, u->col, ""))
            u->dirty = true;
        break;
    default:
        break;
    }
}

/* Returns false only after an accepted quit. Modal commands own their own
 * cancellation, so Esc or Ctrl+C during an edit never commits partial input. */
static bool dispatch(UI *u, int type, UiRune key) {
    if (type == KEY_CODE_YES) {
        special_key(u, key);
        return true;
    }
    switch (key) {
    case 17:
    case 3:
        return u->dirty && !confirm(u, "Discard unsaved changes and quit? y/N: ");
    case 19:
        save(u);
        break;
    case 15:
        open_sheet(u);
        break;
    case 7:
        go_to(u);
        break;
    case 5:
        edit_current(u, 0, false);
        break;
    case '\t':
        if (u->col + 1 < sheet_cols(*u->sheet)) {
            u->col++;
        } else {
            u->col = 0;
            navigate(u, KEY_DOWN);
        }
        break;
    case '\n':
    case '\r':
        navigate(u, KEY_DOWN);
        break;
    default:
        if (ui_printable(key))
            edit_current(u, key, true);
        break;
    }
    return true;
}

/* Own terminal lifetime only: the caller retains the final sheet. LC_CTYPE
 * enables Unicode without changing the formula parser's decimal convention. */
int ui_run(Sheet **sheet, const char *initial_path) {
    if (!sheet || !*sheet)
        return 1;
    if (!ui_initialize_text()) {
        fputs("A UTF-8 locale is required for the terminal UI. Set LC_CTYPE to a UTF-8 locale.\n", stderr);
        return 1;
    }
    UI u = {0};
    u.sheet = sheet;
    if (initial_path) {
        if (strlen(initial_path) >= sizeof u.path) {
            fputs("The file path exceeds the terminal editor's 4096-byte limit.\n", stderr);
            return 1;
        }
        snprintf(u.path, sizeof u.path, "%s", initial_path);
    } else {
        size_t rows, cols;
        sheet_used_extent(*sheet, &rows, &cols);
        u.dirty = rows > 0 && cols > 0;
    }
    if (!setup(&u))
        return 1;
    snprintf(u.message, sizeof u.message, "Ready. Click fx or press F2 / Ctrl+E to edit. F1 opens help.");
    bool running = true;
    while (running) {
        ui_render(&u);
        UiRune key;
        int type = ui_get_key(&key);
        if (type != ERR)
            running = dispatch(&u, type, key);
    }
    endwin();
    return 0;
}
