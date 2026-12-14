// Headless driver for test_windows_handoff.py. The same executable stands in
// for the short-lived importer and the Halo Reloaded window it opens.
#include "../launcher_windows.c"

int main(int argc, char **argv) {
    const wchar_t *closed = _wgetenv(L"TEST_STANDALONE_CLOSED");
    const wchar_t *confirmed = _wgetenv(L"TEST_HANDOFF_CONFIRMED");
    if (!closed || !confirmed) return 1;

    if (argc == 4 && !strcmp(argv[1], "--upgrade-from") && !strcmp(argv[2], "halo3")) {
        if (getenv("TEST_REJECT")) return 1;
        wchar_t self[PATH_CAP], cmd[] = L"HaloReloaded.exe --upgraded";
        if (!GetModuleFileNameW(NULL, self, PATH_CAP)) return 1;
        STARTUPINFOW si = {0};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdOutput = si.hStdError = GetStdHandle(STD_OUTPUT_HANDLE);
        PROCESS_INFORMATION pi;
        if (!CreateProcessW(self, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) return 1;
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--upgraded")) {
        // Hold the inherited writer until the old launcher requests WM_CLOSE.
        // Bound the wait so even a regressed launcher can finish the test.
        HANDLE done = OpenEventW(SYNCHRONIZE, FALSE, closed);
        HANDLE ack = OpenEventW(EVENT_MODIFY_STATE, FALSE, confirmed);
        if (GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) != FILE_TYPE_PIPE ||
            WaitForSingleObject(done, 4000) != WAIT_OBJECT_0) return 1;
        return SetEvent(ack) ? 0 : 1;
    }
    if (argc != 1 || !init_defaults() || !g_cfg.portable_mode) return 1;
    HANDLE done = CreateEventW(NULL, TRUE, FALSE, closed);
    HANDLE ack = CreateEventW(NULL, TRUE, FALSE, confirmed);
    if (!done || !ack) return 1;
    InitializeCriticalSection(&g_ui.lock);
    g_ui.busy = g_ui.upgrade_reloaded = g_ui.launch_after_ui = 1;
    if (getenv("TEST_CANCEL")) {
        wchar_t name[64];
        format_wide(name, 64, L"Local\\Halo3UpdateCancel-%lu", GetCurrentProcessId());
        g_ui.update_cancel = CreateEventW(NULL, TRUE, TRUE, name);
    }
    update_install_proc(NULL);
    MSG result;
    if (!PeekMessageW(&result, NULL, WM_APP_UPDATED, WM_APP_UPDATED, PM_REMOVE)) return 1;
    int code = (int)result.wParam, progress = g_ui.progress_pct;
    setup_wnd_proc(NULL, result.message, result.wParam, result.lParam);
    int close = PeekMessageW(&result, NULL, WM_CLOSE, WM_CLOSE, PM_REMOVE);
    if (close) SetEvent(done);
    int handoff = close && WaitForSingleObject(ack, 4000) == WAIT_OBJECT_0;
    printf("exit=%d progress=%d close=%d handoff=%d error=%d\n", code, progress, close, handoff, g_ui.has_error);
    CloseHandle(ack);
    CloseHandle(done);
    DeleteCriticalSection(&g_ui.lock);
    return g_ui.busy || g_ui.upgrade_reloaded || (close && g_ui.launch_after_ui);
}
