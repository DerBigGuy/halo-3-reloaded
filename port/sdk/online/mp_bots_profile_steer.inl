static inline float profile_min(float a,float b) { return a<b?a:b; }
static inline float profile_max(float a,float b) { return a>b?a:b; }
// Optional comparison for the offline controller. Only the temporary steering
// target moves. The crossing transaction retains the surveyed landing test.
[[maybe_unused]] static void bot_profile_aim(s_motion_tx &tx, const real_point3d &p, float vx, float vy,
                            float inset, int adaptive, real_point3d &aim)
{
    if (inset>0 && tx.kind==_motion_tx_gap && tx.dst_rect>=0 &&
        tx.dst_rect<g_surf.h.rect_count && surf_rect_alive(tx.dst_rect)) {
        const auto &r=g_surf.rects[tx.dst_rect];
        const auto &h=g_surf.h;
        float dx=tx.land.x-tx.takeoff.x, dy=tx.land.y-tx.takeoff.y;
        float length=(float)sqrt((double)dx*dx+(double)dy*dy);
        if (length>.01f) {
            float nx=-dy/length,ny=dx/length;
            float x0=h.x0+r.x0*h.cell,x1=h.x0+(r.x1+1)*h.cell;
            float y0=h.y0+r.y0*h.cell,y1=h.y0+(r.y1+1)*h.cell;
            float ix=profile_min(inset,(x1-x0)*.5f),iy=profile_min(inset,(y1-y0)*.5f);
            float delta=nx*(clampf(tx.land.x,x0+ix,x1-ix)-tx.land.x)+
                        ny*(clampf(tx.land.y,y0+iy,y1-iy)-tx.land.y);
            // Begin with an interior margin. Ease off if momentum already
            // covers it, to avoid pushing a bot through the opposite edge.
            if (adaptive & 1) {
                float side=(p.x-tx.land.x)*nx+(p.y-tx.land.y)*ny;
                float drift=vx*nx+vy*ny;
                float inward=(side+.30f*drift)*(delta>0?1.f:-1.f);
                delta*=clampf(1.f-inward/.18f,0.f,1.f);
            }
            float x=tx.land.x+delta*nx,y=tx.land.y+delta*ny;
            if (x>=x0 && x<x1 && y>=y0 && y<y1) {
                tx.land.x=x; tx.land.y=y;
                aim=tx.land;
            }
        }
    }
}

static void bot_profile_velocity(const s_motion_tx &tx, const real_point3d &p, float vx, float vy,
                                 long t, const s_motion_tx_phys &phys, float &x, float &y, real_point3d &aim)
{
    // Aim for the required horizontal velocity at the descending
    // intersection with landing height. Keep acceleration in the world.
    if (tx.kind>=_motion_tx_hop && tx.kind<=_motion_tx_gap && tx.jump_tick>0 && phys.gravity>0.f) {
        float v=phys.jump_velocity;
        float disc=v*v-2.f*phys.gravity*(tx.land.z-tx.takeoff.z-(tx.tuck?.8f*phys.tuck_height:0.f));
        if (disc>=0.f) {
            float left=(v+sqrtf(disc))/phys.gravity-(t-tx.jump_tick)/30.f;
            float scale=phys.run_speed*profile_max(.06f,left);
            float dx=tx.land.x-p.x,dy=tx.land.y-p.y;
            scale=profile_max(scale,(float)sqrt((double)dx*dx+(double)dy*dy));
            x=dx/scale;
            y=dy/scale;
            aim=tx.land;
        }
    }
    if (tx.kind==_motion_tx_drop && !tx.jump_tick && p.z>tx.land.z) {
        // Brake horizontal drift on short drops without changing the landing test.
        float dx=tx.land.x-p.x-.23f*vx,dy=tx.land.y-p.y-.23f*vy;
        float scale=profile_max(.30f,(float)sqrt((double)dx*dx+(double)dy*dy));
        x=dx/scale; y=dy/scale;
    }
}
