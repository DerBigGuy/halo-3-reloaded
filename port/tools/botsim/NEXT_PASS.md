# Bot systems pass, 16 December 2026

Implementation notes and test plan for beta. Compare against committed AI at `868e655`. Keep unrelated local session changes separate.

## Current implementation

### Follow-up after the Narrows playtest

The standalone bot_crossing test uses the measured hop with simulated decks. It checks takeoff rejection, one-time cursor advancement, truncated routes, return trips, repeated false arrivals and intentional holds. In logs, compare crossland with crossadv (consumed leg), crossblock (prevented retry), crossfalse (repeated arrival without movement) and navstall (failed displacement check). A goal change can legitimately discard a landing before route advancement.

Use the local recording as a regression baseline. On Narrows, the 709 to 31 hop ends at (-1.33, 25.56, 60.90), roughly two units short of the waypoint centre. Player 4 started it on 389 consecutive ticks from tick 3208. Player 3 repeated it for 252 ticks. A successful run should advance beyond the landing, continue to the reported target and avoid consecutive restarts. Check both a final hop and one with another waypoint after it. An approach temporarily blocked by a teammate should remain usable after they leave.

The local log analyser now counts repeated starts even without a stuck event. Compare logs from the same layout and mode. A run of two starts is a diagnostic lead. Check displacement alongside it. The analyser also reports the tactical openings selected during room choice. These are choices, not proof that a tactic succeeded.

* The simulator's `--ab 8388608` disables new match memory, opening scores and concealed approach preferences on odd player slots. Both groups retain the same traversal fixes and Oddball movement rules. Rotate sides and slots before drawing conclusions.
* `opening` records tactic and room (1 flank, 2 intercept, 3 ambush, 4 contain). `approach` records first waypoint and destination on a changed approach. Its paired `pressure` gives the first room and weighted exposure cost in hundredths. Focus reason 7 keeps moving past an incidental rival on the way to the ball.
* In a controlled test move activity between two entrances halfway through a match. Preserve the bot's information boundary. Compare approach choices before and after the shift, whether the bot still reaches its task, and the time taken for the old route to regain favour. Check that an unrelated FFA bot receives no information from the observer.
* `port/tools/tests/bot_journey.cpp` exercises the production memory and route policy against a small directed map. It uses no game libraries. Gameplay timing, path execution and human perception still need match testing.

The first integrated pass adds surface support and braking, directed crossing state, temporary obstacle costs, route estimates, goal revalidation, team claims, position preferences and local event tracing. It uses the existing map format. Room distances estimate detours. They do not guarantee a path under a particular player's movement traits. The proposed paired gameplay comparisons and human assessment are still pending.

Run `python -B port/tools/botsim/travel.py path/to/game.log` on a new local botsim or play log. Older logs lack these events. Uploaded summary counters are unchanged. Run `python -B port/tools/botsim/test_travel.py` for parser fixtures.

| Local events | Interpretation |
| --- | --- |
| layers, steer, stick | Loaded surface and room flags, intent and movement branch, then final stick percentages on branch or intent changes |
| travelstart, travelwhy | Directed waypoint pair, then intent and pacing flag. A negative waypoint means no mapped leg |
| travelgain, traveltime, travelcut, traveldeath | Elapsed ticks and additional triggers. Gain means grounded progress toward the recorded target, not necessarily arrival. A timeout is five seconds |
| crossstart, crossfloor | Directed waypoints and source/destination rectangles when committing |
| crossland, crossfail | Movement kind and elapsed ticks on arrival, or failure reason (1 below landing, 2 timeout). A changed route, invalidation or death can leave a start unmatched |
| intpause, intresume, intdrop, coachpass | Interrupted goals, resumed goals, reasons for dropping them and unaccepted assignments |

Use a separate log per match for waypoint comparisons. A fall can end a life before a crossing failure is observed. Do not calculate a success rate from closed crossings alone.

## What a player should see

A bot taking the upper route recognises the ramp below the bridge as a different floor. It lines up for the crossing, lets a teammate clear the landing, and takes another way if the landing stays blocked. If a fight interrupts the trip, the bot checks whether the original goal still matters. An escort can cover the far entrance while the carrier advances. A cautious bot and an impatient one can choose different routes and both finish the job.

## Evidence and first assignment

Codex owns measurement and integration. The 16 December sample covers 148 opt-in host summaries, 11 hosts and 337,690 live bot seconds across mixed builds. These are leads for investigation. No matched post-pass result yet.

| Observed | Meaning in the current code | Next check |
| --- | --- | --- |
| 11,165 recovery triggers | Pacing or insufficient displacement can trigger recovery repeatedly | Time lost per moving minute, repeat attempts and eventual progress |
| 74 of 140 inferred falls on Blackout | Death heuristic using last ground and vertical displacement | Review departure, intended landing and last steering change across maps |
| 100 of 129 noRoute events in one Foundry game | A throttled objective fallback with a remaining gap | Check layout, target volume and reachable edge before generalising |
| 60,857 of 120,797 advice seconds | Coach intent won recently | Separate rejection, interruption, travel, useful holding and completion |
| 904 of 2,552 support seconds close to carrier | Straight-line distance within ten units | Check same-floor access, covered approaches and carrier progress |

