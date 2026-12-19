# Offline route lab

For objective roles, team snapshots and decision replay, see [Team decisions](TEAM.md).

## Run a movement scenario

Use Python 3 and clang++ from the repository root. The runner compiles one temporary controller at a time. It never launches the game. This example uses a local Blackout KOTH survey.

```powershell
$root = "$env:LOCALAPPDATA/halo3"
$map = "$root/bot_maps/map520_e4_63ef051a.bin"
$out = "$root/botsim-lab/example"
python -B port/tools/botsim/scenario.py --map $map --route 117 207 --out $out --repeat
python -B port/tools/botsim/scenario.py --map $map --scenario "$out/scenario.json" --out "$out/retest" --repeat
```

Open run.html to step through the controller trace, switch actors and compare the steering camera with the observer. The camera follows the movement target unless overridden. result.json contains the frame data. Edit scenario.json for another run. The graph and floor hashes protect against accidentally changing the survey. Use --expect arrived aborted to assert those outcomes for slots 0 and 1. The trace is saved even if the assertion fails.

### Branch and compare

Use the same map and the saved scenario. The director replays each history in a fresh controller and checks all saved frames before the first intervention. Up to 32 alternatives run serially.

```powershell
python -B port/tools/botsim/director.py --map $map --scenario "$out/scenario.json" --experiment experiment.json --out "$out/compare"
```

Example experiment.json for a jump still in progress at tick 20

```json
{
  "branches": [
    {"name":"Look away","events":[{"slot":0,"tick":4,"view":[3.14,0],"duration":10}]},
    {"name":"Wall","boxes":[{"bounds":[-5,3.5,-12,-3,3.65,-4],"start":8,"end":45}]}
  ],
  "sweep":{"event":{"slot":0,"tick":20},"field":"impulse","values":[[-1,0,0],[0,0,0],[1,0,0]]}
}
```

Open index.html for outcomes and replays. First change includes input metadata. Maximum separation compares positions at shared ticks only. In Observer, mint shows the control trajectory. Save branch exports a scenario for the selected slot and tick. Run the exported JSON with scenario.py.

Events apply before control decisions. Position, route, goal and physics reset crossing state. Goal requests a path from the nearest live node. Velocity replaces world velocity, impulse adds to it, team changes courtesy and view sets yaw and pitch in radians. Duration repeats view, stick or jump only. An offline-only inset of 0 to 0.6 world units shifts airborne steering laterally toward the inside of a gap landing. The original acceptance test stays unchanged.

The multi-agent diagnostic camera checks a 120° cone out to 25 world units against scripted boxes and survey deck midpoints. Sightings age in place for 90 ticks. This overlay does not influence decisions. It lacks unsurveyed walls, hearing, radar and engine visibility tests. The 90° viewer is narrower than the diagnostic cone.

To branch from a grounded on-foot capture, replace --route and its nodes with `--incident path/to/incident.json --slot 4 --tick 5540`. This starts a fresh approach on the recorded directed link. Horizontal velocity comes from the controller input where available, otherwise from the unit. Grounded starts settle onto the nearest available support within 0.45 world units, with zero vertical speed. The observer shows the original movement until the first capture gap or unit change. Differences after the fork include modelling error.

Example for a teammate clearing a landing:

```json
{
  "ticks": 150,
  "agents": [
    {"team": 1, "route": [117,207], "position": [-3.748,2.631,-8.028], "velocity": [-0.039,0.780,0]},
    {"team": 1, "route": [207,13]}
  ]
}
```

