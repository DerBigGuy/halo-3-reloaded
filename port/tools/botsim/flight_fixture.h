// Offline flight probes. The ballistic model supplies positions and ground contacts.
// Production code owns deck lookup, transition validation and route consumption.
#include <fstream>
#include "floor.inc"
constexpr int NONE=-1;
static int step_failure;
static void tele_event(long,long,const char *name,long,long reason) {
    if (!strcmp(name,"crossfail")) step_failure=(int)reason;
    if (!strcmp(name,"crossentry")) step_failure=5;
}
static bool bot_map_has_link(const s_bot_waypoint &w,int to) {
    return std::find(w.neighbors,w.neighbors+w.neighbor_count,to)!=w.neighbors+w.neighbor_count;
}
#include "mp_bots_crossing.inl"

struct Flight {
    float gravity, jump, run;
    const s_nav_special &edge;
    float seconds,dx,dy;
    real_point3d start;

    real_point3d position(float t) const {
        return {start.x+dx*t,start.y+dy*t,start.z+jump*t-0.5f*gravity*t*t};
    }

    // A descending point must cross an actual cell, independent of the bot's
    // generous arrival radius. Do not invent a precise ramp from its Z bounds.
    int contact(float begin,float end,float &when,int dst,bool exact) const {
        when=end;
        float peak=jump/gravity;
        if (end<=peak) return -1;
        const auto &h=g_surf.h;
        int best=-1;
        // At a bucket boundary a tick can straddle two buckets per axis.
        auto a=position(begin), b=position(end);
        auto bucket=[&](float v,float origin){return (int)floorf((v-origin)/(h.cell*SURF_BUCKET));};
        int x0=std::max(0,bucket(std::min(a.x,b.x),h.x0));
        int y0=std::max(0,bucket(std::min(a.y,b.y),h.y0));
        int x1=std::min(g_surf.bw-1,bucket(std::max(a.x,b.x),h.x0));
        int y1=std::min(g_surf.bh-1,bucket(std::max(a.y,b.y),h.y0));
        for (int y=y0;y<=y1;y++) for (int x=x0;x<=x1;x++) {
            int i=y*g_surf.bw+x;
            for (int k=g_surf.bucket_first[i];k<g_surf.bucket_first[i+1];k++) {
                int id=g_surf.bucket_list[k];
                if (!surf_rect_alive(id)) continue;
                const auto &r=g_surf.rects[id];
                float z=(exact && id==dst)?edge.land.z:(r.zlo+r.zhi)*0.5f;
                float d=jump*jump-2*gravity*(z-edge.takeoff.z);
                if (d<0) continue;
                float t=(jump+sqrtf(d))/gravity;
                if (t<=begin || t>when) continue;
                auto p=position(t);
                float cx=(p.x-h.x0)/h.cell, cy=(p.y-h.y0)/h.cell;
                if (cx>=r.x0 && cx<r.x1+1 && cy>=r.y0 && cy<r.y1+1) {
                    when=t;
                    best=id;
                }
            }
        }
        return best;
    }

