// Exercise the launcher's real folder-copy path with no UI, user settings or game processes.
#ifdef _WIN32
#undef UNICODE
#include "../launcher_windows.c"
#else
#define main launcher_main
#include "../launcher_linux.c"
#undef main
#endif
#include <assert.h>

#ifdef _WIN32
int wmain(int argc, wchar_t **argv) {
#else
int main(int argc, char **argv) {
    XGui gui = {0};
    gui.can_upgrade = g_ui.ready_to_play = 1;
    xgui_layout_buttons(&gui);
    int imports = 0, repairs = 0;
    assert(gui.nbtns <= (int)(sizeof(gui.btns) / sizeof(gui.btns[0])));
    for (int i = 0; i < gui.nbtns; ++i) {
        UiButton a = gui.btns[i];
        imports += a.id == BTN_IMPORT_360;
        repairs += a.id == BTN_REPAIR;
        for (int j = 0; j < i; ++j) {
            UiButton b = gui.btns[j];
            assert(a.x + a.w <= b.x || b.x + b.w <= a.x || a.y + a.h <= b.y || b.y + b.h <= a.y);
        }
    }
    assert(imports == 1 && repairs == 1);
#endif
    assert(argc == 3 && getenv("HALO3_IMPORT_TEST"));
    g_ui.cancel_requested = !!getenv("HALO3_IMPORT_CANCEL");
    Import360Result result = import_360_queue(argv[1], argv[2]);
    printf("%d %d %d\n", result.added, result.existing, result.failed);
    return 0;
}