* Specify 1–16 agents. Each takes an explicit linked route or a start and goal node for the production path search. Slot order follows the array. Equal explicit teams enable landing courtesy. Completed agents stay in place.
* An agent's physics array gives gravity, jump speed, run speed and crouch height reduction in world units and seconds. Defaults are [4.17,3.08,2.25,0.22]. Set ground to false for an airborne start. The shared acceleration array sets ground and air acceleration, default [14,3].
* Tick numbers start at zero. An agent's `"inputs":{"0":{"jump":true,"stick":[0,1]},"1":{"jump":false}}` forces the indicated inputs. Stick uses world X and Y in the unit disk. Omitted controls return to the controller. The maximum is 900 ticks at 30 Hz.
* Add `"boxes":[{"bounds":[-5,3.35,-10,-3,3.65,-4],"start":0,"end":90,"velocity":[0,0,0]}]` at the top level for a barrier. Bounds are minimum XYZ followed by maximum XYZ. The optional end is exclusive. Moving boxes update each tick without carrying riders or pushing actors out of penetration.

The runner uses production planning, crossing, landing, yield and airborne steering helpers. It advances simplified physics at 120 Hz. Surveyed floors are one-sided rectangles at midpoint heights. Stairs, ramps, actor collisions and air control are estimates. There is no engine collision mesh, automatic wall detection, combat, full decision loop, lift or vehicle simulation. A failed leg ends the scenario. Use the route lab to examine detours. An arrival means the controller accepted the modelled landing. Check live captures before treating that result as an in-game improvement.

## Follow-up after play_0049

Run the repeated-failure cases first with this command. The match number counts MS headers from one. Cases with observed failures show the number of attempts and distinct player slots. The ordinary route and the new teammate's path can differ even when neither is physically reliable.

```powershell
$root = "$env:LOCALAPPDATA/halo3"
python -B port/tools/botsim/lab.py --checks --map "$root/bot_maps/map580_e1_ffd32973.bin" --log "$root/bot_logs/play_0049.log" --failures 4 --flight --out "$root/botsim-lab/rat-reliability"
```

The recorder uses binary append, checks that the file is empty and flushes the header before logging `FRAMES ready=1`. The earlier exclusive mode failed on the Windows legacy CRT. Search for `FRAMES stopped=` to distinguish path, append, seek, header, write, flush and size-limit failures. Neither the text log nor a synthetic capture proves that a new game recorded usable frames.

The route lab now asks a separate question after two distinct bots fail the same directed special crossing. Can a teammate still reach the destination, and does it use the same crossing? The white overlay shows the teammate's route. The live planner keeps all legal links. Costs fade over 600 ticks, clear on a successful traversal and reset when the graph is rebuilt. Equivalent launches on the same deck get a smaller penalty after corroboration. In free-for-all mode each bot learns privately. The experiment models a team even when the source layout was played in free-for-all.

For the next playtest, check 403 to 565 on Rat's Nest and 709 to 31 on Narrows. Compare legmiss, legavoid and legopen with crossstart, crossfail and crossadv. The new pursuit event records commitment to a settled holder. Press records whether an incidental rival displaced the hunt. For a controlled comparison of pursuit only, use the simulation pursuit mask 16 and rotate slots.

## Offline calibration

Collect frames from different maps, then run the following from the repository root with the actual filenames. Reserve the evaluation map for validation. Fit the gravity candidate on uninterrupted arcs with standard gravity traits and known takeoff and landing. The fit rejects short, discontinuous or obstructed samples. It requires five accepted arcs per map on at least two non-target maps with consistent medians. Use captures from one physics ruleset. A fit to the recorder's ground probes still needs independent validation.

```powershell
$root = "$env:LOCALAPPDATA/halo3"
python -B port/tools/botsim/calibrate.py "$root/bot_logs/play_0050.frames" "$root/bot_logs/play_0051.frames" --out "$root/botsim-lab/gravity.json"
python -B port/tools/botsim/lab.py --map "$root/bot_maps/map380_e3_db6f68c5.bin" --log "$root/bot_logs/play_0049.log" --flight --calibration "$root/botsim-lab/gravity.json" --out "$root/botsim-lab/held-out"
```

The calibration block in score.json compares median absolute timing error on jointly timed links and lists lost nominal arrivals. It leaves the baseline predictions and live game unchanged. Never tune jump speed or steering from gravity alone.

