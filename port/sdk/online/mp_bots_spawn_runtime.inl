// Diagnose every start once the active survey is ready, including game
// variant markers. Probe at most one bearing per shared tick. The audit
// only observes. A bot always validates its actual start at its own speed.
#include "mp_bots_spawn.inl"

struct s_spawn_life {
    long unit, born, pause;
    bool done, checked, mapped, departed, stranded;
    int walking;
    int cursor, failures;
    real_point3d initial;
    s_spawn_drive drive;
};
struct s_spawn_audit {
    long scenario, last, locations, cursor;
    unsigned long terrain;
    int total, mapped, connectors, unresolved, invalid, heading, owner, probes;
    bool pending, finished;
    real_point3d origin;
    s_spawn_life lives[16];
};
static s_spawn_audit g_spawn_audit;

static bool spawn_next_marker(s_spawn_audit &audit, real_point3d &out)
{
    if (global_scenario && global_scenario->player_starting_locations.address &&
        audit.locations < global_scenario->player_starting_locations.count) {
        const auto *list = (const s_scenario_player_starting_location *)
            global_scenario->player_starting_locations.address;
        out = list[audit.locations++].position;
        return true;
    }
    const auto *objects = tls_object_header_data();
    if (!objects || !objects->data) return false;
    for (int i = 0; i < 32 && audit.cursor < objects->first_unallocated; ++i) {
        const auto *hdr = (const s_object_header *)((const unsigned char *)objects->data +
            audit.cursor++ * objects->size);
        if (!hdr->identifier || !hdr->datum) continue;
        const auto *obj = (const object_datum *)hdr->datum;
        if (obj->multiplayer_data_offset == NONE) continue;
        const auto *mp = (const s_multiplayer_object_properties *)((const char *)obj +
            obj->multiplayer_properties.offset);
        if (mp->object_type != _multiplayer_object_type_spawn_point) continue;
        out = obj->position;
        return true;
    }
    audit.finished = audit.cursor >= objects->first_unallocated;
    return false;
}

static void spawn_audit_tick(long now, bool restarted)
{
    auto &a = g_spawn_audit;
    if (restarted || now < a.last || a.scenario != g_nav.built_for_scenario ||
        a.terrain != g_map_memory.terrain || !g_surf.ready) {
        a = {};
        a.scenario = g_nav.built_for_scenario;
        a.terrain = g_map_memory.terrain;
    }
    a.last = now;
    a.probes = 0;
    if (a.finished || !bot_tele_on() || !g_surf.ready || !g_phys.read || bot_nav_bake_enabled()) return;
    char line[192];
    if (!a.pending) {
        real_point3d marker;
        if (!spawn_next_marker(a,marker)) {
            if (a.finished) {
                csnzprintf(line,sizeof(line),"botsim SA t=%ld starts=%d mapped=%d paths=%d unresolved=%d invalid=%d\n",
                    now,a.total,a.mapped,a.connectors,a.unresolved,a.invalid);
                bot_tele_out(line);
            }
            return;
        }
        ++a.total;
        a.heading = 0;
        a.pending = spawn_start(marker,a.origin);
        if (!a.pending) ++a.invalid;
        a.owner = a.pending ? spawn_owner(a.origin) : -1;
    }
    s_spawn_exit path = {};
    if (a.pending) {
        const s_motion_tx_phys phys = {g_phys.gravity,g_phys.jump_velocity,g_phys.run_speed,
                                       g_phys.stand_height-g_phys.crouch_height};
        if (spawn_bearing(path,a.origin,spawn_centre(),phys,a.heading++)) {
            if (a.owner >= 0) ++a.mapped;
            else ++a.connectors;
        } else if (a.heading < k_spawn_headings) return;
        else ++a.unresolved;
    }
    if (a.owner < 0 || !path.kind) {
        csnzprintf(line,sizeof(line),"botsim SX t=%ld id=%d x=%ld y=%ld z=%ld valid=%d path=%d to=%d\n",
            now,a.total,(long)(a.origin.x*100),(long)(a.origin.y*100),(long)(a.origin.z*100),
            (int)a.pending,path.kind,path.kind ? path.owner : -1);
        bot_tele_out(line);
    }
    a.pending = false;
}

static void spawn_log(long now, int slot, const char *event, const real_point3d &pos,
    const s_spawn_life &life)
{
    if (!bot_tele_on()) return;
    const auto &path = life.drive.path;
    char line[240];
    csnzprintf(line,sizeof(line),"botsim SE t=%ld p=%d ev=%s life=%ld x=%ld y=%ld z=%ld path=%d to=%d tx=%ld ty=%ld tz=%ld tries=%d\n",
        now,slot,event,now-life.born,(long)(pos.x*100),(long)(pos.y*100),(long)(pos.z*100),
        path.kind,path.kind ? path.owner : -1,(long)(path.land.x*100),(long)(path.land.y*100),
        (long)(path.land.z*100),life.failures);
    bot_tele_out(line);
}

