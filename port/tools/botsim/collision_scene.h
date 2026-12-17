// Test only. Read static collision polygons over stdin and keep them in
// memory for this process. No render data, game state or recorded paths.
#include <array>

namespace collision_scene {
using P=real_point3d;
static P sub(P a,P b) {return {a.x-b.x,a.y-b.y,a.z-b.z};}
static P add(P a,P b) {return {a.x+b.x,a.y+b.y,a.z+b.z};}
static P scale(P a,float t) {return {a.x*t,a.y*t,a.z*t};}
static float dot(P a,P b) {return a.x*b.x+a.y*b.y+a.z*b.z;}
static float length2(P p) {return dot(p,p);}
static P cross(P a,P b) {return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
static float at(P p,int dim) {return dim==0?p.x:dim==1?p.y:p.z;}
static P minp(P a,P b) {return {std::min(a.x,b.x),std::min(a.y,b.y),std::min(a.z,b.z)};}
static P maxp(P a,P b) {return {std::max(a.x,b.x),std::max(a.y,b.y),std::max(a.z,b.z)};}
struct Triangle {P a,b,c;};
struct Box {P lo,hi; int begin,end,left,right;};
static std::vector<Triangle> mesh;
static std::vector<Box> boxes;
static int build(int begin,int end) {
    int i=(int)boxes.size();
    Box b={mesh[begin].a,mesh[begin].a,begin,end,-1,-1};
    for(int k=begin;k<end;k++) {
        auto &t=mesh[k];
        b.lo=minp(b.lo,minp(t.a,minp(t.b,t.c)));
        b.hi=maxp(b.hi,maxp(t.a,maxp(t.b,t.c)));
    }
    boxes.push_back(b);
    if (end-begin>8) {
        P span=sub(b.hi,b.lo);
        int dim=span.x>span.y ? 0 : 1;
        if(span.z>at(span,dim)) dim=2;
        int mid=begin+(end-begin)/2;
        auto center=[dim](const Triangle &t) {return at(t.a,dim)+at(t.b,dim)+at(t.c,dim);};
        std::nth_element(mesh.begin()+begin,mesh.begin()+mid,mesh.begin()+end,
            [&](const auto &x,const auto &y){return center(x)<center(y);});
        int left=build(begin,mid);
        int right=build(mid,end);
        boxes[i].left=left; boxes[i].right=right;
    }
    return i;
}
static bool read() {
    for (;;) {
        int n;
        if(scanf("%d",&n)!=1 || n<0 || n>512) return false;
        if(!n) break;
        P a={},prev={};
        for(int i=0;i<n;i++) {
            P v;
            if(scanf("%f%f%f",&v.x,&v.y,&v.z)!=3 || !std::isfinite(length2(v))) return false;
            if(!i) a=v;
            if(i>=2 && length2(cross(sub(prev,a),sub(v,a)))>1e-15f) {
                if(mesh.size()>=500000) return false;
                mesh.push_back({a,prev,v});
            }
            prev=v;
        }
    }
    if(mesh.empty()) return false;
    build(0,(int)mesh.size());
    return true;
}
struct Ray {
    P p,d;
    float best=1.000001f,level=0;
    bool overlaps(const Box &box) const {
        float lo=0, hi=best;
        for(int k=0;k<3;k++) {
            float a=at(box.lo,k)-at(p,k)-.00001f, b=at(box.hi,k)-at(p,k)+.00001f;
            float v=at(d,k);
            if(fabsf(v)<1e-9f) {
                if(a>0 || b<0) return false;
            } else {
                if(v<0) std::swap(a,b);
                lo=std::max(lo,a/v);
                hi=std::min(hi,b/v);
                if(lo>hi) return false;
            }
        }
        return true;
    }
    void visit(int i) {
        const auto &box=boxes[i];
        if(!overlaps(box)) return;
        if(box.left>=0) {
            visit(box.left); visit(box.right); return;
        }
        for(int j=box.begin;j<box.end;++j) {
            const auto &t=mesh[j];
            P u=sub(t.b,t.a),v=sub(t.c,t.a),h=cross(d,v);
            float det=dot(u,h);
            if(fabsf(det)<1e-10f) continue;
            P s=sub(p,t.a),q=cross(s,u);
            float r=dot(s,h)/det;
            if(r<-.00001f || r>1.00001f) continue;
            float w=dot(d,q)/det;
            if(w<-.00001f || r+w>1.00001f) continue;
            float k=dot(v,q)/det;
            if(k<0 || k>best || k>1.f) continue;
            P normal=cross(u,v);
            float slope=fabsf(normal.z)/sqrtf(length2(normal));
            if(k<best || slope>level) {
                best=k; level=slope;
            }
        }
    }
};
static bool ray(P p,real_vector3d d,float *fraction,float *slope) {
    Ray r={p,{d.i,d.j,d.k}};
    r.visit(0);
    if(r.best>1.f) return false;
    if(fraction) *fraction=r.best;
    if(slope) *slope=r.level;
    return true;
}
static float line_dist(P p,P a,P b) {
    P v=sub(b,a), q=sub(p,a);
    float t=clampf(dot(v,q)/length2(v),0.f,1.f);
    return length2(sub(q,scale(v,t)));
}
static bool sphere(P p,float r,int i=0) {
    const auto &b=boxes[i];
    if(length2(sub(p,maxp(b.lo,minp(p,b.hi))))>r*r) return false;
    if(b.left>=0) return sphere(p,r,b.left)||sphere(p,r,b.right);
    for(int j=b.begin;j<b.end;j++) {
        const auto &t=mesh[j];
        P u=sub(t.b,t.a),v=sub(t.c,t.a),q=sub(p,t.a);
        P n=cross(u,v);
        float d=dot(n,q),nn=length2(n);
        if(d*d>r*r*nn) continue;
        float x=dot(n,cross(q,v)), y=dot(n,cross(u,q));
        if((x>=0 && y>=0 && x+y<=nn) ||
           line_dist(p,t.a,t.b)<=r*r || line_dist(p,t.b,t.c)<=r*r || line_dist(p,t.c,t.a)<=r*r) return true;
    }
    return false;
}
}
static bool bot_ray_static(const real_point3d &p,const real_vector3d &v,float *t,float *slope=nullptr) {
    if(collision_scene::mesh.empty()) return scene_ray(p,v,t,slope);
    return collision_scene::ray(p,v,t,slope);
}
static bool nav_body_blocked(const real_point3d &p,float r) {
    if(collision_scene::mesh.empty()) return scene_body(p,r);
    return collision_scene::sphere(p,r);
}
