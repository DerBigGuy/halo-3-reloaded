#ifndef INTERFACE_USER_INTERFACE_STARTUP_MOTD_H
#define INTERFACE_USER_INTERFACE_STARTUP_MOTD_H

#if !defined(_XBOX) || defined(__clang__)
// Called from the first main menu once it can take input, and with zero when it is disposed.
extern "C" void __cdecl port_guide_startup_motd_update(int menu_ready);
#endif

#endif
