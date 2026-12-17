# Autonomous jump navigation

A bot needs to find a place to run, leave the ground, clear a gap and keep walking from the far side. A line of sight to the goal only answers the aiming question.

## What runs in a match

* The ground survey checks support under several parts of the foot, headroom and body width. It keeps stacked decks separate and checks rises before joining them into a surface. An older shipped survey can supply the starting floor.
* Once the floor is ready, one shared, incremental scan follows open surface boundaries. It probes a fan of headings and nearby deck bearings, including diagonals and shallow drops. It measures the actual floor on both sides, including behind raised trim. It tests a runway, standing or tucked ballistic clearance, an interior landing and an exit. Both ends must join the walking graph on the correct storey. Discovery is deterministic and independent of human routes, destination coordinates and player slots.
* Each accepted direction gets its own ID. Several takeoffs may connect the same two waypoints. The first usable route can be planned before the scan finishes. If a later strip finds an easier line, an active crossing keeps its original ID. The planner prices the approach, launch speed, width, detours, map activity and individual preferences. The bot checks its current speed, gravity and landing speed limit. Walking remains possible around a small post.
* The selected crossing carries its actual takeoff and touchdown into movement. A bot coming in sideways can return to the back of the runway. Short climbs use a controlled approach speed. Committing requires alignment and forward velocity. A nearby opponent can still force a fight. Normal player controls handle movement, jumping, air steering and crouching.
* A final collision check includes moved objects and vehicles. Temporary floor blocks expire. An arc blocked under a bot's current gravity can veto just that bot's choice. Other failures affect the particular approach and fade. Floor support and actual flight are needed for confirmation. The journey still has to reach its destination.
* Completed, compatible surveys can carry an optional `TRV1` trailer. Old shipped floors without it are scanned as play starts. Training examples and geometry hashes from earlier experiments are unnecessary for discovery and steering.

## Reproduce the offline checks

Run one command at a time from the repository root with Python 3.10+ and a C++17 clang++ compiler. The audit reads local disc and add-on files through the game's installed paths or `HALO3_DISC` and `HALO3_DLC`. It streams static collision polygons to a temporary process in memory. No game launch, rendering or network service is involved. Raw trial rows and summaries stay in the output directory.

```powershell
$lab = "port/tools/botsim"
$work = "$env:LOCALAPPDATA/halo3/botsim-lab"
$env:BOT_AUDIT_MIN_FREE_MIB = "1950"
python -B "$lab/collision_audit.py" --maps all --pairs --require-journeys --out "$work/stock"
python -B "$lab/collision_audit.py" --maps all --markers --pairs --require-journeys --out "$work/fresh"
python -B "$lab/collision_audit.py" --maps 520 --blind --pairs --require-journeys --out "$work/one-start"
python -B "$lab/collision_audit.py" --report "$work/stock" --maps all --pairs --require-journeys
```

The optional free-memory guard uses Windows memory counters. Reports work without the installed maps. Keep the output directory of a reference run unchanged. For a controller comparison use `--repeat <previous>` with the same shipped surveys. For a change to discovery, use `--pairs-from <previous>` with a separate output directory. It preserves the same ordered source and destination positions, including pairs which no longer have a discovered lane. Use `--trace-pair ID` or `--trace-lane ID` with the relevant map to record the approach and stick inputs.

## How to read the counts

