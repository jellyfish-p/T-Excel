#ifndef TEXCEL_TERMINAL_WIN32_H
#define TEXCEL_TERMINAL_WIN32_H
#include "text.h"
#include <stddef.h>

/* Private drawing/input vocabulary used by the existing UI. The Windows
 * implementation uses only the OS console APIs, not a curses library. */
#define OK 0
#define ERR (-1)
#define KEY_CODE_YES 1
#define TRUE 1
#define A_NORMAL 0u
#define A_BOLD (1u << 8)
#define A_REVERSE (1u << 9)
#define A_DIM (1u << 10)
#define COLOR_PAIR(pair) ((unsigned)(pair))
#define COLOR_BLACK 0
#define COLOR_RED 1
#define COLOR_GREEN 2
#define COLOR_WHITE 7
#define COLORS 256
#define COLOR_PAIRS 32
#define BUTTON1_CLICKED 1u
#define WACS_VLINE 0x2502u
#define stdscr ((void *)1)
enum {
    KEY_UP = 0x110000, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_ENTER, KEY_BTAB,
    KEY_HOME, KEY_END, KEY_PPAGE, KEY_NPAGE, KEY_MOUSE, KEY_RESIZE, KEY_DC, KEY_BACKSPACE,
    KEY_FUNCTION_BASE
};
#define KEY_F(n) (KEY_FUNCTION_BASE + (n))
typedef struct { int x, y; unsigned bstate; } MEVENT;
extern int ui_terminal_rows, ui_terminal_cols;
#define LINES ui_terminal_rows
#define COLS ui_terminal_cols
#define getmaxyx(window, rows, cols) ((void)(window), ui_get_size(&(rows), &(cols)))
void *initscr(void);
void endwin(void);
void ui_get_size(int *rows, int *cols);
int ui_get_key(UiRune *key);
void ui_put_rune(UiRune rune);
void erase(void);
void refresh(void);
void timeout(int milliseconds);
void curs_set(int visible);
int move(int y, int x);
void attrset(unsigned attributes);
void attron(unsigned attributes);
void attroff(unsigned attributes);
void bkgd(unsigned attributes);
void init_pair(int pair, int foreground, int background);
void mvhline(int y, int x, unsigned character, int count);
void mvadd_wch(int y, int x, UiRune character);
int getmouse(MEVENT *event);
void beep(void);
static inline int has_colors(void) { return 1; }
static inline void start_color(void) { }
static inline void raw(void) { }
static inline void noecho(void) { }
static inline void keypad(void *window, int enabled) { (void)window; (void)enabled; }
static inline void mousemask(unsigned mask, void *previous) { (void)mask; (void)previous; }
#endif
