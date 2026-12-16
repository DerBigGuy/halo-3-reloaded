#ifndef NETWORKING_NETWORK_TRACE_H
#define NETWORKING_NETWORK_TRACE_H

// PC: HALO3_NET_TRACE=1 writes timestamped lines from the network game code to the log (port/sdk/online/lan.c), to
// follow a game across two copies of it on one PC. Off unless set. port_net_note writes a line whatever it is.

#if !defined(_XBOX) || defined(__clang__)
#include "cseries/cseries.h"

extern "C" int __cdecl port_net_trace_enabled(void);
extern "C" void __cdecl port_net_trace(const char *text);
extern "C" void __cdecl port_net_note(const char *text); // always: a line for players' logs

#define NETWORK_TRACE(...)                                                                                             \
    do {                                                                                                               \
        if (port_net_trace_enabled()) {                                                                                \
            char network_trace_text[160];                                                                              \
            csnzprintf(network_trace_text, sizeof(network_trace_text), __VA_ARGS__);                                   \
            port_net_trace(network_trace_text);                                                                        \
        }                                                                                                              \
    } while (0)
#endif

#endif // NETWORKING_NETWORK_TRACE_H
