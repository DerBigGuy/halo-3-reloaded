# Bot reasoning experiment

Set HALO3_BOT_BRAIN in the game process environment before launch. The setting is read once. This is a development experiment. No setting, 0 or invalid input keeps the existing policy. 1 evaluates shadow bids. 2 activates the new on-foot policy. Scripted journey tests and vehicle control retain their existing decisions.

## What changes

In active mode the goal, tactical method and current movement intent have separate lifetimes. A player keeps their strategy across a change of unit on the same side. Their tactical target and movement commitments must be revalidated. Round, team and player identity changes clear the strategic context. Role and threat changes, a new score, carrying an objective or entering the final 15 seconds can prompt a review. A routine strategy change normally takes 20 to 40 seconds, depending on patience.

The method uses the current task or existing between-fights plan. Progress, a different target, team availability and route failures can trigger earlier review than the normal 8 to 16 seconds. A short fight pauses the method's review clock for up to eight seconds. An objective change can still supersede a paused method. The method influences route weights and candidate scores. The immediate layer continues to generate ordinary inputs.

The local recorder stores goal, method, review reason and pause status in bits 16–28 of the existing state word. Older frames leave these bits clear. The incident viewer shows these fields alongside movement and weapon inputs. The horizon event in brain_trace.py gives a change history between incidents. A resume means the movement interruption ended. Compare the method and actual intent before and after to determine whether the same plan continued.

* The shared tick snapshots the previous bot messages. Only living bot teammates with matching unit and side can exchange requests. The snapshot expires after three ticks. A human teammate is never assumed to have accepted an invitation.
* Each bot compares an objective suggestion against its own task using travel distance, urgency of the role, personality and claims. A declined assignment is temporarily penalised at the next team allocation. An offer changing does not itself clear a bot's route in active mode.
* A pressured player can request one helper. The recipient checks combat, ammunition, safety, route and duty, then offers movement to the caller as an intent. A higher priority can veto it. The caller only gets an incoming-support adjustment when the helper has closed distance and is nearby. Approach expires after 120 ticks or 45 ticks without progress. Arrival means proximity, not proof of a clear shot.
* Bots approaching the same objective can prefer less crowded routes. The secondary player yields the direct lane by increasing a soft route cost. This does not guarantee a second path.
* A vulnerable armed bot weighs estimated travel to cover against a short exposure window. A weak opponent, favourable odds or approaching support can make a trade more attractive. The numbers are tuning heuristics, not calibrated survival probabilities.
* The existing intent arbiter still selects movement. Aim, weapon inputs and other physical actions remain under the existing controllers. No simulation state is written.

## Reading results

The advice event uses a bit mask. 1 adopts the proposed task. 2 keeps the bot’s task and prefers a wider route. 4 favours convergence. 8 adds 0.55 to the objective bid for a nearby urgent suggestion. Zero means no part was retained. These are preferences, not proof that a different route existed or that an objective won. A partial response leaves the suggested job available to others.

After a refusal, a caller avoids that particular unit for 150 ticks and can approach someone else after three ticks. A referral suggests an available teammate. The caller checks the candidate again before asking. Twelve ticks of lost contact are tolerated during a request. The handoff event reports an overlapping guard or escort already executing the same duty nearby. It ends if coverage disappears. It does not summon a replacement from elsewhere.

Use the existing bot play log or simulator output. Run `python -B port/tools/botsim/brain_trace.py path/to/play.log --bots 2 5` to read the selected speakers in tick order. Omit the filter for the full team. Slots can be reused across lives. Read death and spawn events in the source log when checking a particular exchange.

Shadow compares adjusted cover, combat and support bids on the current observations. It does not run another game, reassign tasks, reroute players or predict future motion. A shadow top bid is before the final stride lock. Only an active run can establish the resulting movement. Compare against legacy using the same map, mode, teams and difficulty.

## Checks before promotion

1. CTF with both flags out. Check that the last escort can refuse help, somebody still hunts and relief releases a defender.
2. Assault with a live bomb. Check that urgent disarms survive requests and compare actual disarm attempts and time on site.
3. Hill and Oddball. Check approach diversity, scoring time and delayed or abandoned pushes.
4. Team Slayer and free-for-all. Verify request lifetimes and zero cross-side assistance, including deaths and respawns.
5. Compare deaths during cover runs, successful escapes, fight outcomes, stalling and objective progress. Inspect actual input and movement frames before drawing conclusions from a priority change.

There is no speech synthesis, free-form dialogue or general multi-step negotiation in this pass. Messages are fixed-size local records. The illustrative HTML scenarios are not engine traces.
