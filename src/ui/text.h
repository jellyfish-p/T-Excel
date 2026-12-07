#ifndef TEXCEL_UI_TEXT_H
#define TEXCEL_UI_TEXT_H
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
typedef uint32_t UiRune;
/* Decode one scalar; zero signals invalid/truncated UTF-8. Encoding returns
 * zero for invalid scalars. Terminal width is independent of the byte length. */
size_t ui_decode(const char *text, UiRune *rune);
size_t ui_encode(UiRune rune, char output[4]);
int ui_width(UiRune rune);
int ui_printable(UiRune rune);
/* Prepare a UTF-8 character locale for ncurses, preserving numeric locale. */
bool ui_initialize_text(void);
#endif
