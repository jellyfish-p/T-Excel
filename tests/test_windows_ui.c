#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

/* Exercise the shipped Win32 executable through the real Windows pseudoconsole.
 * No renderer emulation and no injected application hooks are involved. */
typedef struct {
    HPCON console;
    HANDLE input, output;
    PROCESS_INFORMATION process;
    char captured[262144];
    size_t used;
} Terminal;

static void drain(Terminal *t) {
    DWORD available = 0, count = 0;
    /* Keep polling bounded even if a broken child continuously writes. The
     * enclosing wait must remain able to observe its deadline and kill it. */
    ULONGLONG until = GetTickCount64() + 100;
    while (GetTickCount64() < until &&
           PeekNamedPipe(t->output, NULL, 0, NULL, &available, NULL) && available) {
        char chunk[4096];
        DWORD amount = available < sizeof chunk ? available : (DWORD)sizeof chunk;
        if (!ReadFile(t->output, chunk, amount, &count, NULL) || !count) break;
        if (t->used + count >= sizeof t->captured) t->used = 0;
        memcpy(t->captured + t->used, chunk, count);
        t->used += count;
        t->captured[t->used] = 0;
    }
}


static int wait_text(Terminal *t, const char *text) {
    ULONGLONG until = GetTickCount64() + 3500;
    do {
        drain(t);
        if (strstr(t->captured, text)) return 1;
        if (WaitForSingleObject(t->process.hProcess, 0) == WAIT_OBJECT_0) break;
        Sleep(10);
    } while (GetTickCount64() < until);
    fprintf(stderr, "Missing terminal output: %s\n", text);
    fprintf(stderr, "Captured %zu bytes: %.1200s\n", t->used, t->captured);
    return 0;
}
static int keys(Terminal *t, const char *text) {
    DWORD count;
    t->used = 0; t->captured[0] = 0;
    return WriteFile(t->input, text, (DWORD)strlen(text), &count, NULL) && count == strlen(text);
}
static int saved(const wchar_t *path, const char *expected) {
    char data[1024];
    FILE *file = _wfopen(path, L"rb");
    if (!file) return 0;
    size_t count = fread(data, 1, sizeof data - 1, file);
    data[count] = 0;
    fclose(file);
    return strcmp(data, expected) == 0;
}
int wmain(int argc, wchar_t **argv) {
    Terminal t = {0};
    HANDLE input_read = NULL, output_write = NULL;
    STARTUPINFOEXW startup = {0};
    BOOL attributes_initialized = FALSE;
    SIZE_T attribute_size = 0;
    wchar_t command[32768], folder[MAX_PATH], path[MAX_PATH] = L"";
    char utf8_path[MAX_PATH * 4];
    DWORD code = 1;
    const char *failure = NULL;
#define CHECK(test, message) do { if (!(test)) { failure = (message); goto done; } } while (0)
    CHECK(argc == 2, "Expected texcel.exe path");
    DWORD folder_length = GetTempPathW(MAX_PATH, folder);
    CHECK(folder_length && folder_length < MAX_PATH, "Temporary directory path exceeds test buffer");
    CHECK(GetTempFileNameW(folder, L"\x8868\x683c", 0, path), "Cannot create Unicode test path");
    CHECK(DeleteFileW(path), "Cannot prepare first-save path");
    CHECK(WideCharToMultiByte(CP_UTF8, 0, path, -1, utf8_path, sizeof utf8_path, NULL, NULL), "Path encoding");
    CHECK(CreatePipe(&input_read, &t.input, NULL, 0), "Input pipe");
    CHECK(CreatePipe(&t.output, &output_write, NULL, 0), "Output pipe");
    COORD size = {120, 32};
    CHECK(SUCCEEDED(CreatePseudoConsole(size, input_read, output_write, 0, &t.console)), "CreatePseudoConsole");
    InitializeProcThreadAttributeList(NULL, 1, 0, &attribute_size);
    startup.lpAttributeList = malloc(attribute_size);
    CHECK(startup.lpAttributeList, "Attribute allocation");
    CHECK(InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &attribute_size), "Attribute init");
    attributes_initialized = TRUE;
    CHECK(UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE,
                                    t.console, sizeof t.console, NULL, NULL), "Attribute update");
    startup.StartupInfo.cb = sizeof startup;
    CHECK(swprintf(command, sizeof command / sizeof *command, L"\"%ls\" --empty", argv[1]) > 0, "Command");
    /* CTest redirects this host's stdio. Do not propagate those pipes into the
     * new console session: let Windows initialize its own console handles. */
    HANDLE old_in = GetStdHandle(STD_INPUT_HANDLE), old_out = GetStdHandle(STD_OUTPUT_HANDLE),
           old_err = GetStdHandle(STD_ERROR_HANDLE);
    SetStdHandle(STD_INPUT_HANDLE, NULL); SetStdHandle(STD_OUTPUT_HANDLE, NULL); SetStdHandle(STD_ERROR_HANDLE, NULL);
    BOOL created = CreateProcessW(NULL, command, NULL, NULL, FALSE, EXTENDED_STARTUPINFO_PRESENT,
                                  NULL, NULL, &startup.StartupInfo, &t.process);
    SetStdHandle(STD_INPUT_HANDLE, old_in); SetStdHandle(STD_OUTPUT_HANDLE, old_out); SetStdHandle(STD_ERROR_HANDLE, old_err);
    CHECK(created, "CreateProcessW");
    CloseHandle(input_read); input_read = NULL;
    CloseHandle(output_write); output_write = NULL;
    CHECK(wait_text(&t, "Ready"), "Initial screen");
    CHECK(keys(&t, "7\r") && wait_text(&t, "Cell updated"), "Number input");
    CHECK(keys(&t, "\t=A1*2\r") && wait_text(&t, "14"), "Formula input");
    CHECK(keys(&t, "\005") && wait_text(&t, "Enter commits") && wait_text(&t, "Editing"), "Ctrl+E formula-bar edit");
    CHECK(keys(&t, "+1000\r") && wait_text(&t, "1014"), "Existing formula update and recalculation");
    CHECK(keys(&t, "\x1bOQ") && wait_text(&t, "Enter commits"), "F2 formula-bar edit");
    CHECK(keys(&t, "+999\003") && wait_text(&t, "1014"), "F2 cancellation preserves formula");
    CHECK(keys(&t, "\x1bOQ") && wait_text(&t, "Enter commits"), "Esc regression formula edit start");
    CHECK(keys(&t, "+777") && wait_text(&t, "=A1*2+1000+777"), "Esc regression formula draft");
    CHECK(keys(&t, "\x1b") && wait_text(&t, "Edit cancelled."), "Single Esc cancels formula editing");
    CHECK(keys(&t, "\tgrid-marker\r") && wait_text(&t, "Cell updated"), "Grid navigation after Esc");
    CHECK(keys(&t, "\007B1\r") && wait_text(&t, "=A1*2+1000"), "Return to preserved formula after Esc");
    CHECK(keys(&t, "\005") && wait_text(&t, "Enter commits"), "Formula resize draft start");
    CHECK(keys(&t, "+10") && wait_text(&t, "=A1*2+1000+10"), "Formula resize draft input");
    t.used = 0; t.captured[0] = 0;
    size.X = 80; size.Y = 24;
    CHECK(SUCCEEDED(ResizePseudoConsole(t.console, size)), "Resize during formula edit");
    CHECK(wait_text(&t, "Enter commits"), "Editing survives smaller window");
    t.used = 0; t.captured[0] = 0;
    size.X = 120; size.Y = 32;
    CHECK(SUCCEEDED(ResizePseudoConsole(t.console, size)), "Restore during formula edit");
    CHECK(wait_text(&t, "Enter commits"), "Editing survives restored window");
    CHECK(keys(&t, "\r") && wait_text(&t, "1024"), "Resized draft commit and recalculation");
    CHECK(keys(&t, "\t\xe4\xb8\x8a\xe6\xb5\xb7\r") && wait_text(&t, "\xe4\xb8\x8a\xe6\xb5\xb7"), "Unicode input/display");
    CHECK(keys(&t, "cancel\003") && wait_text(&t, "\xe4\xb8\x8a\xe6\xb5\xb7"), "Cancel preserves Unicode");
    CHECK(keys(&t, "\x1bOQ") && wait_text(&t, "Enter commits"), "F2 edit existing Unicode");
    CHECK(keys(&t, "append\x1b") && wait_text(&t, "\xe4\xb8\x8a\xe6\xb5\xb7"), "Esc cancel existing Unicode");
    CHECK(keys(&t, "\t\xf0\x9f\x99\x82\xf0\x9f\x99\x82\x7f\r") &&
          wait_text(&t, "\xf0\x9f\x99\x82"), "Supplementary Unicode and backspace");
    CHECK(keys(&t, "\023") && wait_text(&t, "Save CSV path"), "Save prompt");
    CHECK(keys(&t, utf8_path), "Unicode path input");
    /* Wait until all path keys have been processed before submitting. */
    Sleep(100); drain(&t);
    CHECK(keys(&t, "\r") && wait_text(&t, "Saved CSV"), "First save");
    CHECK(saved(path, "7,=A1*2+1000+10,\xe4\xb8\x8a\xe6\xb5\xb7,\xf0\x9f\x99\x82\r\n"), "UTF-8 CSV and formula-bar round trip");
    CHECK(keys(&t, "\007A1\r8\r") && wait_text(&t, "1026"), "Recalculation");
    CHECK(keys(&t, "\023") && wait_text(&t, "Saved CSV"), "Overwrite save");
    CHECK(saved(path, "8,=A1*2+1000+10,\xe4\xb8\x8a\xe6\xb5\xb7,\xf0\x9f\x99\x82\r\n"), "Overwrite persisted");
    t.used = 0; t.captured[0] = 0;
    size.X = 47; size.Y = 11;
    CHECK(SUCCEEDED(ResizePseudoConsole(t.console, size)), "Resize small");
    CHECK(wait_text(&t, "resize terminal to at least"), "Small terminal prompt");
    t.used = 0; t.captured[0] = 0;
    size.X = 120; size.Y = 32;
    CHECK(SUCCEEDED(ResizePseudoConsole(t.console, size)), "Resize restore");
    CHECK(wait_text(&t, "\xe4\xb8\x8a\xe6\xb5\xb7"), "Restored Unicode grid");
    CHECK(keys(&t, "\021"), "Quit input");
    ULONGLONG until = GetTickCount64() + 3000;
    while (WaitForSingleObject(t.process.hProcess, 0) == WAIT_TIMEOUT && GetTickCount64() < until) {
        drain(&t); Sleep(10);
    }
    CHECK(GetExitCodeProcess(t.process.hProcess, &code) && code == 0, "Normal exit");
