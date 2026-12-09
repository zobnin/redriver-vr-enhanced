#include "windscreen.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace Windscreen {
namespace {
UV operator+(UV a, UV b) { return {a.x+b.x, a.y+b.y}; }
UV operator-(UV a, UV b) { return {a.x-b.x, a.y-b.y}; }
UV operator*(UV a, float n) { return {a.x*n, a.y*n}; }
float cross(UV a, UV b) { return a.x*b.y-a.y*b.x; }

constexpr float parked = .065f, travel = 1.92f, bladeStart = .22f;
constexpr int cycleTicks = 54, strokeTicks = 44;
float angleAt(int tick) {
    return parked + .5f*travel*(1.f-std::cos(std::min(tick,strokeTicks)*(6.2831853f/strokeTicks)));
}
struct Bead {
    int face{-1}, life{};
    UV centre{};
    float radius{}, stretch{}, hitAngle[2]{}, clearedAt{2.f};
};
struct Rain {
    const Glass* glass{};
    int car{-1}, tick{}, dryingTicks{};
    float previous{parked}, angle{parked};
    std::array<Bead,320> beads{};
    uint32_t seed{0x9d23ca63u};
    float sample() {
        seed = seed*1664525u+1013904223u;
        return (seed >> 8)*(1.f/16777216.f);
    }
} rain;

void deposit(const Glass& glass, Bead& bead) {
    const UV p{rain.sample(), rain.sample()*glass.height};
    for (size_t i=0; i<glass.faces.size(); ++i) {
        const UV w = glass.faces[i].weights(p);
        if (w.x<0 || w.y<0 || w.x+w.y>1) continue;
        bead.face = int(i);
        bead.centre = p;
        bead.life = 55 + int(rain.sample()*135);
        bead.radius = .0017f + .0025f*rain.sample();
        bead.stretch = 1.05f + .65f*rain.sample();
        bead.clearedAt = 2.f;
        for (int j=0; j<2; ++j) {
            const UV d = p-glass.pivots[j];
            const float r = std::hypot(d.x,d.y);
            bead.hitAngle[j] = r >= bladeStart*glass.length && r <= glass.length
                             ? std::atan2(d.y,-d.x) : -10.f;
        }
        return;
    }
}

struct Corner { UV weights, shape; };
float inside(const Corner& v, int edge) {
    if (edge==0) return v.weights.x;
    if (edge==1) return v.weights.y;
    return 1.f-v.weights.x-v.weights.y;
}

// Clip in the original glass triangle before projecting through its dented
// vertices. A blade crossing a centre seam then follows both pane angles.
template<class Emit>
void quad(const Triangle& face, const QuestEyePoint* eye, QuestEyePoint offset, std::array<UV,4> outline,
          const std::array<UV,4>& shape, Emit emit) {
    std::array<Corner,8> a,b;
    for (int i=0; i<4; ++i) a[i] = {face.weights(outline[i]),shape[i]};
    int count = 4;
    for (int edge=0; edge<3 && count; ++edge) {
        int n = 0;
        Corner prev = a[count-1];
        float dp = inside(prev,edge);
        for (int i=0; i<count; ++i) {
            const Corner cur = a[i];
            const float dc = inside(cur,edge);
            if ((dp < 0) != (dc < 0)) {
                const float t = dp/(dp-dc);
                b[n++] = {prev.weights+(cur.weights-prev.weights)*t,prev.shape+(cur.shape-prev.shape)*t};
            }
            if (dc >= 0) b[n++] = cur;
            prev = cur;
            dp = dc;
        }
        std::copy_n(b.begin(),n,a.begin());
        count = n;
    }
    if (count<3) return;
    const auto& p=eye[face.vertex[0]], &q=eye[face.vertex[1]], &r=eye[face.vertex[2]];
    std::array<Vertex,8> polygon;
    for (int i=0; i<count; ++i) {
        const UV w=a[i].weights;
        const float u=1.f-w.x-w.y;
        polygon[i]={{offset.x+p.x*u+q.x*w.x+r.x*w.y,offset.y+p.y*u+q.y*w.x+r.y*w.y,
                     offset.z+p.z*u+q.z*w.x+r.z*w.y},a[i].shape};
    }
    for (int i=2; i<count; ++i) emit(polygon[0],polygon[i-1],polygon[i]);
}
}

