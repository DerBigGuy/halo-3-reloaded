// port/sdk/runtime (macOS host): process entry. Cocoa wants the main thread for its windows and event loop, so the
// process's main() runs the application loop (port_macos_main_loop, window_macos.m) and the game, whose own main() is
// __real_main (the game objects are renamed at build time, port/build/macos/game-renames.map), runs on a thread of
// its own with a large stack. The game's static constructors run before main(), in link order: this object is linked
// first, so port_early_initialize runs ahead of them.
#include "../input/port_input.h"
#include "../kernel/guest_memory_macos.h"
#include "port_config.h"
#include "diagnostics.h"
#include "port_runtime.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

int PORT_MS_ABI __real_main(void);
void port_macos_main_loop(void);

void PORT_MS_ABI port_write_error(const char *text)
{
    unsigned int length = 0;
    while (text[length] != 0)
        length++;
    while (length > 0) {
        ssize_t written = write(2, text, length);
        if (written <= 0)
            return;
        text += written;
        length -= (unsigned int)written;
    }
}

// Every way out of the process but a return from main: no controller is left vibrating.
void PORT_MS_ABI port_exit(int code)
{
    port_diag_finish(code, 0);
    port_input_hardware_shutdown();
    _exit(code);
}

void PORT_MS_ABI port_run_atexit(void)
{
}

// Before the game's static constructors (see above): the crash handler first, so faults are reported by name; then
// the settings (halo3.ini), which set the HALO3_* variables the launch left unset before anything reads them.
__attribute__((constructor(101))) static void port_early_initialize(void)
{
    if (getenv("HALO3_MAC_APP"))
        setvbuf(stdout, NULL, _IOLBF, 0);
    port_install_crash_handler();
#ifdef PORT_MACOS_ARM64
    if (!port_guest_memory_init()) {
        port_write_error("port: cannot reserve the Xbox address space\n");
        _exit(7);
    }
#endif
    port_protect_poisoned_data();
    port_config_init();
    port_diag_boot();
}

static void *port_game_thread(void *parameter)
{
    (void)parameter;
    PD_EVENT(PD_MAIN, 0, 0, 0, 0);
    port_write_error("port: entering main()\n");
    const int code = __real_main();
    port_diag_finish(code, 1);
    port_exit_flush();
    port_input_hardware_shutdown();
    exit(code);
    return 0;
}

int main(int argc, char **argv)
{
    (void)argc; (void)argv;
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, (size_t)512 << 20);
    pthread_t game;
    if (pthread_create(&game, &attributes, port_game_thread, 0) != 0) {
        port_write_error("port: cannot start the game thread\n");
        return 1;
    }
    port_macos_main_loop(); // never returns: the game thread ends the process
    return 0;
}
