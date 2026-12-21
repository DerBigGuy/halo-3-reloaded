# Agent & Contributor Technical Guide

Short technical ruleset for coding agents and developers working in this repository.

## Branches and tracks
- `master` holds stable releases. `beta` holds what the next beta release contains. Every piece of work lives on its own **track**, managed by `python port/tools/track.py` (run it without arguments for help).
- Start any change with `track.py start <short-name>`. It prints the track's folder: edit, test and commit only there. Use one track per fix or feature, and keep each one shippable on its own.
- Commit as you go: a commit means "ready to try". The user's dev build contains only committed work, and in these folders commits are the only backup of your edits.
- Never edit or commit in the main checkout. It holds the `dev` branch: beta plus every track, combined automatically, and the user's dev build is made from it. `track.py adopt <name>` moves stray edits there onto a track.
- `track.py check` compiles what your track changed with the dev build's flags. `track.py dev` combines everything and builds the dev game. Only one build or check runs at a time.
- A track reaches `beta` only when the user picks it. Before shipping, build that exact mix with `track.py dev --only=<a>,<b>`, run `track.py check --release` on each picked track, then `track.py ship <a> <b> --push`. Shipped tracks are removed automatically. Never create other branches or worktrees by hand.
- Shipping publishes nothing; a beta release is a separate, deliberate step. Run `track.py hold` while a release is being made and `track.py release` after it.
- After a stable release, merge `master` into `beta` on a track of its own and ship that.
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