    void trial(float speed,float side) {
        const auto &e=edge;
        start=e.takeoff;
        float rise=e.land.z-e.takeoff.z;
        float disc=jump*jump-2*gravity*rise;
        float length=vec_dist_2d(e.land,e.takeoff);
        if (disc<0 || length<0.001f || (jump==0 && rise>=0)) {
            puts("unmodelled 0 -1 -1 0 0 0 0 0 0 0");
            return;
        }
        seconds=(jump+sqrtf(disc))/gravity;
        float x=(e.land.x-e.takeoff.x)/length,y=(e.land.y-e.takeoff.y)/length;
        // Walk from the surveyed cell centre to the lip before free fall.
        int src=surf_find_support(start,0,0.08f,0.08f);
        if (!jump && src>=0) {
            const auto &r=g_surf.rects[src];
            const auto &h=g_surf.h;
            float exitX=h.x0+(x>0?r.x1+1:r.x0)*h.cell;
            float exitY=h.y0+(y>0?r.y1+1:r.y0)*h.cell;
            float lip=std::min(x?(exitX-start.x)/x:1e6f,y?(exitY-start.y)/y:1e6f);
            if (lip<0 || lip>=length) {
                puts("unmodelled 0 -1 -1 0 0 0 0 0 0 0");
                return;
            }
            start.x+=x*lip;
            start.y+=y*lip;
            length-=lip;
        }
        dx=(speed*length*x-side*y)/seconds;
        dy=(speed*length*y+side*x)/seconds;
        float ratio=hypotf(dx,dy)/run;
        if (ratio>1) { dx/=ratio; dy/=ratio; }
        motion_tx_clear(0);
        motion_tx_done_clear(0);
        motion_stall_reset(0,1);
        s_bot_motion motion={};
        const s_motion_tx_phys phys={gravity,jump,run,0.20f};
        motion_tx_track(0,1,100,1,1,e.from,e.to,e.kind,e.takeoff,e.land,true,e.takeoff,true,&phys);
        if (jump>0) motion_tx_note_jump(0,1,100,e.takeoff,&phys);
        const auto tx=*motion_tx_get(0);
        auto emit=[&](const char *status,int tick,int hit,float t){
            auto p=position(t);
            printf("%s %d %d %d %.6f %.6f %.6f %.6f %.6f %.6f %.6f\n",status,tick,tx.dst_rect,hit,
                   t,p.x,p.y,p.z,ratio,start.x,start.y);
        };
        if (tx.src_rect<0 || tx.dst_rect<0) return emit("unsurveyed",0,-1,0);
        if (motion_tx_surface_confirmed(tx,e.takeoff,true)) return emit("early",0,tx.src_rect,0);
        bool exact=speed==1 && side==0 && ratio<=1 &&
            surf_find_support(e.land,0,0.01f,0.01f)==tx.dst_rect;
        const int limit=(int)tx.max_commit_ticks+1;
        for (int tick=1;tick<=limit;tick++) {
            float t;
            int hit=contact((tick-1)/30.f,tick/30.f,t,tx.dst_rect,exact);
            assert(t>(tick-1)/30.f && t<=tick/30.f);
            auto pos=position(t);
            bool abort=false,land=false;
            motion_tx_validate(0,1,100+tick,false,1,1,pos,hit>=0,motion,&abort,&land,&phys);
            if (hit>=0) {
                const auto &r=g_surf.rects[hit];
                if (r.zhi-r.zlo>0.08f && !(exact && hit==tx.dst_rect)) return emit("slope",tick,hit,t);
                bool correct=hit==tx.dst_rect || (r.owner==e.to && fabsf(pos.z-e.land.z)<0.25f);
                if (!land) return emit(correct?"rejected":"missed",tick,hit,t);
                if (!correct) return emit("other_floor",tick,hit,t);
                short route[]={e.from,e.to};
                int idx=1,from=e.from;
                auto consume=[&](){return motion_tx_consume_route(0,1,100+tick,route,2,&idx,&from,e.to,nullptr,nullptr);};
                if (consume()!=_motion_tx_consume_final_dest || from!=-1 || consume()!=_motion_tx_consume_none ||
                    motion_tx_track(0,1,101+tick,1,1,e.from,e.to,e.kind,e.takeoff,e.land,true,pos,true))
                    return emit("handoff",tick,hit,t);
                return emit("advanced",tick,hit,t);
            }
            if (land) return emit("early",tick,-1,t);
            if (abort) return emit(tick>=limit?"timeout":"aborted",tick,-1,t);
            motion_tx_track(0,1,100+tick,1,1,e.from,e.to,e.kind,e.takeoff,e.land,true,pos,false);
        }
        emit("timeout",limit,-1,limit/30.f);
    }
};

