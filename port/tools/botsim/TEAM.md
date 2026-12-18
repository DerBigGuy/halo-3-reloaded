# Team decisions in objective games

The host reviews each team every six game ticks. CTF and Assault share a single set of assignments. A human occupying a return or disarm area removes the need for a bot to stand there. A human approaching a pickup can claim it briefly. The policy never directs a human and leaves player-issued orders and actual carriers in control.

The team sees allies, shared reports, permitted markers and objective rules. It estimates strength from arrival times, equipment, health, recent fights and movement. The score is a heuristic, not a calibrated chance of winning. A recent fight can open a push or call for help. A depleted attack may stage briefly for respawns. A moving pair can survive a short flag throw, but the next life of the same player gets a fresh assignment. Guards, screens and flankers choose nearby mapped posts with sight lines and distinct approaches where possible.

KOTH, Territories, team Oddball and VIP use the same roster to limit how many bots take a particular job. They retain their own mode logic. FFA has no shared assignments.

## Repeat the decision checks

Run from the repository root with Python 3 and Clang. These commands use a standalone C++ fixture and existing logs. They do not launch the game.

```powershell
$policy = Join-Path $env:TEMP bot_team.exe
clang++ -std=c++17 -fms-extensions -Wall -Wextra -Werror -Wno-unused-function port/tools/tests/bot_team.cpp -o $policy
& $policy
python -B -m unittest discover -s port/tools/botsim -p 'test_team_replay.py'
python -B port/tools/botsim/team_replay.py --observed play.log
python -B port/tools/botsim/team_replay.py --policy $policy --focus 2970 play.log
```

The fixture runs the production assignment and task binding functions. It checks clocks, role changes, commitment, team sizes, human participation, claims, staging, pressure, private information, support and flight from danger. The controller only asks for ordinary player inputs. It never changes simulation state.

## Read a live recording

Open `director.html` and select a local simulation or playtest log. Use the team or individual view to distinguish shared contacts from personal reports. The Director view shows the actual positions. Hover over a job for its age, subject, travel estimate, strength, intent and recent handoff. Coordinates use world units and times assume 30 ticks per second.

- `DF`, `DP` and `DC` give the frame, live players and dated contacts. The task column reflects the last player action before the snapshot.
- `DT` gives each team's phase, available bots, humans, attacking and defending jobs, helpers, deadline, remaining work, human or reserved coverage, pickup claim, push and regroup. The counts describe assignments. A human may be protecting the base without a bot role.
- `DJ` gives each assigned player's position in the formation, subject, age, estimated travel ticks, relative strength, ticks since progress, handoff cooldown and current intent.

These full snapshots stay in local logs. The existing sampled diagnostics event carries a role number. It cannot reconstruct a full team at every tick.

`--observed` counts one-second snapshots. A settled job is a non-carrier bot assignment at least six ticks old. Acceptance means the previous action had the matching task key. Check movement separately. `nearby_support` counts carrier samples with an assigned partner within 10 world units and at most 2.5 units above or below the carrier. It cannot prove sight or the ability to fire. Compare with `nearby_ally` and `support_in_cover`. `role_changes` includes legitimate handoffs when players die or an item changes hands.

## Replay earlier decisions

`--policy` compares recorded tasks with the policy on frozen positions. Missing information is neutral. Everyone is treated as on foot with equal fitness and temperament, straight-line travel at 10 ticks per unit, no explicit orders, ordinary touch return with a 0.45-unit radius and no inferred return or disarm deadlines. The policy sees only dated team reports and known item locations. Each input second is one decision. The game normally makes five in that time.

- Two-team CTF needs both item records and the team's live roster. Count a stable drop after two seconds of consecutive evidence with at least three eligible bots. One episode can contribute several samples. A count of zero returners can be appropriate if a human is in range.
- `away_recorded_support` and `away_replay_support` require a dedicated support role **and** an escort task when our side has their flag and our own flag is away. Other jobs also use the escort task. A nearby human may already be providing cover.
- `home_pairs` compares consecutive bot samples with both flags home and the same live bot slots. Contact, orders and changes in tactics can still justify a switch.
- For older single-bomb logs that lack the goal owner, supply `--bomb-defence 1` only if team 1 defended that plant. This uses the nearest player sample within half a second. Exclude a match with changing or uncertain goal ownership. Recorded stand tasks alone cannot prove disarm progress.

Replay measures allocation. It does not simulate movement, shooting, enemy reactions, captures or wins. For a full simulation control, `botsim.py --ab 16777216` disables the new team decisions for the entire match. Compare separate runs with the same map, mode, roster and time limit. Mixing different policies on the same side would corrupt role ownership.