## Check prediction quality against an actual match

Use the one-based number of the MS header in a text log. This example reads saved predictions without a build. Omit --score to compile one temporary fixture and simulate all supported observed links serially. Use a separate output directory for each model revision.

```powershell
$root = "$env:LOCALAPPDATA/halo3"
python -B port/tools/botsim/quality.py "$root/bot_logs/play_0048.log" --match 5 --map "$root/bot_maps/map380_e3_db6f68c5.bin" --score "$root/botsim-lab/flight-narrows/score.json" --strict
```

Reports in botsim-lab/quality-check include a JSON accounting of every start and CSV rows for scored attempts with player, tick and directed edge. The checker validates survey dimensions and node counts. Cached predictions must also match graph and surface hashes, layout, mode and physics. Old logs do not prove layout identity. Verify the cache when variants have similar geometry.

Agreement compares a nominal advance against a logged landing. A landing cannot prove subsequent progress. Failure recall measures how many recorded failures the model anticipated. The majority reference always picks the most frequent recorded result in the scored subset. It is a descriptive sanity check, not a held-out estimate. The timing summary takes one median signed error per directed link among joint successes, then reports signed and absolute medians and nearest-rank p90. Missing or ambiguous evidence stays outside the denominator.

Strict mode returns 1 after writing reports if the sample lacks outcomes or timed links, has event inconsistencies, scores under half the starts, or fails to beat the majority reference. Half coverage is a diagnostic heuristic. Invalid inputs return 2. A clean result alone never approves a gameplay change.

## Capture a movement incident

Run `python -B port/tools/botsim/travel.py <log>` to check the recorder startup or stop message, companion header, complete frame count and incomplete tail before interpreting a session.

With the existing local bot_logs.on playtest switch enabled, the next rebuilt game writes a matching play_NNNN.frames file beside the text log on the first saved incident. No frames are sent to the community telemetry service. The recorder uses roughly 1.13 MiB of rolling history and caps each session at 64 MiB. Check the text log for FRAMES stop messages. A sudden exit can leave the last window incomplete.

Bot view projects surveyed decks at their midpoint heights with a diagnostic 90° horizontal field of view. Walls, dynamic collision and rendering are unavailable. Markers show remembered positions, including reports outside current line of sight. Only Observer shows the nearest human and other recorded actors. BOTFR002 stores the sensing pose, recent private reports and crossing inputs in 812 bytes per tick, about 82,646 frames per session. BOTFR001 shows an estimated camera from the output facing and no contacts.

Add `--probe` to the recorder command to compile the current crossing planner with clang++ and compare the same grounded approach with measured, stopped and aligned running velocities. Each probe starts a fresh transaction. It cannot reproduce prior attempts, subsequent steering or collision outcomes. Only exact layout and matching link geometry are eligible. Older captures require the matching text log for estimated physics. Use Next jump to inspect recorded jump inputs.

Press F8 once during play to mark the active bots. The normal key binding still runs. Set the launch environment variable HALO3_BOT_BOOKMARK_F to 1 through 12 to choose another function key or 0 to disable manual marks. The log lists MARK numbers. The inspector defaults to the marked bot closest to any living human. Use --slot for an explicit player. The nearest human can be a remote player.

Failures, missing routes, repeated starts, stalls and falls can trigger windows automatically. Each window includes up to 90 previous ticks and 60 following ticks, subject to a six-second automatic cooldown per bot. A fall marker ends the previous life. Successful landing samples have 15 following ticks and a separate one-minute cooldown. Windows overlap without duplicate frames. They only cover the normal bot action path. Death, early returns, a new unit or a map change can shorten coverage. These event-biased samples cannot estimate a whole-match failure rate.

Run these commands from the repository root. Change the bookmark number or use --incident N from the printed index. Retain the matching map cache and text log with the capture.

