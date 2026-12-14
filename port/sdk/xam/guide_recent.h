#ifndef PORT_GUIDE_RECENT_H
#define PORT_GUIDE_RECENT_H
#include "../runtime/port_abi.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    unsigned long long xuid;
    char gamertag[32];
} guide_contact;
PORT_MS_ABI void guide_recent_update(const guide_contact *players, unsigned count);
#ifdef __cplusplus
}
#endif
#endif