static bool spawn_drive_tick(int slot, long unit, long born, long now, const real_point3d &pos,
    const real_vector3d &velocity, const s_motion_tx_phys &phys, bool grounded,
    bool permitted, bool travel, s_spawn_input &input, real_point3d &target)
{
    auto &life = g_spawn_audit.lives[slot];
    if (life.unit != unit || life.born != born) {
        life = {};
        life.unit = unit;
        life.born = born;
        life.initial = pos;
    }
    // Absence of nav faults is not evidence of leaving the room. Count
    // actual, grounded displacement separately from the controller result.
    if (!life.departed && grounded && permitted && now-born <= 450) {
        if (vec_dist_sq(life.initial,pos) >= 9.0f) {
            life.departed = true;
            spawn_log(now,slot,"depart",pos,life);
        } else if (travel && !life.stranded && ++life.walking >= 150) {
            life.stranded = true;
            spawn_log(now,slot,"stranded",pos,life);
        }
    }
    if (life.done || life.pause > now || !g_surf.ready || !g_phys.read) return false;
    auto &drive = life.drive;
    auto &e = drive.path;
    if (!permitted) {
        if (e.kind) spawn_log(now,slot,"interrupt",pos,life);
        drive = {};
        return false;
    }
    if (!e.kind) {
        if (now-born > 270 || vec_dist_sq(life.initial,pos) > 16.0f) {
            if (life.checked) spawn_log(now,slot,"expired",pos,life);
            life.done = true;
            return false;
        }
        if (!grounded) return false;
        const bool supported = spawn_owner(pos) >= 0;
        if (supported && !life.checked && !life.mapped) {
            life.mapped = true;
            spawn_log(now,slot,"mapped",pos,life);
        }
        // A nearby owner can still leave a player physically fenced in.
        // Reopen the check only for measured non-progress while travelling.
        if (life.mapped && !life.checked && !life.stranded) {
            life.done = life.departed;
            return false;
        }
        if (supported && life.checked && (!life.stranded || life.departed)) {
            spawn_log(now,slot,"rejoined",pos,life);
            life.done = true;
            return false;
        }
        if (!life.checked) {
            spawn_log(now,slot,supported ? "blocked" : "missing",pos,life);
            life.checked = true;
        }
        // At most two new bearings in a tick, even if a whole team spawns
        // together. Active approaches and takeoff safety always run.
        if (!travel || g_spawn_audit.probes >= 2) return false;
        ++g_spawn_audit.probes;
        real_point3d origin;
        if (!spawn_start(pos,origin,true) || !spawn_bearing(e,origin,spawn_centre(),phys,life.cursor)) {
            e = {};
            if (++life.cursor >= k_spawn_headings) {
                life.cursor = 0;
                life.pause = now+24;
                ++life.failures;
                spawn_log(now,slot,"unresolved",pos,life);
            }
            return false;
        }
        drive.began = drive.advanced = now;
        drive.best = 1e30f;
        spawn_log(now,slot,"plan",pos,life);
    }
    if (!travel && !drive.launched && !drive.airborne) {
        drive = {};
        return false;
    }
    int result = spawn_steer(drive,now,pos,velocity,grounded,input);
    if (result == _spawn_arrived) {
        spawn_log(now,slot,"arrived",pos,life);
        life.done = true;
        return false;
    }
    // Recheck the actual takeoff and landing if alignment, forces or
    // scenery have changed. Never commit into an unverified drop.
    if (result == _spawn_driving && drive.launched && drive.launched == now) {
        auto check = e;
        auto from = e.takeoff;
        if (e.kind == _spawn_jump) {
            from.x = pos.x;
            from.y = pos.y;
        }
        if (bot_ray_solid({e.land.x,e.land.y,e.land.z+0.06f},{0,0,g_phys.stand_height},unit,nullptr) ||
            !spawn_arc(check,from,phys,e.kind == _spawn_jump) ||
            vec_dist_sq(check.land,e.land) > 0.16f || spawn_owner(e.land) < 0)
            result = _spawn_retry;
        else spawn_log(now,slot,"launch",pos,life);
    }
    if (result == _spawn_retry) {
        ++life.failures;
        spawn_log(now,slot,"retry",pos,life);
        drive = {};
        life.cursor = (life.cursor+1)%k_spawn_headings;
        life.pause = now+2;
        input = {};
        target = pos;
        return grounded;
    }
    target = drive.aligned ? e.land : e.start;
    return true;
}
