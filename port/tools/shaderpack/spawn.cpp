// dxil_spawn: runs one external tool command line (DXC for dxil.cpp, spirv-opt for xenos.cpp) and waits for it,
// stopping and rerunning a run that never ends. process_run (common/tool.h) starts it without forking this
// multi-gigabyte process: CreateProcess on Windows, posix_spawnp elsewhere.
#define TOOL_LIBRARY // shaderpack's entry point is in main.cpp
#include "shaderpack.h"

// One tool run takes well under a second (spirv-opt -O on the largest module: ~0.2 s). A run still going after this
// long is stuck, not slow: spirv-opt from a Vulkan SDK (SPIRV-Tools v2026.1) once spun at full CPU for 15 minutes on a
// module it optimises in 0.2 s every other time, and the launcher's "Building shaders" sat at 79% with it.
// (-DSHADERPACK_TOOL_TIMEOUT_MS=... shortens it for tests.)
#ifndef SHADERPACK_TOOL_TIMEOUT_MS
#define SHADERPACK_TOOL_TIMEOUT_MS 120000
#endif
static const i64 TOOL_RUN_TIMEOUT_MS = SHADERPACK_TOOL_TIMEOUT_MS;
static const int TOOL_RUN_ATTEMPTS = 3;

Spawn_Result dxil_spawn(Slice<Str> cmd) {
    Str limit = duration_str(TOOL_RUN_TIMEOUT_MS * 1000000);
    for (int attempt = 1; attempt <= TOOL_RUN_ATTEMPTS; attempt++) {
        // the tool's own output is not this tool's (DXC writes its diagnostics to -Fe, spirv-opt has none): captured
        // and dropped
        Process_Result r = process_run(cmd, true, TOOL_RUN_TIMEOUT_MS);
        free((void *)r.out.p);
        free((void *)r.err_text.p);
        if (!r.started) return Spawn_Result{false, 0, r.err};
        if (!r.timed_out) {
            if (r.err.n > 0) return Spawn_Result{false, 0, r.err};
            return Spawn_Result{r.exited, r.exit_code, {}};
        }
        errfln("shaderpack: %s did not finish in %s (run %d of %d); stopped it", cmd[0], limit, attempt, TOOL_RUN_ATTEMPTS);
    }
    return Spawn_Result{false, 0, afmt("%s did not finish in %s, %d times", cmd[0], limit, TOOL_RUN_ATTEMPTS)};
}
