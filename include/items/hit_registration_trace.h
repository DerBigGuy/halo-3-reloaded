#ifndef ITEMS_HIT_REGISTRATION_TRACE_H
#define ITEMS_HIT_REGISTRATION_TRACE_H

#include "items/hit_registration.h"
#include "items/hit_evidence.h"
#include "cseries/cseries.h"

extern "C" char *__cdecl getenv(const char *name);
extern "C" void __cdecl port_write_error(const char *text);

namespace hit_registration
{
    // Simulation-thread diagnostics. Never feed trace data back into gameplay.
    inline bool tracing(unsigned char report)
    {
        if (!precision_round(report))
            return false;
        static int enabled = -1;
        if (enabled < 0)
        {
            const char *value = getenv("HALO3_HITREG_TRACE");
            enabled = value && value[0] == '1' && !value[1];
        }
        return enabled != 0;
    }
}

// A single write per event keeps lines intact even when other threads log.
#define HITREG_TRACE(...)                                                            \
    do {                                                                             \
        char hitreg_line[512];                                                       \
        csnzprintf(hitreg_line, sizeof(hitreg_line), "hitreg " __VA_ARGS__);          \
        port_write_error(hitreg_line);                                               \
    } while (0)

#endif
