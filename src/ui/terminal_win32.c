#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "terminal_win32.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

typedef struct {
    UiRune rune, marks[3];
    unsigned attributes;
    unsigned char width, mark_count;
} Cell;
static struct {
    HANDLE input, output;
    DWORD saved_input_mode, saved_output_mode;
    UINT saved_input_cp, saved_output_cp;
    CONSOLE_CURSOR_INFO saved_cursor;
    Cell *cells, *previous;
    size_t count;
    int row, col, timeout_ms, cursor, previous_cursor, previous_row, previous_col;
    unsigned attributes, background;
    int foreground[COLOR_PAIRS], backgrounds[COLOR_PAIRS];
    bool active, dirty, left_down;
    MEVENT mouse;
    UiRune repeat_key, high_surrogate;
    int repeat_type;
    unsigned repeats;
} terminal;
int ui_terminal_rows, ui_terminal_cols;

static bool write_wide(const wchar_t *text, size_t length) {
    while (length) {
        DWORD written = 0, amount = length > 16384 ? 16384 : (DWORD)length;
        if (!WriteConsoleW(terminal.output, text, amount, &written, NULL) || !written) return false;
        text += written; length -= written;
    }
    return true;
}
static bool update_size(void) {
    CONSOLE_SCREEN_BUFFER_INFO info;
    if (!GetConsoleScreenBufferInfo(terminal.output, &info)) return false;
    int rows = info.srWindow.Bottom - info.srWindow.Top + 1;
    int cols = info.srWindow.Right - info.srWindow.Left + 1;
    if (rows == LINES && cols == COLS) return false;
    if (rows < 1 || cols < 1 || (size_t)rows * (size_t)cols > 1000000) return false;
    size_t count = (size_t)rows * (size_t)cols;
    Cell *cells = calloc(count, sizeof *cells), *previous = calloc(count, sizeof *previous);
    if (!cells || !previous) { free(cells); free(previous); return false; }
    free(terminal.cells); free(terminal.previous);
    terminal.cells = cells; terminal.previous = previous; terminal.count = count;
    LINES = rows; COLS = cols; terminal.dirty = true;
    return true;
}
void ui_get_size(int *rows, int *cols) {
    update_size(); *rows = LINES; *cols = COLS;
}
void *initscr(void) {
    memset(&terminal, 0, sizeof terminal);
    LINES = COLS = 0;
    terminal.input = GetStdHandle(STD_INPUT_HANDLE);
    terminal.output = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!GetConsoleMode(terminal.input, &terminal.saved_input_mode) ||
        !GetConsoleMode(terminal.output, &terminal.saved_output_mode) ||
        !GetConsoleCursorInfo(terminal.output, &terminal.saved_cursor)) return NULL;
    terminal.saved_input_cp = GetConsoleCP(); terminal.saved_output_cp = GetConsoleOutputCP();
    DWORD input_mode = (terminal.saved_input_mode | ENABLE_WINDOW_INPUT | ENABLE_MOUSE_INPUT | ENABLE_EXTENDED_FLAGS)
                       & ~(ENABLE_ECHO_INPUT | ENABLE_LINE_INPUT | ENABLE_PROCESSED_INPUT |
                           ENABLE_QUICK_EDIT_MODE | ENABLE_VIRTUAL_TERMINAL_INPUT);
    DWORD output_mode = (terminal.saved_output_mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING | ENABLE_PROCESSED_OUTPUT)
                        & ~ENABLE_WRAP_AT_EOL_OUTPUT;
    if (!SetConsoleMode(terminal.input, input_mode)) return NULL;
    if (!SetConsoleMode(terminal.output, output_mode)) {
        SetConsoleMode(terminal.input, terminal.saved_input_mode); return NULL;
    }
    SetConsoleCP(CP_UTF8); SetConsoleOutputCP(CP_UTF8);
    terminal.active = true; terminal.timeout_ms = 100; terminal.previous_cursor = -1;
    terminal.foreground[0] = 7;
    const wchar_t *enter = L"\x1b[?1049h\x1b[?7l\x1b[?25l";
    if (!write_wide(enter, wcslen(enter)) || !update_size()) { endwin(); return NULL; }
    return stdscr;
}
void endwin(void) {
    if (terminal.active) {
        const wchar_t *leave = L"\x1b[0m\x1b[?7h\x1b[?1049l";
        write_wide(leave, wcslen(leave));
        SetConsoleCursorInfo(terminal.output, &terminal.saved_cursor);
        SetConsoleMode(terminal.input, terminal.saved_input_mode);
        SetConsoleMode(terminal.output, terminal.saved_output_mode);
        SetConsoleCP(terminal.saved_input_cp); SetConsoleOutputCP(terminal.saved_output_cp);
    }
    free(terminal.cells); free(terminal.previous);
    terminal.cells = terminal.previous = NULL; terminal.active = false;
    LINES = COLS = 0;
}
void timeout(int milliseconds) { terminal.timeout_ms = milliseconds; }
void curs_set(int visible) { terminal.cursor = visible != 0; }
void attrset(unsigned attributes) { terminal.attributes = attributes; }
void attron(unsigned attributes) { terminal.attributes |= attributes; }
void attroff(unsigned attributes) { terminal.attributes &= ~attributes; }
void bkgd(unsigned attributes) { terminal.background = attributes; }
void init_pair(int pair, int foreground, int background) {
    if (pair >= 0 && pair < COLOR_PAIRS) {
        terminal.foreground[pair] = foreground; terminal.backgrounds[pair] = background;
    }
}
int move(int y, int x) {
    if (y < 0 || y >= LINES || x < 0 || x >= COLS) return ERR;
    terminal.row = y; terminal.col = x; return OK;
}
void erase(void) {
    for (size_t i = 0; i < terminal.count; ++i) {
        terminal.cells[i] = (Cell){.rune = ' ', .attributes = terminal.background, .width = 1};
    }
    terminal.row = terminal.col = 0;
}
void ui_put_rune(UiRune rune) {
    int width = ui_width(rune);
    if (width < 0 || terminal.row < 0 || terminal.row >= LINES) return;
    if (!width) {
        int x = terminal.col - 1;
        if (x < 0 || x >= COLS) return;
        Cell *cell = terminal.cells + (size_t)terminal.row * COLS + x;
        if (!cell->width && x > 0) --cell;
        if (cell->mark_count < 3) cell->marks[cell->mark_count++] = rune;
        return;
    }
    if (terminal.col < 0 || terminal.col + width > COLS) return;
    Cell *cell = terminal.cells + (size_t)terminal.row * COLS + terminal.col;
    *cell = (Cell){.rune = rune, .attributes = terminal.attributes, .width = (unsigned char)width};
    if (width == 2) cell[1] = (Cell){.attributes = terminal.attributes};
    terminal.col += width;
}
void mvhline(int y, int x, unsigned character, int count) {
    if (move(y, x) != OK) return;
    for (int i = 0; i < count && terminal.col < COLS; ++i) ui_put_rune(character);
}
void mvadd_wch(int y, int x, UiRune character) { if (move(y, x) == OK) ui_put_rune(character); }
static size_t append_rune(wchar_t *buffer, size_t used, UiRune rune) {
    if (rune < 0x10000) buffer[used++] = (wchar_t)rune;
    else {
        rune -= 0x10000;
        buffer[used++] = (wchar_t)(0xd800u + (rune >> 10));
        buffer[used++] = (wchar_t)(0xdc00u + (rune & 1023));
    }
    return used;
}
void refresh(void) {
    bool changed = terminal.dirty || memcmp(terminal.cells, terminal.previous, terminal.count * sizeof(Cell));
    bool cursor_changed = terminal.cursor != terminal.previous_cursor ||
                          (terminal.cursor && (terminal.row != terminal.previous_row || terminal.col != terminal.previous_col));
    if (!changed && !cursor_changed) return;
    size_t capacity = terminal.count * 80 + (size_t)LINES * 32 + 256;
    wchar_t *frame = malloc(capacity * sizeof *frame);
    if (!frame) return;
    size_t used = 0;
    unsigned last = ~0u;
    if (changed) {
        for (int row = 0; row < LINES; ++row) {
            used += (size_t)swprintf(frame + used, capacity - used, L"\x1b[%d;1H", row + 1);
            for (int col = 0; col < COLS; ++col) {
                Cell *cell = terminal.cells + (size_t)row * COLS + col;
                if (!cell->width) continue;
                unsigned attr = cell->attributes;
                if (attr != last) {
                    unsigned pair = attr & 255u;
                    if (pair >= COLOR_PAIRS) pair = 0;
                    int fg = terminal.foreground[pair], bg = terminal.backgrounds[pair];
                    if (attr & A_REVERSE) { int swap = fg; fg = bg; bg = swap; }
                    used += (size_t)swprintf(frame + used, capacity - used, L"\x1b[0;%d;38;5;%d;48;5;%dm",
                                             attr & A_BOLD ? 1 : attr & A_DIM ? 2 : 22, fg, bg);
                    last = attr;
                }
                used = append_rune(frame, used, cell->rune);
                for (unsigned i = 0; i < cell->mark_count; ++i) used = append_rune(frame, used, cell->marks[i]);
            }
        }
    }
    int row = terminal.row < LINES ? terminal.row : LINES - 1;
    int col = terminal.col < COLS ? terminal.col : COLS - 1;
    used += (size_t)swprintf(frame + used, capacity - used, L"\x1b[%d;%dH\x1b[?25%c", row + 1, col + 1,
                             terminal.cursor ? L'h' : L'l');
    if (write_wide(frame, used)) {
        memcpy(terminal.previous, terminal.cells, terminal.count * sizeof(Cell));
        terminal.dirty = false; terminal.previous_cursor = terminal.cursor;
        terminal.previous_row = terminal.row; terminal.previous_col = terminal.col;
    }
    free(frame);
}
int getmouse(MEVENT *event) { *event = terminal.mouse; return OK; }
void beep(void) { Beep(800, 20); }
static int key_event(const KEY_EVENT_RECORD *event, UiRune *key) {
    WORD vk = event->wVirtualKeyCode;
    if (vk >= VK_F1 && vk <= VK_F24) { *key = KEY_F(vk - VK_F1 + 1); return KEY_CODE_YES; }
    switch (vk) {
    case VK_UP: *key = KEY_UP; return KEY_CODE_YES;
    case VK_DOWN: *key = KEY_DOWN; return KEY_CODE_YES;
    case VK_LEFT: *key = KEY_LEFT; return KEY_CODE_YES;
    case VK_RIGHT: *key = KEY_RIGHT; return KEY_CODE_YES;
    case VK_HOME: *key = KEY_HOME; return KEY_CODE_YES;
    case VK_END: *key = KEY_END; return KEY_CODE_YES;
    case VK_PRIOR: *key = KEY_PPAGE; return KEY_CODE_YES;
    case VK_NEXT: *key = KEY_NPAGE; return KEY_CODE_YES;
    case VK_DELETE: *key = KEY_DC; return KEY_CODE_YES;
    case VK_BACK: *key = KEY_BACKSPACE; return KEY_CODE_YES;
    case VK_TAB:
        if (event->dwControlKeyState & SHIFT_PRESSED) { *key = KEY_BTAB; return KEY_CODE_YES; }
        break;
    default: break;
    }
    UiRune value = event->uChar.UnicodeChar;
    if (!value) return ERR;
    if (value >= 0xd800 && value <= 0xdbff) { terminal.high_surrogate = value; return ERR; }
    if (value >= 0xdc00 && value <= 0xdfff) {
        if (!terminal.high_surrogate) return ERR;
        value = 0x10000u + ((terminal.high_surrogate - 0xd800u) << 10) + value - 0xdc00u;
    }
    terminal.high_surrogate = 0; *key = value;
    return OK;
}
int ui_get_key(UiRune *key) {
    if (update_size()) { *key = KEY_RESIZE; return KEY_CODE_YES; }
    if (terminal.repeats) { --terminal.repeats; *key = terminal.repeat_key; return terminal.repeat_type; }
    ULONGLONG until = GetTickCount64() + (terminal.timeout_ms < 0 ? 0xffffffffu : (unsigned)terminal.timeout_ms);
    for (;;) {
        ULONGLONG now = GetTickCount64();
        DWORD wait = now >= until ? 0 : (DWORD)(until - now);
        if (WaitForSingleObject(terminal.input, wait) != WAIT_OBJECT_0) return ERR;
        INPUT_RECORD record; DWORD count;
        if (!ReadConsoleInputW(terminal.input, &record, 1, &count) || !count) return ERR;
        if (record.EventType == WINDOW_BUFFER_SIZE_EVENT) {
            update_size(); terminal.dirty = true; *key = KEY_RESIZE; return KEY_CODE_YES;
        }
        if (record.EventType == MOUSE_EVENT) {
            MOUSE_EVENT_RECORD event = record.Event.MouseEvent;
            bool down = (event.dwButtonState & FROM_LEFT_1ST_BUTTON_PRESSED) != 0;
            bool click = down && !terminal.left_down && !event.dwEventFlags;
            terminal.left_down = down;
            if (click) {
                CONSOLE_SCREEN_BUFFER_INFO info;
                if (!GetConsoleScreenBufferInfo(terminal.output, &info)) continue;
                terminal.mouse = (MEVENT){event.dwMousePosition.X - info.srWindow.Left,
                                          event.dwMousePosition.Y - info.srWindow.Top, BUTTON1_CLICKED};
                *key = KEY_MOUSE; return KEY_CODE_YES;
            }
        }
        /* Alt+numpad text (also used by ConPTY for supplementary Unicode)
         * arrives on the final Alt key-up. Ordinary key-up events must still
         * be ignored or normal typing would be inserted twice. */
        if (record.EventType == KEY_EVENT &&
            (record.Event.KeyEvent.bKeyDown ||
             (record.Event.KeyEvent.wVirtualKeyCode == VK_MENU && record.Event.KeyEvent.uChar.UnicodeChar))) {
            int type = key_event(&record.Event.KeyEvent, key);
            if (type != ERR) {
                terminal.repeat_key = *key; terminal.repeat_type = type;
                terminal.repeats = record.Event.KeyEvent.wRepeatCount ? record.Event.KeyEvent.wRepeatCount - 1 : 0;
                return type;
            }
        }
        if (GetTickCount64() >= until) return ERR;
    }
}
