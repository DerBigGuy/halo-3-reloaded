// Serial survey-only runner. Positive results are arrival ticks, zero timeout,
// -1 unsupported start, -2..-8 controller failures, -9 engine-only link.
static bool sweeping=false;
static bool sweep_floor(double x,double y,double low,double high,double &z) {
    const auto &h=g_surf.h;
    int bx=(int)floor((x-h.x0)/(SURF_BUCKET*h.cell));
    int by=(int)floor((y-h.y0)/(SURF_BUCKET*h.cell));
    if (bx<0 || by<0 || bx>=g_surf.bw || by>=g_surf.bh) return false;
    int i=by*g_surf.bw+bx;
    bool found=false;
    for (int j=g_surf.bucket_first[i];j<g_surf.bucket_first[i+1];++j) {
        int k=g_surf.bucket_list[j];
        if (!surf_rect_alive(k)) continue;
        const auto &r=g_surf.rects[k];
        double cell=h.cell;
        if (x<h.x0+r.x0*cell || x>=h.x0+(r.x1+1)*cell ||
            y<h.y0+r.y0*cell || y>=h.y0+(r.y1+1)*cell) continue;
        double height=(double(r.zlo)+r.zhi)*.5;
        if (height>=low && height<=high && (!found || height>z)) {
            z=height;
            found=true;
        }
    }
    return found;
}

// Preserve every missing start as a diagnostic. Never promote these results.
static int sweep_start(real_point3d start,double &x,double &y,double &z) {
    if (sweep_floor(x,y,z-.45,z+.45,z)) return 0;
    for (double radius : {.12,.25,.50,.75}) {
        for (int i=0;i<8;++i) {
            double angle=i*.7853981633974483;
            double u=start.x+radius*cos(angle),v=start.y+radius*sin(angle);
            if (sweep_floor(u,v,z-.45,z+.45,z)) {
                x=u; y=v;
                return 1;
            }
        }
    }
    return 2;
}

static int sweep_trial(int a,int b,int mode,int test,int &origin) {
    auto e=nav_special_find(a,b);
    if (e && e->kind>4) return -9;
    auto start=e?e->takeoff:g_nav.nodes[a].pos;
    auto end=e?e->land:g_nav.nodes[b].pos;
    double x=start.x,y=start.y,z=start.z;
    origin=sweep_start(start,x,y,z);
    double dx=double(end.x)-x,dy=double(end.y)-y,len=std::max(.001,hypot(dx,dy));
    double side=test==1?1.:test==2?-1.:0;
    double vx=-side*dy/len,vy=side*dx/len,vz=0;
    double gravity=test==3?3.4:test==4?4.9:4.17;
    double air=test==5?2.4:test==6?3.6:3.;
    double run=test==7?1.95:test==8?2.55:2.25;
    s_motion_tx_phys phys={(float)gravity,3.08f,(float)run,.22f};
    bool ground=origin!=2;
    ScenarioController ctl{};
    for (int tick=0;tick<150;tick++) {
        real_point3d p={(float)x,(float)y,(float)z};
        int status=ctl.step(0,tick+100,a,b,ground,test==9 && tick<12,-1,tick==0,
                            mode,p,(float)vx,(float)vy,(mode&1)?.6f:0.f,phys);
        if (status) return -100-status;
        if (!strcmp(ctl.result,"advance")) return tick+1;
        if (!strcmp(ctl.result,"abort")) return -2-step_failure;
        if (!strcmp(ctl.result,"jump") && ground) { ground=false; vz=3.08; }
        constexpr double dt=1./120.;
        double wx=round(ctl.wx*1e6)/1e6,wy=round(ctl.wy*1e6)/1e6;
        for (int sub=0;sub<4;sub++) {
            double ax=wx*run-vx,ay=wy*run-vy;
            double f=std::min(1.,(ground?14.:air)*dt/std::max(.00001,hypot(ax,ay)));
            vx+=ax*f; vy+=ay*f;
            x+=vx*dt; y+=vy*dt;
            double top=z+(ground?.13:.00001);
            z+=vz*dt-.5*gravity*dt*dt;
            vz-=gravity*dt;
            ground=vz<=0 && sweep_floor(x,y,z-(ground?.13:0),top,z);
            if (ground) vz=0;
        }
    }
    return 0;
}

static int sweep_all() {
    int a,b;
    while (scanf("%d%d",&a,&b)==2) {
        if (a<0 || a>=g_nav.count || b<0 || b>=g_nav.count ||
            !bot_map_has_link(g_nav.nodes[a],b)) return 12;
        auto e=nav_special_find(a,b);
        int kind=e?e->kind:0;
        printf("%d %d %d",a,b,kind);
        int origin=0;
        for (int mode=0;mode<=3;mode++) {
            if (mode && (!kind || (kind!=4 && mode!=2))) continue;
            for (int test=0;test<(kind?10:3);test++)
                printf(" %d",sweep_trial(a,b,mode,test,origin));
        }
        printf(" %d\n",origin);
    }
    return feof(stdin)?0:13;
}
