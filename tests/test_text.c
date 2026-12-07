#include "text.h"
#include <assert.h>
#include <locale.h>
#include <stdio.h>
#include <string.h>

static void check_invalid_sequences(void)
{
    static const char *const invalid[] = {
        "\x80", "\xbf", "\xc0\xaf", "\xc1\xbf", "\xc2", "\xc2x",
        "\xe0\x80\x80", "\xe0\x9f\xbf", "\xed\xa0\x80", "\xed\xbf\xbf",
        "\xe4", "\xe4\xb8", "\xf0\x80\x80\x80", "\xf0\x8f\xbf\xbf",
        "\xf0\x9f\x99", "\xf4\x90\x80\x80", "\xf5\x80\x80\x80", "\xff"
    };
    for (size_t i = 0; i < sizeof invalid / sizeof *invalid; ++i) {
        UiRune rune = 123;
        assert(ui_decode(invalid[i], &rune) == 0);
        assert(rune == 123);
    }
}

int main(void)
{
    /* The Windows and UNIX editors must preserve identical bytes even when the
     * host starts in the C locale. Test the full Unicode scalar domain. */
    assert(setlocale(LC_CTYPE, "C"));
    for (UiRune rune = 0; rune <= 0x10ffff; ++rune) {
        char bytes[5] = {0};
        size_t count = ui_encode(rune, bytes);
        if (rune >= 0xd800 && rune <= 0xdfff) {
            assert(count == 0);
            continue;
        }
        assert(count >= 1 && count <= 4);
        UiRune decoded = 0xffffffffu;
        assert(ui_decode(bytes, &decoded) == count);
        assert(decoded == rune);
    }
    char bytes[4];
    assert(ui_encode(0x110000, bytes) == 0);
    assert(ui_encode(0xffffffffu, bytes) == 0);
    UiRune chinese = 0, emoji = 0;
    assert(ui_decode("\xe4\xb8\xad", &chinese) == 3 && chinese == 0x4e2d);
    assert(ui_decode("\xf0\x9f\x99\x82", &emoji) == 4 && emoji == 0x1f642);
    check_invalid_sequences();

    assert(setlocale(LC_NUMERIC, "C"));
    if (ui_initialize_text()) {
        assert(ui_width('A') == 1);
        assert(ui_width(0x4e2d) == 2);
        assert(ui_width(0x0301) == 0);
        assert(ui_width('\n') == -1);
        assert(ui_width(0xd800) == -1);
    }
    assert(strcmp(setlocale(LC_NUMERIC, NULL), "C") == 0);
    puts("UTF-8 scalar, malformed input and locale tests passed");
    return 0;
}
