// Shared by the static survey and the live last check with vehicles.
// The controller uses at most 1.45 units of runway. Follow the floor along
// that part of the approach so a slope is not mistaken for a new barrier.
// Return 2 for missing support, 3 for a blocked entry and 4 for a blocked arc.
template<typename Ray>
static int nav_lane_clearance(const real_point3d &a, const real_point3d &b, float runway,
    float radius, float standing, float dt, float jump, float gravity, float lift, Ray ray)
{
    float dx=b.x-a.x, dy=b.y-a.y;
    const float span=sqrtf(dx*dx+dy*dy);
    if (span<.35f || dt<=0.f)
        return 1;
    dx/=span; dy/=span;
    const float run=runway<1.45f ? runway : 1.45f;
    real_point3d pads[7];
    pads[0]=a;
    pads[5]=b;
    // Follow the real deck at step intervals, including the takeoff and
    // touchdown. A narrow pad can have a lateral exit. Its centre must
    // still be supported even when the ground past the pad drops away.
    for(int i=0;i<=5;++i) {
        if(i>0 && i<5) {
            pads[i]={a.x-dx*(run*.25f*i),a.y-dy*(run*.25f*i),pads[i-1].z};
        }
        auto &p=pads[i];
        float t;
        const float drop=(i==0 || i==5) ? .18f : .31f;
        if(!ray({p.x,p.y,p.z+drop},{0.f,0.f,-2.f*drop},&t))
            return 2;
        p.z+=drop*(1.f-2.f*t);
        if(i>0 && i<5 && fabsf(p.z-a.z)>.40f)
            return 2;
    }
    for(int k=-1;k<=1;++k) {
        for(int h=0;h<2;++h) {
            float z=h ? standing-.05f : .13f;
            float ox=-dy*k*radius, oy=dx*k*radius;
            for(int i=0;i<4;++i) {
                const auto &p=pads[i];
                const auto &q=pads[i+1];
                if(ray({p.x+ox,p.y+oy,p.z+z},{q.x-p.x,q.y-p.y,q.z-p.z},nullptr))
                    return 3;
            }
            real_point3d prev={a.x+ox,a.y+oy,a.z+z};
            for(int j=1;j<=8;++j) {
                const float u=(float)j*.125f;
                float t=u*dt;
                float rise=jump*t-.5f*gravity*t*t;
                if(!h && u>.15f)
                    rise+=lift*(u>=.4f ? 1.f : (u-.15f)*4.f);
                real_point3d next={a.x+ox+(b.x-a.x)*u,a.y+oy+(b.y-a.y)*u,a.z+rise+z};
                if(ray(prev,{next.x-prev.x,next.y-prev.y,next.z-prev.z},nullptr))
                    return 4;
                prev=next;
            }
            if(ray({b.x+ox,b.y+oy,b.z+z},{dx*.12f,dy*.12f,0.f},nullptr))
                return 3;
        }
    }
    return 0;
}