```powershell
$root = "$env:LOCALAPPDATA/halo3"
$capture = Get-ChildItem "$root/bot_logs/play_*.frames" | Sort-Object LastWriteTime -Descending | Select-Object -First 1
$out = "$root/botsim-lab/incident"
python -B port/tools/botsim/recorder.py $capture.FullName --bookmark 1 --out $out
$case = Get-Content -Raw "$out/incident.json" | ConvertFrom-Json
$e = $case.event
$cache = "map{0}_e{1}_{2:x8}.bin" -f $e.map,$e.engine,([int]$e.layout)
python -B port/tools/botsim/lab.py --incident "$out/incident.json" --map "$root/bot_maps/$cache" --out "$out/recheck"
```

Open incident.html to follow a bot, scrub captured samples and inspect movement and scored intents. Green highlights the final intent kind. Emergency and commitment rules can override the highest score or skip scoring altogether. Ground and forward normals come from existing bot probes, not a full physics contact manifold. Velocity differences are converted to acceleration at 30 Hz only for consecutive samples. Progress uses the previous goal for each step. Threat is the bot's current room estimate. The inspector uses the current layout cache, which can differ from live geometry.

The lab prioritises extracted directed links and writes contact replay results into score.json. It passes captured positions, ground flags and movement traits to the production transition code using a two-node route. Missing ticks end an attempt. Mismatched takeoff or landing coordinates skip it. This isolates a transition decision while keeping movement fixed. It cannot predict the subsequent input or full match outcome. An incident with no saved graph link can still be inspected. Use a separate output directory per capture when keeping comparisons.

## Surveyed flight probes

Add `--flight` to the command below and choose a separate output folder. Use a version 3 cache with a surveyed surface and a matching log containing PH telemetry. For example, use `--out "$root/botsim-lab/flight-narrows"`. Flight comparisons require a baseline generated with the same physics, surface, probes and scenarios. The runner reports lost advances on shared links separately from links no longer selected.

The optional pass uses recorded gravity, jump velocity and run speed. It samples each unique hop, climb, gap and drop on the planned, alternate and candidate routes at 30 Hz. Drops start at the lip of the surveyed rectangle. Nominal horizontal velocity aims for the surveyed landing with a run-speed cap. Other probes vary travel distance by 20 percent or apply a lateral displacement of 0.25 world units. Choose a link and probe in the viewer to see the arc and first contact.

* An advance requires a supported arrival on the intended rectangle or destination deck, a single route handoff and suppression of an immediate restart. The checks use production floor lookup and transition code. A timeout means the transition expired before this model landed. An other_floor result means the bot accepted a different floor from the expected deck.
* Floor geometry comes from surveyed cells. At the exact landing use the surveyed point height. Elsewhere use the rectangle midpoint and classify uncertain contacts with more than 0.08 vertical span as slope. Unmodelled links include jumps beyond the ballistic apex. There is no crouch, ledge assist, steering, wall, ceiling, moving object or player collision model. Success is conditional on the supplied trajectory. It does not establish that the live bot makes that approach.
* Log timings pair starts and landings with matching elapsed ticks and exclude single-tick restarts. The comparison uses the median recorded duration for each observed link. Commitment can start before or after physical takeoff. Treat discrepancies as investigation leads.

## Route sampling

From the repository root in PowerShell, run the Narrows regression with Python 3 and clang++ on PATH.

```powershell
$root = "$env:LOCALAPPDATA/halo3"
python -B port/tools/botsim/lab.py --checks --log "$root/bot_logs/play_0048.log" --goal -2.81 26.44 60.92 --out "$root/botsim-lab/narrows"
```

Open routes.html from the output directory. Rotate by dragging, scroll to zoom and scrub recorded samples on the first case. The lines include the surveyed takeoff and landing coordinates. The geometry is a waypoint graph. It has no collision mesh.

For a comparison after an edit, repeat the command with a different output folder and add `--baseline "$root/botsim-lab/narrows/score.json"`. The command checks graph identity, query pairs, replay edge and movement limits. Lost paths, planner misses, invalid paths and failed checks return a nonzero exit. Category changes are for review. Keep the output separate from the game caches.

