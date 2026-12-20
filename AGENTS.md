# Agent & Contributor Technical Guide

Short technical ruleset for coding agents and developers working in this repository.

## Branches
- There are two branches: `master` holds stable releases and `beta` holds beta releases plus all day-to-day work.
- Work in the main checkout, on `beta`. Do not create side branches or extra worktrees. Commit finished work to `beta` straight away rather than leaving it uncommitted.
- Committing to `beta` publishes nothing; a beta release is a separate, deliberate step. After a stable release, merge `master` back into `beta`.
- Exception: while a release is being made, its GitHub build and test branches (`package/...`, `verify/...`, `check/...`) may exist. Delete them as soon as the release is published.

## Coordination
- Before editing, check active project threads. Tell other active agents which files you plan to touch, and agree on ownership where work overlaps.
- Keep unrelated edits intact. Coordinate compiler use on memory-limited machines.

## Project Philosophy
- **Retail 2007 Halo 3 behavior is always the default.**
- Any PC quality-of-life feature must be an **opt-in setting** wired through:
  1. `port/sdk/runtime/port_config.h` (`enum port_setting` + `PORT_MS_ABI` getter)
  2. `port/sdk/runtime/port_config.c` (`k_settings[]`, `exported()`, getter)
  3. `port/sdk/runtime/start_menu_settings.c` (Start Menu -> Settings category row)
  4. A small wrapper header in `include/` if consumed by `tu/` (see `include/camera/camera_field_of_view_setting.h` for the reference pattern)
- **Cleanroom boundary:** Never add or commit `.iso`, `.xex`, `.pe`, `.map`, `.pack`, `.bik`, retail shaders, XDK headers, or MCC files.

## Compilation & ABI Boundaries
- `tu/*.cpp` and `port/sdk/*/*.cpp` (excluding `port/sdk/d3d/{vulkan,gpu,xenos,d3d12,d3d11}_*.cpp`) compile with **MS C++ ABI** (`x86_64-pc-windows-msvc-elf` on Linux, `x86_64-pc-windows-msvc` on Windows).
- `port/sdk/*/*.c`, `port/data/*.cpp`, `port/shaders/*.cpp`, and renderer files compile with **native host ABI**.
- Every host C/C++ function called from `tu/` or MS-ABI SDK code **must** have `PORT_MS_ABI` on both declaration and definition, and `extern "C" ... __cdecl` in headers included by `tu/`.
- `halo3_runtime` and `halo3_data` compile with `-Wall -Wextra -Werror` on `x86_64`.

## Editing `tu/`
- Keep diffs in `tu/` minimal and isolated.
- Guard PC-only code in `tu/` with `#if !defined(_XBOX) || defined(__clang__)` so the retail Xbox 360 PPC build stays byte-matching.
- Do not change retail struct sizes or `typedef char ..._offset[...]` static assertions.

## Simulation, Networking & Bots
- Never mutate simulation state (e.g., `weapon_trigger_recover`, `weapon_set_state`, `simulation_action_*`) from input generation, render hooks, or `port_bot_ai_generate_action`. Bots must act only through normal player action inputs.
- Preserve multiplayer/Theater determinism and Halo 3 Online backwards compatibility.

## Verification
- Server changes: run `node server/test/smoke.js`.
- Port/TU changes: compile the modified targets (and `halo3_runtime`, `halo3_data`, `halo3_gpu`, `halo3_sdk`) with CMake + Ninja, and verify behavior in-game before submitting a PR.