* **Discovery** counts offered directions. A direction known only to the old walking graph, a lift, a vehicle route or a jump missed by both representations is outside this population. A zero does not establish that a map has no jumps.
* **Runway trials** put an actor at rest on the measured approach and then to either side with transverse velocity. Three attempts per lane. A first landing requires one issued jump and one consumed landing. The clean count also excludes body contacts. A lane that needs extra speed uses the measured minimum plus 0.02 world units per second for these trials only. The output splits these from standard trials.
* **Destination pairs** use one start and finish for every distinct routable directed pair at standard movement. The bot gets no jump instruction. Each pair is tried with discovered routes hidden, then available. Both use the same graph, safeguards and controller. This isolates the effect of the new choices within the current code. It does not compare against a released binary. A fall, stall, unsupported device, overlong path, missing route or failure to reach the final position remains a miss.
* **Blackout** adds 36 whole journeys and 64 independent preference trials. It checks a centre-to-doorway trip, the reverse and two side starts. Require one jump, one landing, no contact, no retry, position within 0.45 horizontally and 0.32 vertically, and a clear central line on the base centre trips. The opening check uses the chord between actual launch and landing. It is only a regression assertion after planning. A clean side vault can pass separately. At least 90% of all 100 must cross the opening.
* **Fidelity** uses production survey, graph search, surface funnel and jump controls plus an independent fixed-step motion model. Steps require nearby support, clearance above and an already grounded actor. The model cannot reproduce all Havok contacts, collision materials, runtime props, kill zones, lifts, player traffic, fights, or ongoing tactical replans. These checks measure the simulator. A live Oddball match also depends on target selection under fire and what the engine actually does with each input.

## Local static collision results

For each set of floors, **directions** gives standard speed / all discovered, and **arrivals** gives hidden → available for the same start and end points. The two sets of floors produce different pairs. Compare within each column. The single-start check builds a separate floor for Blackout from just one ordinary spawn.

| Map | Packaged directions | Packaged arrivals | Fresh directions | Fresh arrivals |
| --- | ---: | ---: | ---: | ---: |
| Last Resort | 418 / 488 | 218 → 310 of 344 | 401 / 492 | 233 → 287 of 307 |
| Construct | 206 / 254 | 136 → 171 of 182 | 244 / 299 | 173 → 197 of 201 |
| High Ground | 578 / 666 | 304 → 458 of 515 | 560 / 627 | 362 → 465 of 493 |
| Guardian | 41 / 52 | 26 → 36 of 39 | 74 / 95 | 40 → 66 of 70 |
| Isolation | 530 / 601 | 304 → 433 of 473 | 617 / 689 | 433 → 530 of 572 |
| Valhalla | 728 / 846 | 366 → 534 of 566 | 636 / 776 | 348 → 439 of 458 |
| Epitaph | 58 / 135 | 39 → 52 of 54 | 87 / 159 | 63 → 70 of 71 |
| Snowbound | 469 / 571 | 256 → 367 of 396 | 581 / 825 | 295 → 335 of 367 |
| Narrows | 377 / 381 | 244 → 317 of 322 | 463 / 478 | 285 → 354 of 381 |
| The Pit | 371 / 447 | 237 → 302 of 320 | 430 / 524 | 314 → 364 of 379 |
| Sandtrap | 660 / 925 | 347 → 425 of 462 | 876 / 1,084 | 486 → 543 of 583 |
| Standoff | 928 / 1,190 | 388 → 580 of 629 | 1,229 / 1,528 | 597 → 694 of 751 |
| Longshore | 437 / 477 | 294 → 365 of 386 | 438 / 483 | 327 → 374 of 383 |
| Avalanche | 724 / 926 | 344 → 453 of 477 | 681 / 869 | 330 → 375 of 394 |
| Foundry | 37 / 43 | 23 → 31 of 33 | 52 / 58 | 32 → 39 of 43 |
| Assembly | 318 / 384 | 241 → 279 of 290 | 218 / 279 | 124 → 146 of 153 |
| Orbital | 17 / 23 | 9 → 17 of 17 | 22 / 31 | 18 → 18 of 21 |
| Blackout | 103 / 124 | 49 → 87 of 94 | 123 / 156 | 73 → 108 of 114 |
| Rat's Nest | 159 / 193 | 105 → 144 of 148 | 158 / 196 | 117 → 137 of 140 |
| Ghost Town | 233 / 262 | 133 → 186 of 213 | 271 / 314 | 169 → 220 of 244 |
| Cold Storage | 128 / 140 | 78 → 103 of 110 | 146 / 157 | 103 → 123 of 134 |
| Heretic | 240 / 271 | 143 → 194 of 208 | 240 / 291 | 162 → 200 of 207 |
| Sandbox | 0 / 0 | 0 → 0 of 0 | 4 / 12 | 1 → 2 of 2 |
| Citadel | 502 / 608 | 221 → 384 of 410 | 122 / 133 | 85 → 93 of 99 |
| **Total** | 8,262 / 10,007 | 4,505 → 6,228 of 6,688 | 8,673 / 10,555 | 5,170 → 6,179 of 6,567 |