done:
    if (failure) {
        DWORD child_code = 0;
        if (t.process.hProcess) GetExitCodeProcess(t.process.hProcess, &child_code);
        fprintf(stderr, "Child status: 0x%08lx\n", child_code);
        fprintf(stderr, "Windows terminal test failed: %s (Win32 %lu)\n", failure, GetLastError());
        if (t.process.hProcess) TerminateProcess(t.process.hProcess, 1);
        code = 1;
    }
    if (t.process.hProcess) { WaitForSingleObject(t.process.hProcess, 2000); drain(&t); }
    /* Windows 10 and pre-24H2 Windows 11 can block in ClosePseudoConsole while
     * ConPTY has unwritten output. This host reads on this same thread, so
     * close the output pipe first instead of leaving it open and undrained.
     * See Microsoft's ClosePseudoConsole shutdown contract. */
    if (t.output) { CloseHandle(t.output); t.output = NULL; }
    if (t.input) { CloseHandle(t.input); t.input = NULL; }
    if (input_read) { CloseHandle(input_read); input_read = NULL; }
    if (output_write) { CloseHandle(output_write); output_write = NULL; }
    if (t.console) ClosePseudoConsole(t.console);
    if (attributes_initialized) DeleteProcThreadAttributeList(startup.lpAttributeList);
    free(startup.lpAttributeList);
    if (t.process.hThread) CloseHandle(t.process.hThread);
    if (t.process.hProcess) CloseHandle(t.process.hProcess);
    if (*path) DeleteFileW(path);
    if (!failure) puts("Windows TUI: Unicode, formulas, cancel, UTF-8 paths, overwrite, resize and quit passed");
    return (int)code;
}