* Select any local version 3 bot cache using `--map PATH`. The default requires a single Narrows Oddball cache. Omit the log and goal for general route sampling. A supplied goal gets roughly a third of the starts, using the nearest live node. The other starts and goals use a fixed seed. Use `--seed` and `--cases` to vary them.
* The log reader selects the longest repeated start on the requested map and mode and collects nearby position samples from that match. It checks the directed edge exists. The log terrain identifier and saved layout identifier differ, so verify the trace aligns before interpreting other layouts.
* The lab compiles the current production search, special lookup and motion delay into a temporary executable with a path observer. It checks the returned preview against the full parent chain. Live actors, dynamic portals, training bonuses and tactical costs are absent. Default movement limits are disabled. Set both `--jump` and `--gap` in world units to exercise reach filters.
* Each reachable path gets a simulated failure on the reported edge when present, otherwise its middle leg. Remaining delays of 75, 150, 225 and 300 ticks correspond to costs of 3, 6, 9 and 12. The first different link may still use a similar crossing. The experimental second pass delays up to four links of the same type within 0.8 units of takeoff and 1.2 of landing. These thresholds are hypotheses. Candidates are the first distinct paths found, preferring the normal single penalty. No game settings or bot memory are changed.
* A retained edge has a graph alternative but remains preferred through the sweep. An only route has no alternate under the tested limits. A distinct candidate may still fail in physics. Check travel time, actual displacement, landing success and new stalls in fresh telemetry before promoting a change.
* With `--checks`, the runner also executes the log tests and standalone crossing, journey and director checks serially. The crossing fixture uses simulated decks. The viewer replays recorded positions and does not simulate new stick inputs.

## Train gap steering

After generating the example above, run this from the repository root.

```powershell
python -B port/tools/botsim/train_movement.py --map $map --scenario "$out/scenario.json" --out "$root/botsim-lab/training/example"
```

Use an unscripted slot 0 gap jump. The trainer measures the flight, injects side pushes in both directions and compares three steering policies with the original controller. A candidate must rescue at least one arrival, preserve every successful arrival across all actors, avoid new falls and add at most three ticks in total to previously successful runs. Faster runs cannot cancel delays elsewhere.

Only the best qualifying candidate runs against ten separate checks covering different push timings and strengths, surveyed height bounds and air acceleration. It must pass the same rule again. The trainer never changes gameplay. The checks exercise one scenario under simulated conditions and do not establish performance across maps.

Open index.html to inspect paired replays. The mint line shows the original trajectory. decision.json records the scenario, scores and outcomes. A null policy means rejection. Candidate numbers start at zero.
Use --lock with a previous decision.json and a different output directory to evaluate the accepted policy alone on another scenario. The same discovery and validation rules apply.

## Train across the multiplayer map set

```powershell
$root = "$env:LOCALAPPDATA/halo3"
$out = "$root/botsim-lab/atlas/timed"
python -B port/tools/botsim/train_atlas.py --maps "$root/bot_maps" --out $out
```

The serial runner selects one compatible survey per map by builder and connected gap count. A missing stock map makes the command fail. Each map uses the longest eligible gap for discovery, reserves the next independent gap used in the earlier inset experiment, then measures transfer on a separate directed gap. The timed controller estimates the remaining flight time from launch speed, height difference and gravity. It changes the requested stick direction and magnitude only.

Read summary.csv for coverage. Timed rescues and losses compare timed steering against control on the transfer gap across 11 conditions. Edge rescues use ten separate conditions on the training gap. Only a discovery winner passing that second check enters profiles.json. Results describe sampled crossings under the survey physics model. atlas.json includes the per-case outcomes and skipped caches. The numbered folders contain validation decisions and paired replays for candidates.

To replay an accepted profile, pass --profiles "$out/profiles.json" to scenario.py with --map and --route matching the summary row's survey and training edge. Only slot zero receives the settings. Stale surveys, reversed directions and route changes are rejected. The game does not load these profiles.