| Floors | Clean first jumps | Arrived only with new routes | Arrived only with routes hidden | Failed both ways |
| --- | ---: | ---: | ---: | ---: |
| Packaged | 29,338 / 30,021 | 1,772 | 49 | 411 |
| Fresh with markers | 30,856 / 31,665 | 1,089 | 80 | 308 |
| Blackout single start | 496 / 519 | 18 | 3 | 7 |

| Blackout doorway | Clean arrivals | Through central opening | Other clean lines |
| --- | ---: | ---: | ---: |
| Packaged | 100 / 100 | 100 | 0 |
| Fresh with markers | 100 / 100 | 100 | 0 |
| Single start | 100 / 100 | 99 | 1 |

Sandbox exposed no new supported directions from the packaged survey. The fresh survey found 12, including four at standard speed. Zero pairs on a map give no result for that map. These runs cover detected jumps and their endpoints. They cannot count a jump that the scan never discovered.

The scan runs incrementally. At the ordinary budget it took 526 calls to finish Blackout on the packaged floors, 840 on fresh floors and 920 from a single start. The longest full pass was 6,643 calls on fresh Standoff. Usable directions enter the planner as the scan progresses. The budget is 1,900 units of collision work per call with one in-progress step allowed to finish. The peak was 3,698. These are work counts. There is no live frame-time measurement here.

No lane table filled up. The fresh survey removed endpoints of 90 directions during graph pruning, including 79 at standard speed. Those directions still have runway trials. They are excluded from the route pairs. The largest remaining failure category was stalling, with 275 packaged and 165 fresh trips still stalling after enabling the new choices.

## Checking a real playtest

Keep local playtest recording enabled. Read a new log after the match using the report-only command. It never starts a game.

```powershell
python -B "$lab/engine_journey.py" --report "$env:LOCALAPPDATA/halo3/bot_logs/play_NNNN.log" --out "$work/observed"
```

`LANE_SCAN` records the end of a new boundary scan and its query budget. `LANES` gives the map and count. `LANE` identifies the directed approach and landing on first use. The local log also has `LX` for input, airborne, landing, abort or cancelled approach. `launch_offset` and `landing_offset` are in hundredths of a world unit, measured along the intended line, across it and vertically. These are local diagnostics and add no online submission.

A trajectory qualifies as an observed flight when the same player, unit and lane issue an input, become airborne and confirm a landing in order. Cancellation labels are the active state when the approach disappeared. They can suggest what to investigate. The simulator-only `JR` and `JC` records separately test exact destination arrival. An ordinary playtest may show physical flights and zero scripted journeys.

For free-for-all Oddball the report lists the longest stationary period of each continuous possession. It requires at least five seconds, a 3D bounding box no more than three world units diagonally, and consecutive samples no more than 30 ticks apart. Each bot snapshot is matched to the nearest holder sample in that period. The four-unit count lists distinct bots seen within that distance in 3D. The report separates hunt tasks, selected targets, engagement mode and primary trigger input. A trigger sample cannot establish a hit. Flights include all other bots' confirmed lane flights during the period and their landing distance to the holder. They do not establish pursuit intent. Older recordings can show `lane_records=false`, in which case no flight conclusion is possible.

The pre-change Blackout recording had a 52-second stationary period near (−1.56, 10.27, −7.97). All 283 bot snapshots in it had a hunt task. Ten selected the holder, 113 selected someone else, and 160 had no target. Of the 88 in engagement mode, 87 selected someone else. The closest sampled bot was 6.85 world units away. For a new match compare distance, arrivals, approach cancellations and target choices together. A single jump counter cannot establish whether anyone challenged the holder.

For a separately authorised offline engine run, see `engine_journey.py --help`. It has a one-process time limit, an isolated save folder, explicit disc and DLC roots, and exits on map rejection or low memory. It offers goals through normal bot decisions and player inputs. It cannot move a bot directly to a required starting spot. Check the requested map and the number of complete starts before drawing conclusions.
