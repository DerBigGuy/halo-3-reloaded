// Local playtest data only. No simulation writes or additional scene queries.
// Layout shared with tools/botsim/recorder.py. Fixed-width records survive a truncated tail.
struct s_record_frame {
    int epoch, map, engine, layout, terrain, tick, slot, unit, reasons, bookmark;
    int intent, task, plan, focus, branch, mode, state, buttons, from, step, cursor, length;
    int phase, kind, src, dst, place, human, candidate_count, event_from, event_to, route_state;
    real_point3d pos, velocity, goal, target, takeoff, landing, human_pos;
    real_vector3d ground_normal, obstacle_normal;
    real_point3d obstacle;
    float forward, left, yaw, pitch, shield, threat;
    short route[12];
    struct s_option { int kind; float base, leaning, utility; } options[13];
    float speed_trait, gravity_trait;
    // BOTFR002 appends the view at sensing time and the bot's private evidence.
    // Never look up the real position of a player to populate these slots.
    real_point3d eye;
    float view_yaw, view_pitch;
    struct s_contact { real_point3d pos; unsigned short age; unsigned char how, reserved; } contacts[16];
    float gravity, jump_velocity, run_speed, tuck_height, approach_x, approach_y;
};
static_assert(sizeof(s_record_frame)==812, "update the local recorder decoder");

struct s_record_history {
    s_record_frame ring[91];
    int next, count, until, last_auto, last_control, last_written, last_tick, unit, epoch;
    bool active;
};
static s_record_history g_record_history[16];
static s_record_frame g_record_current[16];
static int g_record_mark, g_record_mark_tick=-1, g_record_key=8;
static unsigned g_record_presses;
static bool g_record_stopped;
static FILE *g_record_file;

static void record_poll(long tick)
{
    static int epoch=-1;
    if (epoch!=g_record_epoch) {
        epoch=g_record_epoch;
        const char *s=getenv("HALO3_BOT_BOOKMARK_F");
        if (s && *s) {
            int key=0;
            while (*s>='0' && *s<='9' && key<=12)
                key=key*10+(*s++-'0');
            if (!*s && key<=12) g_record_key=key;
        }
        g_record_presses=port_input_function_presses(g_record_key);
        g_record_mark_tick=-1;
    }
    unsigned presses=port_input_function_presses(g_record_key);
    if (presses!=g_record_presses) {
        g_record_presses=presses;
        ++g_record_mark;
        g_record_mark_tick=tick;
        char line[96];
        csnzprintf(line,sizeof(line),"botsim MARK t=%ld id=%d epoch=%d\n",tick,g_record_mark,epoch);
        bot_play_log_write(line);
    }
}

static void record_event(long tick,long slot,const char *what,long a,long b)
{
    if (slot<0 || slot>=16 || (what[0]!='c' && what[0]!='n' && what[0]!='t')) return;
    auto &f=g_record_current[slot];
    if (f.tick!=tick || f.epoch!=g_record_epoch) return;
    if (!strcmp(what,"crossfail")) f.reasons|=1;
    else if (!strcmp(what,"crossentry")) f.reasons|=128;
    else if (!strcmp(what,"crossfalse")) f.reasons|=2;
    else if (!strcmp(what,"navstall")) f.reasons|=4;
    else if (!strcmp(what,"travelstart")) f.reasons|=8;
    else if (!strcmp(what,"noroute")) { f.reasons|=64; return; }
    else if (!strcmp(what,"crossstart")) {
        f.state|=128;
        auto &h=g_record_history[slot];
        if (h.count) {
            const auto &prev=h.ring[(h.next+90)%91];
            if (prev.unit==f.unit && prev.epoch==f.epoch && prev.tick+1==tick &&
                (prev.state&128) && prev.event_from==a && prev.event_to==b) f.reasons|=16;
        }
    } else return;
    if (strcmp(what,"crossfail")) { f.event_from=a; f.event_to=b; }
}

static void record_stop(const char *reason)
{
    g_record_stopped=true;
    if (g_record_file) {
        fclose(g_record_file);
        g_record_file=nullptr;
    }
    bot_play_log_write(reason);
}

static bool record_open()
{
    char name[96],path[PORT_STORAGE_PATH];
    csnzprintf(name,sizeof(name),"bot_logs/play_%04d.frames",g_record_number);
    if (!port_storage_data_file(name,path))
        record_stop("botsim FRAMES stopped=resolve_path\n");
    // The game and standalone tests can use different CRTs. Use the same
    // binary append mode as the session log. Never truncate a prior capture.
    else if (!(g_record_file=fopen(path,"ab")))
        record_stop("botsim FRAMES stopped=open_append\n");
    else if (fseek(g_record_file,0,SEEK_END)!=0 || ftell(g_record_file)!=0)
        record_stop("botsim FRAMES stopped=nonempty_or_seek\n");
    else if (fwrite("BOTFR002",1,8,g_record_file)!=8 || fflush(g_record_file)!=0)
        record_stop("botsim FRAMES stopped=header\n");
    else {
        bot_play_log_write("botsim FRAMES ready=1 version=2 bytes=812\n");
        return true;
    }
    return false;
}

static void record_write(const s_record_frame &f)
{
    static int written=0;
    if (g_record_stopped || !g_record_number) return;
    if (!g_record_file && !record_open()) return;
    if (fwrite(&f,sizeof(f),1,g_record_file)!=1)
        record_stop("botsim FRAMES stopped=frame_write\n");
    else if (++written>=(64*1024*1024-8)/(int)sizeof(f))
        record_stop("botsim FRAMES stopped=size_limit\n");
}

template<class Writer>
static void record_push(s_record_history &h,const s_record_frame &f,Writer write)
{
    if (!h.active || h.epoch!=f.epoch || h.unit!=f.unit || f.tick<h.last_tick) {
        bool new_match=!h.active || h.epoch!=f.epoch || f.tick<h.last_tick;
        h.next=h.count=0;
        h.until=h.last_written=h.last_tick=-1;
        h.last_auto=-300;
        if (new_match) h.last_control=-1800;
        h.unit=f.unit;
        h.epoch=f.epoch;
        h.active=true;
    }
    if (h.last_tick==f.tick) return;
    h.last_tick=f.tick;
    h.ring[h.next]=f;
    h.next=(h.next+1)%91;
    if (h.count<91) ++h.count;
    bool automatic=(f.reasons&32) || (f.reasons && f.tick-h.last_auto>=180);
    bool control=(f.state&256) && f.tick-h.last_control>=1800 && f.tick>h.until && !automatic;
    if (control) h.last_control=f.tick;
    if (automatic || f.bookmark || control) {
        if (automatic) h.last_auto=f.tick;
        h.until=f.tick+(control?15:60);
        for (int i=h.count;i>0;--i) {
            const auto &prev=h.ring[(h.next+91-i)%91];
            if (prev.tick>h.last_written && prev.tick>=f.tick-90) {
                write(prev);
                h.last_written=prev.tick;
            }
        }
    } else if (f.tick<=h.until) {
        write(f);
        h.last_written=f.tick;
    }
}
