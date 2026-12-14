#ifndef PLATFORM_ABI_H
#define PLATFORM_ABI_H

// Shared headers are compiled twice. The game targets the Microsoft ABI.
// Native host translation units supply PORT_MS_ABI via port_abi.h.
#ifdef PORT_MS_ABI
#define PORT_ENGINE_CALL PORT_MS_ABI
#elif defined(__cplusplus)
#define PORT_ENGINE_CALL __cdecl
#else
#error "Include port_abi.h before the engine interface"
#endif

#endif
