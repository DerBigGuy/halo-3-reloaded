// Pure policy shared by the planner and the standalone navigation checks.
// All distances and observations come from the deciding bot's own picture.
static float journey_pressure(float live, float learned, bool endpoint, bool urgent, bool carrying)
{
    // A recent sighting can already be present in both signals. Retain the
    // stronger one. Never charge an approach penalty for the destination.
    float history = endpoint ? 0.0f : learned * (urgent ? 0.12f : carrying ? 1.0f : 0.75f);
    return live > history ? live : history;
}

// Sight from the last reported destination is only a geometric possibility.
// It can favour an unseen approach but never creates an enemy observation.
static float journey_approach(float pressure, unsigned char sight, bool pursuit, bool endpoint, bool urgent)
{
    if (!pursuit || endpoint || urgent)
        return pressure;
    float exposure = (float)sight * (0.55f / 255.0f);
    return pressure > exposure ? pressure : exposure;
}

static bool journey_pass_contact(const real_point3d &pos, const real_point3d &goal,
    const real_point3d &contact, bool hit_by_contact, bool immediate)
{
    if (hit_by_contact || immediate)
        return false;
    // A visible rival between the bot and the ball can physically deny access.
    // Keep pressure on the holder when a rival is off to the side or behind.
    float x = goal.x - pos.x, y = goal.y - pos.y, z = goal.z - pos.z;
    float length2 = x*x + y*y + z*z;
    if (length2 < 0.25f)
        return false;
    float along = ((contact.x-pos.x)*x + (contact.y-pos.y)*y + (contact.z-pos.z)*z) / length2;
    if (along < 0.0f || along > 1.0f)
        return true;
    real_point3d closest = {pos.x + along*x, pos.y + along*y, pos.z + along*z};
    return vec_dist_sq(closest, contact) > 1.5f * 1.5f;
}

// On the last strides of a planned jump, only the immediate flight
// and touchdown can be obstructed. Seeing the quarry farther along the
// route is a reason to continue. Close or dangerous threats still win.
static bool journey_runup_clear(const real_point3d &pos, const real_point3d &land,
    const real_point3d &contact, float distance, float danger)
{
    return distance > 3.25f && danger < 2.4f && vec_dist_sq(contact, land) > 1.5f*1.5f &&
        journey_pass_contact(pos, land, contact, false, false);
}

// ---- Staying after a ball holder who has settled somewhere ----
// Fed only with reports this bot is allowed to have (seen, called out by its
// own side, or the waypoint on the HUD). It never asks where anyone is, and
// knows nothing of what other bots are doing. It outlives the bot's own death:
// a player remembers which corner the ball is being held in.
struct s_journey_pursuit {
    long unit;            // the holder's current life
    long last;            // tick of the newest report used
    long held;            // ticks of reports that had them around the anchor
    real_point3d anchor, aim;
    bool has_aim, pressing, noted;
    long press_tick;
};
static s_journey_pursuit g_journey_pursuit[16];

static void journey_observe(s_journey_pursuit &s, long unit, const real_point3d &pos, long tick, bool precise)
{
    if (s.unit != unit || tick + 120 < s.last) {
        s = {};
        s.unit = unit;
    }
    if (tick <= s.last)
        return; // the same report again is not new evidence
    float x = pos.x - s.anchor.x, y = pos.y - s.anchor.y, z = pos.z - s.anchor.z;
    float flat2 = x*x + y*y;
    if (!s.last) {
        if (!precise)
            return;
        s.anchor = pos;
        s.last = tick;
        return;
    }
    // Sounds and tracker dots do not give a floor, so their height says nothing.
    bool near_anchor = flat2 < 4.0f * 4.0f && (!precise || (z < 2.0f && z > -2.0f));
    bool gone = flat2 > 10.0f * 10.0f || (precise && (z > 4.0f || z < -4.0f));
    // A long silence proves little about the time in between.
    long credit = tick - s.last < 45 ? tick - s.last : 45;
    s.last = tick;
    if (near_anchor) {
        s.held = s.held + credit < 450 ? s.held + credit : 450;
        return;
    }
    // Stepping out to hit somebody is not leaving. Walking off is.
    s.held = gone ? 0 : s.held - 4 * credit;
    if (s.held <= 0) {
        s.held = 0;
        s.noted = false;
        if (precise)
            s.anchor = pos;
    }
}

// 0: an ordinary hunt. 1: they have sat there long enough that nothing but an
// emergency should come first. Objective players and bold ones get there sooner.
static float journey_drive(const s_journey_pursuit &s, long unit, long now, float objective, float bold)
{
    if (!s.last || s.unit != unit || now < s.last || now - s.last > 600)
        return 0.0f;
    float start = 150.0f * (1.0f - 0.30f * objective - 0.15f * bold);
    float drive = ((float)s.held - start) / 240.0f;
    return drive < 0.0f ? 0.0f : drive > 1.0f ? 1.0f : drive;
}

// Small shuffles in a corner should not keep moving the end of a long route.
static real_point3d journey_aim(s_journey_pursuit &s, const real_point3d &report, float distance)
{
    float z = report.z - s.aim.z;
    if (!s.has_aim || distance < 6.0f || z > 0.6f || z < -0.6f || vec_dist_sq(s.aim, report) > 1.25f * 1.25f) {
        s.aim = report;
        s.has_aim = true;
    }
    return s.aim;
}

// Keep going for the holder, shooting on the way, instead of turning to duel a
// rival? Never with the bot low, in an emergency, or with the rival on top of it.
static bool journey_press(s_journey_pursuit &s, float drive, long now, float distance, float vitality,
    bool hit, bool blocking, bool emergency, float bold)
{
    float room = blocking ? 8.0f : hit ? 8.0f - 2.0f * drive : 5.5f;
    float least = (hit ? 0.55f : 0.35f) - 0.12f * bold;
    room -= bold;
    if (s.pressing) {
        room -= 1.0f; // hysteresis: no dithering at the edge
        least -= 0.10f;
    }
    if (room < 4.5f)
        room = 4.5f;
    bool press = drive > 0.15f && !emergency && distance > room && vitality > least;
    // Having turned to fight, see that through for a moment first.
    if (press && !s.pressing && s.press_tick && now >= s.press_tick && now - s.press_tick < 45)
        return false;
    if (press != s.pressing) {
        s.pressing = press;
        s.press_tick = press ? 0 : now;
    }
    return press;
}
