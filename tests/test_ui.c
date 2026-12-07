#define _XOPEN_SOURCE 700
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#endif
#include "texcel/io.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <util.h>
#else
#include <pty.h>
#endif

/* Exercise the real terminal process; every wait shares a hard deadline. */
typedef struct {
    int fd;
    pid_t pid;
    double deadline;
    char output[32768];
    size_t used;
} Terminal;
static double now(void)
{
    struct timespec time;
    if (clock_gettime(CLOCK_MONOTONIC, &time) != 0) return 1e30;
    return (double)time.tv_sec + (double)time.tv_nsec / 1e9;
}
static bool drain(Terminal *terminal, double seconds)
{
    double end = now() + seconds;
    if (end > terminal->deadline) end = terminal->deadline;
    while (now() < end) {
        double remaining = end - now();
        if (remaining <= 0) break;
        struct timeval timeout = {(long)remaining, (long)((remaining - (long)remaining) * 1e6)};
        fd_set readers;
        FD_ZERO(&readers);
        FD_SET(terminal->fd, &readers);
        int ready = select(terminal->fd + 1, &readers, NULL, NULL, &timeout);
        if (ready < 0) { if (errno == EINTR) continue; return false; }
        if (!ready) break;
        char buffer[4096];
        ssize_t count = read(terminal->fd, buffer, sizeof buffer);
        if (count < 0 && (errno == EAGAIN || errno == EINTR)) continue;
        if (count <= 0) return false;
        size_t length = (size_t)count;
        if (terminal->used + length >= sizeof terminal->output) {
            size_t keep = sizeof terminal->output / 2;
            memmove(terminal->output, terminal->output + terminal->used - keep, keep);
            terminal->used = keep;
        }
        memcpy(terminal->output + terminal->used, buffer, length);
        terminal->used += length;
        terminal->output[terminal->used] = '\0';
    }
    return now() < terminal->deadline;
}
static bool keys(Terminal *terminal, const char *text)
{
    size_t left = strlen(text);
    while (left && now() < terminal->deadline) {
        ssize_t count = write(terminal->fd, text, left);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return false;
        text += count;
        left -= (size_t)count;
    }
    return !left && drain(terminal, 0.12);
}
static bool wait_text(Terminal *terminal, const char *text)
{
    double end = now() + 2;
    if (end > terminal->deadline) end = terminal->deadline;
    while (!strstr(terminal->output, text) && now() < end)
        if (!drain(terminal, 0.05)) return false;
    return strstr(terminal->output, text) != NULL;
}
static bool begin_edit(Terminal *terminal, const char *key)
{
    terminal->used = 0;
    terminal->output[0] = '\0';
    return keys(terminal, key) && wait_text(terminal, "Enter commits");
}
/* A lone Esc must finish before any subsequent key can resolve its ambiguity.
 * In particular, ncurses' former one-second ESCDELAY must fail this check. */
