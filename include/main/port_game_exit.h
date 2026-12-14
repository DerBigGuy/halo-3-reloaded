#ifndef MAIN_PORT_GAME_EXIT_H
#define MAIN_PORT_GAME_EXIT_H

#if !defined(_XBOX) || defined(__clang__)
#include "../platform/abi.h"
#ifdef __cplusplus
extern "C" {
#endif
void PORT_ENGINE_CALL port_game_loop_ready(void);
int PORT_ENGINE_CALL port_request_game_exit(void);
int PORT_ENGINE_CALL port_begin_game_exit(void);
#ifdef __cplusplus
}
#endif
#endif

#endif
