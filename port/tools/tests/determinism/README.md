# N5 recorded simulation checks

These are test sources. The normal game build has no N5 hooks. A Clang overlay adds a one-pass Theater driver and an observer to a separate test build. All comparisons use the local two-player, authoritative Snowbound full film at 30 Hz, network version 5 and determinism version 4. The input must be a PC recording without snapshots, with two active player slots and at most 3,200 updates. No film, profile, map, executable or trace belongs in version control.

## Offline checks

Run one command at a time with Python 3, Clang and Git. Windows also uses LLD. From the repository root, the following command builds and runs small CPU fixtures only.

```powershell
python -B port/tools/tests/determinism/test.py
```

The test builds the actual observer, formatter and driver against small stand-ins for the game. It compares unoptimized and optimized runs in opposite player iteration orders. A deliberate one-bit position change must be reported at tick 5, update 4, in player slot 1. Other cases cover an absent unit, a late frame, duplicated or missing updates, failed exit, wrong input, accidental comparison of a capture with itself, nonfinite coordinates, damaged traces and identical runs with an inconsistent seed.

With the local M5 film and its original recording log, the second command extracts and runs the timed-round branch from a Git revision and the current source. The default reference is the original Windows beta.30 release tag.

```powershell
python -B port/tools/tests/determinism/rounds.py $film $recordLog --reference v0.21.0-beta.30
```

The clock starts at zero. The test reads the rule duration and update flags from the film. It runs the engine's time-limit, round countdown, server state transitions and timer logic. It compares eight fields per tick between revisions, then checks the game time, round number and active flag against the original log. It assumes individual Slayer with two one-minute rounds and no score winner. External events, scoring, player iteration and results storage are stand-ins. Physics, player movement, randomness and the rest of the world require real playback.

## Isolated playback on a stable test machine

Use an offline, disposable profile for each run. Keep the original recording unchanged. Put an identical local copy at `cache1/n5.film` in each test data directory. Use matching stock game content and the same test sources for both builds. Keep test binaries separate from releases. A previous shutdown failure after recording is still a failed game run, even if the recording is complete.

1. Run `python -B port/tools/tests/determinism/prepare.py $film $overlay` with a new scratch directory. Use `--root` to target another source tree, such as the reference checkout. Preparation validates the header, update order, player masks and footer, then writes private copies of three translation units, a Clang overlay and a CMake include. It leaves the input tree unchanged.
2. For Windows or Linux, use the printed `-DCMAKE_PROJECT_INCLUDE=...` argument when configuring a fresh test build with the project's usual toolchain. Build serially. For Mac, use a fresh `OUT_DIR` and pass `-O2 -ivfsoverlay /absolute/overlay/overlay.json -iquote/absolute/path/to/determinism` in the Mac build script's `OPT` environment variable, with paths free of spaces and one job. Regenerate the overlay after source or film changes. Never ship or install these builds over a player build.
3. Use the following capture commands only on hardware cleared for full game runs. Each starts one instrumented executable, opens the film from its dedicated profile, waits for all applied updates, returns to the menu, then requests normal exit. The wrapper resets inherited game overrides, disables live services, LAN, port mapping, bots and modded maps, and checks the input and executable digests before and after. Only the observer records are retained. Use a new output file for each run.

```powershell
python -B port/tools/tests/determinism/capture.py $referenceExe $referenceData reference $firstTrace
python -B port/tools/tests/determinism/capture.py $candidateExe $candidateData candidate $secondTrace
```

4. Compare the captures anywhere with Python. The recording log is optional. Including it checks both runs against the older recorder's clock, seed, round and player count. Repeat the reference build against itself using a fresh capture to check repeatability, then compare different builds and platforms.

```powershell
python -B port/tools/tests/determinism/compare.py $film $firstTrace $secondTrace --recording-log $recordLog
```

## What a result means

The observer samples on the simulation thread after the tick's time advance and before the update queues are destroyed. Update zero corresponds to completed tick one. The film's stored time and seed describe the start of the update. The observer compares those values with the actual pre-state and links them to the preceding post-state. It checks the final tick directly. Seeking, repeated ticks, missing updates and reader lookahead cannot count as completion.

The schema has 18 update and world fields and 22 fields per player. Slots are stable across iteration order. State includes game time, RNG, round state and timers, team, accumulated and pending scores, respawn, death and lives, unit presence, attachment, position, velocity, forward and up vectors, body and shield. Fields use fixed-width hexadecimal words. Floats compare by exact IEEE 754 bits, including signed zero. No process addresses, raw structures, names or machine identifiers enter the state digest. The build label, binary fingerprint, host and capture ID identify the runs separately.

A successful comparison prints a state digest and the round transitions. Failure reports the first differing tick, update, field and values when available. A malformed, incomplete or failed run is inconclusive. Agreement applies to these observed fields on this film. It cannot establish full-world, campaign, co-op, live network or Xbox equivalence.
