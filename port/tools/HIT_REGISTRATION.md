# Checking multiplayer shots

The PC multiplayer projectile query checks for a player moving onto the tip of a live BR, carbine, sniper or beam rifle round between updates. It requires the tip to be inside a current player collision node and an entry surface on that same node within the last 0.25 world units. The check skips the first sweep, previous impacts, detached player records, newly spawned players, passengers, dead bipeds and teleporter arrivals. Normal forward collision still runs when this check finds nothing.

The distributed host also charges firing error once for a locally queued BR or carbine round. A remote firing event still gets its usual increment. Weapon tags, normal sniper spread, damage and hit volumes are unchanged.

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

The offline checks in `port/tools/tests/hit_registration.cpp` use translated test shapes. The trace reader and display setting have independent fixtures. The Windows commands are in `.github/workflows/beta-regression.yml`.