First use existing recordings to estimate pauses, reversals and falls. Check field availability per build. Mark unknown causes unknown. For new local diagnostics join unit life, intent, goal revision, directed crossing and tick. Record transitions only. Group retries on the same failed crossing until confirmed forward progress, abandonment, death or expiry. Retain both episode and trigger totals. Separate deliberate holds, waiting for transport, collisions, combat displacement and missing geometry. Track attempted travel time and censored episodes. Keep raw traces local and bounded. Preserve opt-in collection and existing schemas.

Trace the winning intent, subsequent overrides and final movement request together from the first measurement build. Movement may change the route to the same goal. It reports blockage, elapsed time and confidence to intent. Only intent may abandon or replace the goal. Safety checks may always stop an unsafe step.

## Systems and implementation order

### 1. Make the existing 3D map usable from decision to landing

Neon owns the spatial design. The survey already samples multiple floors per column, derives moves from player physics and preserves directional links. The surface merges walkable cells into rectangles and portals. The graph plans long trips, the funnel cuts walkable corners, places group rooms and the spatial layer learns crossings. Check which of those layers were actually loaded before attributing failures to steering.

* Expose one bounded route estimate to intent and movement. Include floor and region, next directed transition, expected travel time, clearance, exposure based on legitimate knowledge, and confidence. Distinguish missing evidence from impossibility. Estimate shortlisted goals on existing decision ticks. Reuse the selected route.
* Track entry, commitment and exit for walks, jumps, drops, lifts and moving platforms. Confirm arrival on the intended surface. Never smooth through a required transition. Invalidate on topology, physics or platform changes. Retain the existing fallback for maps without surfaces.
* Compare progress along the corridor with expected progress. Try local correction, then a different approach, then a new route. Feed confirmed trouble into the existing directional delay with decay. Exclude deliberate pauses and external displacement. Preserve the only exit. If failures are diffuse, investigate steering before increasing route penalties.

Before tuning, agree on the same transition identifier for routing, trace and goal review (map revision, source surface, destination surface, movement kind and direction). Record loaded layers and fallback reason. If historical recordings lack this information, establish it on the next capture.

Neon's audit suggests three experiments. The summaries cannot establish these causes.

1. Compare the current waypoint proximity test with actual surface support under the projected foot position. Trace the final edge check during cornering and dodges. Allow intentional takeoffs. Test narrow bridges as well as wide decks so extra clearance does not erase a legal path.
2. In Infection, compare straight-line target choice with reachable approach time under the current player's movement traits. Check both directions of a one-way drop. A shared connected component alone cannot prove a return path. Keep a useful containment position when the target cannot be reached.
3. Temporarily mark obstructed passages for both the graph and local surface planner. Reopen on clearance or expiry. Verify a parked vehicle or moved object cannot permanently disconnect the map or block an entire room.

### 2. Give decisions a lifetime

Fable owns intent and team design. Keep the existing intent arbiter, enemy picture, cover choices, Director and role logic. Trace the winning intent through later movement overrides before changing priorities.

* Carry goal identity, assumptions, success and abort conditions, and review tick across brief interruptions. Resume only after checking objective ownership, route validity, threat age and remaining time. Clear on respawn. Immediate danger always permits interruption.
* Compare committing, holding and withdrawing to reachable cover using perceived danger, shields, effective range, support and a way out. Keep this independently testable. Check encounter rate and objective pressure alongside survival to catch passivity.
* Give existing roles short claims with an expiry and a reason for declining. Release on death, infeasibility or objective change. Fill uncovered approaches using permitted team reports and private observations within their existing boundaries. Measure duplicate coverage, timely trades and carrier progress along a viable route. Score intentional flank coverage even before contact.

### 3. Make personality visible in choices

Use existing personas to break close decisions by route risk, patience, preferred range and willingness to support. Keep movement competence and evidence rules common. Compare repeated choices under matched opportunities. Blind reviewers should distinguish styles without seeing names. Reject changes that primarily separate bots by skill or inactivity.

## Verification and release decisions

1. Establish a baseline by build, map, layout, variant, host, team size and bot count. Report sample sizes and outliers separately. Withhold comparisons with no overlap. Review a sample of apparent failures against recordings. Use baseline variability to set minimum paired run counts, meaningful improvement and tolerable regression margins before testing candidates.
2. Exercise stacked floors, ramps, narrow doors, an occupied landing, a one-way drop, lift queues, moving decks, unreachable objective centres, interrupted escorts and an old map without surface data. Include vehicle boarding and dismounting, solo search, team objectives and human teammates.
3. Compare one change at a time in paired runs on a suitable test machine. Require lower lost travel time and fewer repeat failures without sacrificing arrivals, coverage, encounter rate or objective progress. Check tail delays as well as averages. Revert improvements confined to one layout or one host. Review representative successes and failures with human testers.
4. Use bounded deterministic work and stable tie breaks. Drive bots through normal player inputs only. Preserve simulation, network and Theater behaviour. No map-specific patches or new persistent map format without evidence. Before a PR, compile affected targets and verify in game on an authorised stable machine.

Combined test: interrupt an escort mid-crossing, block the landing and change objective ownership before combat ends. Expect one reassessment, release of the stale claim, no return to the obsolete goal and no repeated reversals.