// Re-evaluate contact and the route handoff using measured samples, without
// predicting a trajectory. Stop each attempt at the first decisive tick.
static int recorded_cases() {
    int a,b,n;
    while (scanf("%d%d%d",&a,&b,&n)==3) {
        const auto *e=nav_special_find(a,b);
        if (!e || n<2 || n>151 || !bot_map_has_link(g_nav.nodes[a],b)) return 6;
        motion_tx_clear(0);
        motion_tx_done_clear(0);
        motion_stall_reset(0,1);
        s_bot_motion motion={};
        int elapsed=-1;
        const char *status="incomplete";
        for (int i=0;i<n;i++) {
            real_point3d pos;
            float speed,gravity;
            int state,jumped;
            if (scanf("%f%f%f%d%f%f%d",&pos.x,&pos.y,&pos.z,&state,&speed,&gravity,&jumped)!=7) return 6;
            if (elapsed>=0) continue;
            bool landed=false,aborted=false;
            if (i) motion_tx_validate(0,1,100+i,state&4,speed,gravity,pos,state&1,motion,&aborted,&landed);
            if (landed) {
                short nodes[]={e->from,e->to};
                int at=1,from=a;
                int consumed=motion_tx_consume_route(0,1,100+i,nodes,2,&at,&from,b,nullptr,nullptr);
                status=consumed==_motion_tx_consume_final_dest && from==-1 ? "advanced" : "handoff";
                elapsed=i;
            } else if (aborted || (i && !motion_tx_get(0)->phase)) {
                status=aborted?"aborted":"cleared";
                elapsed=i;
            } else {
                motion_tx_track(0,1,100+i,speed,gravity,a,b,e->kind,e->takeoff,e->land,true,pos,state&1);
                if (jumped && (state&1) && (e->kind==1 || e->kind==2 || e->kind==4))
                    motion_tx_note_jump(0,1,100+i,pos);
            }
        }
        printf("%s %d\n",status,elapsed);
    }
    return 0;
}

// Each probe is an independent first approach, never a claim that we restored
// the original transaction, collision scene or another player's actions.
static int approach_cases() {
    int a,b;
    real_point3d p;
    float vx,vy;
    s_motion_tx_phys phys;
    while (scanf("%d%d%f%f%f%f%f%f%f%f%f",&a,&b,&p.x,&p.y,&p.z,&vx,&vy,
                 &phys.gravity,&phys.jump_velocity,&phys.run_speed,&phys.tuck_height)==11) {
        const auto *e=nav_special_find(a,b);
        if (!e || e->kind<1 || e->kind>4 || !bot_map_has_link(g_nav.nodes[a],b)) return 7;
        motion_tx_clear(0);
        motion_tx_done_clear(0);
        motion_tx_track(0,1,99,1,1,a,b,e->kind,e->takeoff,e->land,false,p,true,&phys);
        s_motion_tx_exec out={};
        motion_tx_plan_exec(0,100,e->kind,e->takeoff,e->land,p,vx,vy,true,0,0,phys,&out);
        printf("%s %.5f %.5f %.5f\n",out.backing_up?"Backoff":out.want_jump?"Jump":
            out.committed?"Commit":"Approach",out.aim_target.x,out.aim_target.y,out.aim_target.z);
    }
    return 0;
}

#include "scenario_fixture.h"
static int flight_cases(const char *file,bool recorded,bool approach,bool scenario=false) {
    std::ifstream stream(file,std::ios::binary|std::ios::ate);
    auto size=stream.tellg();
    if (size<40 || size>SURF_MAX_BYTES) return 3;
    std::vector<unsigned char> bytes((size_t)size);
    stream.seekg(0);
    if (!stream.read((char*)bytes.data(),size) ||
        !surf_file_read(bytes.data(),(unsigned)size,g_nav.count) || !g_surf.ready) return 3;
    if (scenario) return scenario_steps();
    if (approach) return approach_cases();
    if (recorded) return recorded_cases();
    float gravity,jump,run,speed,side;
    int from,to;
    if (scanf("%f%f%f",&gravity,&jump,&run)!=3) return 4;
    while (scanf("%d%d%f%f",&from,&to,&speed,&side)==4) {
        auto *e=nav_special_find(from,to);
        if (!e || e->kind<1 || e->kind>4 || !bot_map_has_link(g_nav.nodes[from],to)) return 5;
        Flight f{gravity,e->kind==_nav_special_drop?0.f:jump,run,*e,0,0,0,{}};
        f.trial(speed,side);
    }
    return 0;
}