UV Triangle::weights(UV p) const {
    const UV d=p-origin;
    return {cross(d,ac)*inverseArea,cross(ab,d)*inverseArea};
}
void Glass::add(std::array<int,3> indices, UV a, UV b, UV c) {
    const float area=cross(b-a,c-a);
    if (std::abs(area)>1e-7f) faces.push_back({indices,a,b-a,c-a,1.f/area});
}
void Glass::fitWipers() {
    length=std::min(.46f,.95f*height);
    for (int i=0; i<2; ++i) {
        const float x = i ? .85f : .44f;
        float sill = height;
        for (const auto& f : faces) {
            const UV v[]{f.origin,f.origin+f.ab,f.origin+f.ac};
            for (int j=0; j<3; ++j) {
                const UV a=v[j], b=v[(j+1)%3];
                if (x<std::min(a.x,b.x) || x>std::max(a.x,b.x) || a.x==b.x) continue;
                sill=std::min(sill,a.y+(x-a.x)*(b.y-a.y)/(b.x-a.x));
            }
        }
        pivots[i]={x,sill+.009f};
    }
}

void forget(const Glass& glass) {
    if (rain.glass==&glass) rain={};
}

void step(const Glass* glass, int car, int rainIntensity, bool restart) {
    if (restart || rain.glass!=glass || rain.car!=car) {
        rain = {};
        rain.glass=glass;
        rain.car=car;
    }
    if (!glass || glass->faces.empty()) return;
    rain.previous=rain.angle;
    if (rainIntensity>=0) rain.dryingTicks=190;
    else if (rain.dryingTicks) --rain.dryingTicks;
    else if (!rain.tick) return;
    if (rainIntensity>=0 || rain.tick) rain.tick=(rain.tick+1)%cycleTicks;
    rain.angle=angleAt(rain.tick);
    int arrivals=rainIntensity<0 ? 0 : 2+std::min(rainIntensity,35)/5;
    for (auto& bead : rain.beads) {
        if (bead.face>=0 && (--bead.life<=0 || bead.clearedAt<=1.f)) bead.face=-1;
        if (bead.face<0 && arrivals) {
            --arrivals;
            deposit(*glass,bead);
        }
        if (bead.face<0 || rain.angle==rain.previous) continue;
        for (float hit : bead.hitAngle) {
            const float at=(hit-rain.previous)/(rain.angle-rain.previous);
            if (at>=0 && at<=1) bead.clearedAt=std::min(at,bead.clearedAt);
        }
    }
}

void project(const Glass& glass, const QuestEyePoint* eye, QuestEyePoint offset, float fraction,
             std::vector<Vertex>& drops, DrawBlade drawBlade) {
    if (glass.faces.empty()) return;
    float angle=parked;
    if (rain.glass==&glass && rain.dryingTicks) {
        angle=rain.previous+(rain.angle-rain.previous)*fraction;
        constexpr std::array<UV,4> sprite{{{-1,-1},{1,-1},{1,1},{-1,1}}};
        for (const auto& bead : rain.beads) {
            if (bead.face<0 || fraction>=bead.clearedAt) continue;
            const UV p=bead.centre;
            const float w=bead.radius, h=w*bead.stretch;
            quad(glass.faces[bead.face],eye,offset,{{{p.x-w,p.y-h},{p.x+w,p.y-h},{p.x+w,p.y+h},{p.x-w,p.y+h}}},sprite,
                 [&](Vertex a, Vertex b, Vertex c) { drops.insert(drops.end(),{a,b,c}); });
        }
    }
    const UV dir{-std::cos(angle),std::sin(angle)}, side{dir.y,-dir.x};
    for (UV pivot : glass.pivots) {
        auto strip=[&](UV a, UV b, float width) {
            const UV axis=b-a;
            const UV w=UV{axis.y,-axis.x}*(width/std::max(.0001f,std::hypot(axis.x,axis.y)));
            for (const auto& face : glass.faces)
                quad(face,eye,offset,{a-w,b-w,b+w,a+w},{},[&](Vertex p, Vertex q, Vertex r) { drawBlade(p.eye,q.eye,r.eye); });
        };
        const UV elbow=pivot+(dir*.48f-side*.027f)*glass.length;
        strip(pivot,elbow,.0025f);
        strip(elbow,pivot+dir*(.62f*glass.length),.003f);
        strip(pivot+dir*(bladeStart*glass.length),pivot+dir*glass.length,.0045f);
    }
}
}
