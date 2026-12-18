# Checking multiplayer shots

The PC multiplayer projectile query checks for a player moving onto the tip of a live BR, carbine, sniper or beam rifle round between updates. It requires the tip to be inside a current player collision node and an entry surface on that same node within the last 0.25 world units. The check skips the first sweep, previous impacts, detached player records, newly spawned players, passengers, dead bipeds and teleporter arrivals. Normal forward collision still runs when this check finds nothing.

The distributed host also charges firing error once for a locally queued BR or carbine round. A remote firing event still gets its usual increment. Weapon tags, normal sniper spread, damage and hit volumes are unchanged.

## Community recordings

Full Recording adds an optional BREC chunk for human BR, carbine, sniper and beam rifle fire.
A separate bot navigation and decision chunk may follow. Shot state bit 128 means observation closed
before the outcome window elapsed. Keep those shots separate from misses. See [Telemetry](TELEMETRY.md)
for the event limits, recording link and recovery rules.

In Game Diagnostics, `near_aim_without_credit` requires an identifiable human shot, a linked outcome
with no player damage credit, a visible target and less than one degree of measured error to the
target's chest. The stored value is truncated to tenths, so only 0 through 9 qualify. Missing firing
samples and incomplete observations cannot qualify. Use this screen to select incidents. It does
not establish a hitbox intersection, an unobstructed projectile or a registration fault.
Local trainer recordings can also include it. The summary setting sends no projectile trace. Hosts observe
human shooters and clients observe their own local slot. The setting on the recording machine controls upload.
The existing match metadata identifies the build. No extra identity fields or network messages are required.

Run `python -B port/tools/hit_evidence.py match.rec.gz` for counts or add `--details` for the decoded events.
The same command accepts the last local .rec chunk. Use the other chunks for the original tick input and world samples.
Header byte 43 indicates writer support. An absent tail can mean an old build, no relevant events, size limits
or a storage failure. Never interpret that as zero misses. The 384 KiB buffer keeps earlier events on overflow.
The footer counts rejected writes and displaced tracking slots. A displaced slot can lose several subsequent events.
The uploader retries compression without the extra chunk if necessary. The original file and upload limits apply.

- Group by recording, player slot, firing tick, signed 16-bit shot number and salted projectile handle.
  A queue event has no assigned shot number. Correlate by weapon, barrel, slot and time only as supporting evidence.
  Queue acceptance describes the barrel decision after inventory validation. Earlier rejections are outside this hook.
- Compare pre-cone aim, targeting, firing error, cone, spread and placed ray with actual sweep endpoints.
  Current motion is the recorder's display setting. A host cannot infer what a guest saw from that value.
  Context is the existing once-per-tick chest estimate. It can arrive after launch or be absent.
- Candidate events describe biped model tests after the broad phase, including misses, recovered entries and
  contacts losing to an earlier fraction. A candidate can still lose to later cover. The final step records the
  selected contact. An absent candidate does not establish a broad-phase fault.
- Compare shield and body changes with credited hits from the game's separate shot tracker. The resolution tick
  is the firing tick. Flags use the type 5 shot bits. Removal, vehicles, penetration, end-of-round closure and
  predictions can produce disagreements. The reader reports these for review, never as proof of lost damage.
- The upload is a simulation trace. It does not capture rendered frames, packets or a client's physical input device.
  For paired host and client evidence keep the two timebases separate. A recording does not guarantee its peer uploaded.

Run `python -B port/tools/tests/hit_evidence.py` for the CPU-only writer, gzip fallback and decoder checks.

## Capturing a short playtest

1. Set the process environment variable `HALO3_HITREG_TRACE=1` before starting the updated game. Capture its standard error. Tracing is off by default and writes a line for each step of each supported projectile, including bot fire.
2. Host a match with a stationary and a moving opponent. Try individual BR bursts, then scoped and unscoped sniper shots. Include a target behind solid cover. Keep one clip of a suspicious shot with its approximate time.
3. Above 30 FPS, compare **Settings → Display → Multiplayer Motion → Smooth** and **Current Tick**. Current Tick displays the latest published poses in live multiplayer and can make movement look less smooth. It leaves the simulation, camera input, campaign and film viewing unchanged.
4. Run the reader from the source root. Omit `--user 0` to include every shooter. Disable the trace for regular play.

```text
python -B port/tools/hitreg.py match.log --user 0 --details
```

## Reading the evidence

- Match a launch to its step and damage records by projectile and shot. A hosted request can precede creation. The reader pairs a nearby request by weapon, owner and barrel when available.
- `aim` is the direction before the barrel's random cone. `ray` is the final placement direction. `velocity` and the step endpoints show the travel path. Step end is the requested destination. The fraction places the contact between start and end.
- `continuing=1` means the round was eligible for the added check. A fraction of zero alone does not identify which collision test won.
- The reader groups results per launched projectile. A penetrating round can touch several objects. Inspect the individual damage lines for each target. A missing damage event, target removal, unchanged raw vitality or an incomplete recording each needs separate review. Prediction alone cannot confirm host damage.
- Compare a suspicious case against the host log and the firing frame. An aim sample from a later tick can have a different direction. A centre-screen reticle cannot establish the final projectile ray.

The offline checks in `port/tools/tests/hit_registration.cpp` use translated test shapes. The shot observer fixture feeds the production firing, early damage, delayed damage and closure routines with controlled player and visibility inputs. The trace reader and display setting have independent fixtures. The Windows commands are in `.github/workflows/beta-regression.yml`.