## Exhaustive crossing sweep

```powershell
$root = "$env:LOCALAPPDATA/halo3"
python -B port/tools/botsim/sweep.py --maps "$root/bot_maps" --out "$root/botsim-lab/atlas/all"
```

This runs one small native controller process per distinct map, graph and floor hash. It enumerates every active directed neighbour pair, including ordinary walks. Multiple layouts can contain identical geometry. Counts are survey-link instances. coverage.json records exact identities, duplicate and incompatible files, and conditions. summary.csv aggregates by map. Profiles are for offline scenario.py --profiles only.

Each per-survey CSV is headerless. Columns are source, destination, kind (0 walk, 1 hop, 2 climb, 3 drop, 4 gap), origin (0 surveyed, 1 nearby support, 2 airborne recovery), then outcomes in coverage.json test order. Walking uses only the first three conditions and control steering. Other rows contain blocks of ten for control then predictive steering. Gaps use control, adaptive inset, predictive, then combined. Positive values count ticks through arrival, zero is timeout, -2 through -8 indicate invalidation, falling below, deadline, stall, exhausted retries, entry stall or occupied landing. -9 requires engine simulation. Recovery starts are diagnostic only.

Discovery uses rest and opposite sideways starting velocities of 1 wu/s. The chosen candidate must then pass different gravity (3.4 and 4.9), air acceleration (2.4 and 3.6), speed (1.95 and 2.55) and a landing occupied for 12 ticks. Each stage requires a rescue, no lost successes or new falls and at most three extra ticks across previous successes. There is no second choice after validation. The batch integrator uses four substeps per tick and survey midpoint heights. It models the occupancy signal, not peer collision. Standard walks use direct steering without the full live route follower. A failure flags a probe for investigation and does not establish an impossible link.

## Missing jumps and doorway approaches

An air steering profile can only improve a link that already exists. To look for missing jumps, use the host's own continuous on-foot traces. The generator requires matching launches and landings in two or more separate matches, an unsupported span, two nearby live waypoints, a broad landing patch and twelve successful local movement trials. Review the output against the survey before updating `mp_bots_gap_examples.inl`. Only the aggregate endpoints and survey key are compiled. The game installs the directed links on a matching map, graph and floor, and strips them when saving. Look for `botsim GAP` at load and verify actual jumps and arrivals separately. A crossing start alone can be an inherited airborne approach.

```powershell
$root = "$env:LOCALAPPDATA/halo3"
$lab = "$root/botsim-lab"
$map = "$lab/atlas/bundled/map520_72e565f8.bin"
python -B port/tools/botsim/learn_gaps.py --surveys "$lab/atlas/bundled" --recordings "$root/bot_training" --out "$lab/examples.inl"
python -B port/tools/botsim/blackout_door.py --map "$map" --recordings "$root/bot_training" --out "$lab/door"
python -B port/tools/botsim/scenario.py --map "$map" --scenario "$lab/door/after/scenario.json" --repeat --expect arrived --out "$lab/replay"
```

The doorway comparison holds the controller, goal and physical start constant. It compares routes with and without the example links and their approach costs. The saved after replay includes the original graph's path in green. To sample real approach states, add `--frames <capture.frames> --ticks <start> <end>` to the comparison. It uses the first grounded position and horizontal velocity from each approach, separated by at least 45 ticks outside the sample. It resets intent, chooses a nearby waypoint, fixes the goal to the doorway and excludes combat. The samples may come from the same games that supplied the demonstrations.

The original survey merges part of the railing with the floor. The report keeps the default midpoint result, the lower-bound result and a third run with three deck heights estimated from grounded samples. Only the simulator's physics uses these estimates. They must fall within the survey bounds and match the floor hash. The railings are approximate boxes. None of these runs evaluates raw engine collision, aiming, combat decisions or a live Oddball challenge.
