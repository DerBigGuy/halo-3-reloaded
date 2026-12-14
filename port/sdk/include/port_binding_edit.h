#pragma once
#include "../input/kbm_bindings.h"
#include "../runtime/port_abi.h"

typedef struct port_binding_edit {
    port_kbm_bindings before, after;
} port_binding_edit;

enum { PORT_BIND_RESERVED = -1, PORT_BIND_UNCHANGED, PORT_BIND_READY, PORT_BIND_REVIEW };

#ifdef __cplusplus
extern "C" {
#endif
// Nonzero from moves all actions on an input. Otherwise assign one slot.
// The destination is a binding code (NONE clears the slot).
PORT_MS_ABI int port_settings_plan_binding(port_binding_edit *edit, int from, int action, int slot, int to);
// 1 saved, 0 stale proposal, -1 applied for this session but could not save.
PORT_MS_ABI int port_settings_apply_binding(const port_binding_edit *edit);
#ifdef __cplusplus
}
#endif