static bool cancel_with_lone_escape(Terminal *terminal)
{
    terminal->used = 0;
    terminal->output[0] = '\0';
    double end = now() + 0.5;
    ssize_t count;
    do { count = write(terminal->fd, "\033", 1); } while (count < 0 && errno == EINTR);
    if (count != 1) return false;
    while (now() < end && now() < terminal->deadline) {
        double remaining = end - now();
        if (remaining <= 0) break;
        if (!drain(terminal, remaining < 0.01 ? remaining : 0.01)) return false;
        if (strstr(terminal->output, "cancelled.")) return now() <= end;
    }
    return false;
}
int main(int argc, char **argv)
{
    Terminal terminal = {.fd = -1, .pid = -1, .deadline = now() + 12};
    char directory[] = "/tmp/texcel-ui-XXXXXX", path[256] = "";
    bool invalid_input = argc == 3 && strcmp(argv[2], "--invalid-utf8") == 0;
    const char *failure = NULL;
    Sheet *sheet = NULL;
    int status = 0;
    bool reaped = false;
#define CHECK(condition, message) do { if (!(condition)) { failure = (message); goto cleanup; } } while (0)
    CHECK(argc == 2 || invalid_input, "expected executable path");
    CHECK(mkdtemp(directory), "cannot create temporary directory");
    snprintf(path, sizeof path, "%s/book.csv", directory);
    if (invalid_input) {
        FILE *input = fopen(path, "wb");
        CHECK(input, "cannot create malformed UTF-8 fixture");
        bool written = fputs("7,=A1*2,valid-prefix\xff-tail\r\n", input) >= 0;
        CHECK(fclose(input) == 0 && written, "cannot write malformed UTF-8 fixture");
    }
    struct winsize size = {.ws_row = 32, .ws_col = 120};
    terminal.pid = forkpty(&terminal.fd, NULL, NULL, &size);
    CHECK(terminal.pid >= 0, "forkpty failed");
    if (terminal.pid == 0) {
        setenv("TERM", "xterm-256color", 1);
#ifdef __APPLE__
        setenv("LC_ALL", "en_US.UTF-8", 1);
#else
        setenv("LC_ALL", "C.UTF-8", 1);
#endif
        execl(argv[1], argv[1], invalid_input ? path : "--empty", (char *)NULL);
        _exit(127);
    }
    CHECK(fcntl(terminal.fd, F_SETFL, O_NONBLOCK) != -1, "cannot configure PTY");
    while (!strstr(terminal.output, "Ready"))
        CHECK(drain(&terminal, 0.1), "terminal failed to become ready");
    if (invalid_input) {
        CHECK(keys(&terminal, "\007C1\r"), "invalid UTF-8 navigation failed");
        CHECK(keys(&terminal, "\033OQ"), "invalid UTF-8 F2 failed");
        CHECK(keys(&terminal, "\r\023"), "invalid UTF-8 preservation save failed");
        char detail[256];
        Sheet *preserved = sheet_load_csv(path, 1, 3, detail, sizeof detail);
        bool unchanged = preserved && strcmp(sheet_raw(preserved, 0, 2), "valid-prefix\xff-tail") == 0;
        sheet_destroy(preserved);
        CHECK(unchanged, "F2 silently truncated malformed UTF-8 text");
    }
    CHECK(keys(&terminal, "\007"), "go-to prompt failed");
    CHECK(keys(&terminal, "A1\r"), "go-to failed");
    CHECK(keys(&terminal, "7\r"), "numeric edit failed");
    CHECK(keys(&terminal, "\t"), "B1 navigation failed");
    CHECK(keys(&terminal, "=A1*2\r"), "formula edit failed");
    /* Editing an existing formula must retain its text and selection. Resize
     * while a draft is active, then verify the exact committed formula on disk. */
    CHECK(begin_edit(&terminal, "\005"), "Ctrl+E did not enter formula-bar editing");
    CHECK(keys(&terminal, "+1000\r"), "Ctrl+E formula update failed");
    CHECK(begin_edit(&terminal, "\033OQ"), "F2 did not enter formula-bar editing");
    CHECK(keys(&terminal, "+999\003"), "F2 cancellation failed");
    CHECK(begin_edit(&terminal, "\033OQ"), "Esc regression formula edit start failed");
    CHECK(keys(&terminal, "+777"), "Esc regression draft input failed");
    CHECK(cancel_with_lone_escape(&terminal), "single Esc did not cancel within 500ms");
    /* A committed marker after Tab proves navigation resumed outside editing;
     * the existing final CSV assertions also prove the formula was preserved. */
    CHECK(keys(&terminal, "\tgrid-marker\r"), "grid navigation after Esc failed");
    CHECK(keys(&terminal, "\007B1\r"), "return to formula after Esc failed");
    CHECK(begin_edit(&terminal, "\005"), "formula resize draft start failed");
    CHECK(keys(&terminal, "+10"), "formula resize draft input failed");
    size.ws_row = 24; size.ws_col = 80;
    CHECK(ioctl(terminal.fd, TIOCSWINSZ, &size) == 0 && drain(&terminal, 0.15), "resize during edit failed");
    size.ws_row = 32; size.ws_col = 120;
    CHECK(ioctl(terminal.fd, TIOCSWINSZ, &size) == 0 && drain(&terminal, 0.15), "restore during edit failed");
    CHECK(keys(&terminal, "\r"), "resized formula draft commit failed");
    CHECK(keys(&terminal, "\t"), "C1 navigation failed");
    CHECK(keys(&terminal, "上海\r"), "UTF-8 edit failed");
    CHECK(keys(&terminal, "bad replacement"), "cancel edit start failed");
    CHECK(keys(&terminal, "\003"), "cancel edit failed");
    CHECK(keys(&terminal, "\t\xf0\x9f\x99\x82\xf0\x9f\x99\x82\177\r"), "supplementary Unicode edit failed");
    CHECK(keys(&terminal, "\023"), "save prompt failed");
    if (!invalid_input) {
        CHECK(keys(&terminal, path), "save path failed");
        CHECK(keys(&terminal, "\r"), "save failed");
    }
    /* Exit can close the PTY before drain returns, so collect status separately. */
    (void)keys(&terminal, "\021");
    while (now() < terminal.deadline) {
        pid_t result = waitpid(terminal.pid, &status, WNOHANG);
        if (result == terminal.pid) { reaped = true; break; }
        CHECK(result >= 0 || errno == EINTR, "waitpid failed");
        (void)drain(&terminal, 0.05);
    }
    CHECK(reaped, "UI process timed out");
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0, "UI process failed");
    CHECK(!strstr(terminal.output, "ERROR: AddressSanitizer") &&
          !strstr(terminal.output, "runtime error:"), "sanitizer reported an error");
    char detail[256];
    sheet = sheet_load_csv(path, 1, 3, detail, sizeof detail);
    CHECK(sheet, "saved CSV cannot be loaded");
    Value a = sheet_value(sheet, 0, 0), b = sheet_value(sheet, 0, 1), c = sheet_value(sheet, 0, 2);
    CHECK(a.kind == VALUE_NUMBER && a.number == 7, "A1 numeric content mismatch");
    CHECK(strcmp(sheet_raw(sheet, 0, 1), "=A1*2+1000+10") == 0, "B1 formula edit/cancel/resize mismatch");
    CHECK(b.kind == VALUE_NUMBER && b.number == 1024, "B1 edited formula calculation mismatch");
    CHECK(c.kind == VALUE_TEXT && strcmp(c.text, "上海") == 0, "C1 UTF-8 or cancellation mismatch");
    CHECK(strcmp(sheet_raw(sheet, 0, 3), "\xf0\x9f\x99\x82") == 0, "supplementary Unicode backspace mismatch");
cleanup:
    if (terminal.pid > 0 && !reaped) {
        kill(terminal.pid, SIGKILL);
        while (waitpid(terminal.pid, &status, 0) < 0 && errno == EINTR) {}
    }
    if (terminal.fd >= 0) close(terminal.fd);
    sheet_destroy(sheet);
    if (*path) unlink(path);
    rmdir(directory);
    if (failure) { fprintf(stderr, "UI test: %s\n", failure); return 1; }
    puts("UI integration test passed");
    return 0;
}
