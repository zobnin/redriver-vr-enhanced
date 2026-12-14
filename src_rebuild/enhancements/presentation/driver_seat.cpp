#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <numeric>
#include <vector>
#include "driver_seat.h"
#include "drive.h"
#include "cabin_mirror.h"
#include "windscreen.h"
#include "city_gpu.h"
#include "C/camera.h"
#include "C/cars.h"
#include "C/draw.h"
#include "C/glaunch.h"
#include "C/mission.h"
#include "C/system.h"
#include "C/texture.h"
#include "scenery.h"
#include "world_quad.h"

namespace DriverSeat {
CAR_DATA* subject;
int lookYaw;
namespace {
using Point = QuestEyePoint;
Point operator+(Point a, Point b) { return {a.x+b.x, a.y+b.y, a.z+b.z}; }
Point operator-(Point a, Point b) { return {a.x-b.x, a.y-b.y, a.z-b.z}; }
Point operator*(Point a, float n) { return {a.x*n, a.y*n, a.z*n}; }
float dot(Point a, Point b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
Point cross(Point a, Point b) { return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x}; }
Point unit(Point a) { return a*(1.f/std::sqrt(std::max(.0001f,dot(a,a)))); }
Point position(SVECTOR v) { return {float(v.vx),float(v.vy),float(v.vz)}; }

struct Bounds {
    Point lo{32767,32767,32767}, hi{-32768,-32768,-32768};
    void include(Point p) {
        lo = {std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};
        hi = {std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};
    }
    float span() const {
        const Point extent = hi-lo;
        return std::max({extent.x,extent.y,extent.z});
    }
    bool valid() const { return lo.x <= hi.x; }
};
enum Pane { front, rear, sideA, sideB, solid, stockMirror };
struct SourceFace {
    const unsigned char* vertices{};
    int count{};
    Pane material{solid};
};
struct Rim {
    int a, b;
    Point insetA, insetB;
    bool dash, divider;
};
struct WindowCorner {
    int vertex, first, second;
    Point inset, firstInset, secondInset;
    float alongFirst, alongSecond;
};
constexpr int cornerSegments=8, mirrorVertices=4*(cornerSegments+1);
struct MirrorProfile {
    float width, height; // Outside dimensions in metres, including the frame.
    float sampleHalfWidth, curvature; // Reflection profile relative to the car's half-width.
};
constexpr MirrorProfile wingMirror{.145f,.090f,.117f,.50f};
// A 7 x 16 inch truck mirror. The taller glass needs less magnification
// of the sample offsets to fit the vertical extent of the rear camera.
constexpr MirrorProfile truckMirror{.178f,.406f,.056f,.20f};
constexpr MirrorProfile interiorMirror{.230f,.064f,.146f,.52f};
struct MirrorVertex { Point face,glass,sample,normal; };
struct Mirror {
    Point mount{}, centre{}, normal{};
    float radius{}, bevel{};
    Point across{},down{};
    std::array<MirrorVertex,mirrorVertices> rim{};
    DR_PSYX_TEX bind{}, reset{};
};
struct Cabin {
    const CAR_MODEL* body{};
    std::vector<int> gouraud, textured, flat;
    std::vector<Rim> rims;
    std::vector<WindowCorner> corners;
    Point seat{}, wheelCentre{}, capture{};
    Bounds windows;
    Windscreen::Glass glass;
    float floor{};
    Mirror wing{}, interior{};
    float wheelRadius{}, columnLength{}, dashDepth{};
    float halfWidth{};
};
Cabin cabins[MAX_CAR_RESIDENT_MODELS];

Pane glassPane(const char* name, Point normal, float centreX) {
    // The Vegas and Rio pickups also use the rear glass atlas on their roof,
    // bed and tailgate. Only the rear-facing panels form the cab window.
    const float across = std::abs(normal.x), along = std::abs(normal.z);
    if (std::max(across, along) <= .15f * std::abs(normal.y)) return solid;
    if (!std::strcmp(name,"BWIND3") || !std::strcmp(name,"BACKWIND"))
        return -normal.z > across ? rear : solid;

    const bool window = (std::strstr(name,"WIN") && !std::strstr(name,"WING")) || std::strstr(name,"SWN");
    if (!window) {
        // Retail material names on the Vegas truck and SUV, Havana Mini and
        // bus, Rio semi and Driver 1 patrol car.
        constexpr const char* otherGlass[] = {
            "FWS","BWS","DW","CHWSCREE","MINIWNCL","MINIWSCL","DORTOP","SIDETOP","ARCHTOP","BACKVERT",
            "GRRRRRR","SIDEGRRR","BAK","COP9","COPA"
        };
        if (std::none_of(std::begin(otherGlass),std::end(otherGlass),
                         [name](const char* material) { return !std::strcmp(name,material); })) return solid;
    }
    if (across > along) {
        // Roof shoulders painted with the window atlas slope much less than a door pane.
        if (across < .35f * std::abs(normal.y)) return solid;
        return centreX > 0 ? sideA : sideB;
    }
    return normal.z > 0 ? front : rear;
}

Point world(const CAR_DATA& car, Point p) {
    const float scale = ActiveCheats.cheat13 ? .5f : 1.f;
    p = position(car.ap.carCos->cog) + p*scale;
    auto axis = [&](int i) {
        const auto& m = car.hd.drawCarMat.m[i];
        return (m[0]*p.x + m[1]*p.y + m[2]*p.z) / ONE;
    };
    return {car.hd.where.t[0]+axis(0), -car.hd.where.t[1]+axis(1), car.hd.where.t[2]+axis(2)};
}
struct LocalView {
    Point eye;
    Point row[3];
    QuestLightView lens;
    bool wingVisible, interiorVisible;
    float scale;
    Point project(Point p) const {
        const Point d = (p-eye)*scale;
        return {dot(row[0],d),dot(row[1],d),dot(row[2],d)};
    }
} local;
float driverSide(float x) { return GameLevel == CITY_NEWCASTLE ? -x : x; }
Point neutralSeat(const Cabin& cab) { return {driverSide(cab.seat.x),cab.seat.y,cab.seat.z}; }
std::vector<CabinFillVertex> silhouette;
std::vector<Windscreen::Vertex> wetGlass;
bool batchSilhouette;

int outsideEye(Point p) {
    const auto& f = local.lens;
    return (p.z <= 0) | ((p.x < p.z*f.left) << 1) | ((p.x > p.z*f.right) << 2) |
           ((-p.y < p.z*f.down) << 3) | ((-p.y > p.z*f.up) << 4);
}

void lining(Point a, Point b, Point c, Point d, unsigned char shade = 4) {
    // A polygon crossing any window edge must reach the GPU for clipping.
    // Discard it only when all four vertices are outside the same eye plane.
    if ((outsideEye(a) & outsideEye(b) & outsideEye(c) & outsideEye(d)) != 0) return;
    if (batchSilhouette) {
        const CabinFillVertex va{a.x,a.y,a.z,shade}, vb{b.x,b.y,b.z,shade}, vd{d.x,d.y,d.z,shade};
        silhouette.insert(silhouette.end(), {va,vb,vd});
        if (c.x != d.x || c.y != d.y || c.z != d.z)
            silhouette.insert(silhouette.end(), {vb,vd,{c.x,c.y,c.z,shade}});
        return;
    }
    auto& q = QuestAddWorldQuad(current->ot + 1);
    q.points[0]=a; q.points[1]=b; q.points[2]=c; q.points[3]=d;
    q.tpage = questFlatPage;
    setcode(&q,questWorldQuadCode);
    q.tag.pgxp_index = questUnlitMarker;
    q.tag.pad0 = q.tag.pad1 = q.tag.pad2 = shade;
}

// The round tube has a fixed profile. The spokes rotate around the steering
// column, while the circular rim has the same silhouette at every angle.
// Keep the two circular outlines smooth. Only four points around the unlit
// tube are needed for its inner, outer, front and back edges.
constexpr int rimSegments = 64, tubeSegments = 4;
using WheelRings = std::array<std::array<Point,tubeSegments>,rimSegments>;
const WheelRings& wheelRim() {
    static const WheelRings rings = [] {
        WheelRings mesh{};
        for (int i=0; i<rimSegments; ++i) {
            const float a = i*(6.2831853f/rimSegments);
            for (int j=0; j<tubeSegments; ++j) {
                const float b = j*(6.2831853f/tubeSegments);
                const float r = .92f + .08f*std::cos(b);
                mesh[i][j] = {r*std::cos(a),r*std::sin(a),.08f*std::sin(b)};
            }
        }
        return mesh;
    }();
    return rings;
}

struct Steering {
    const CAR_DATA* car{};
    int model{-1};
    float previous{}, current{};
} steering;

// A common separating plane rejects the entire object, including the wheel
// column between the rim and its mount. The lens uses Y up, eye space Y down.
unsigned outsidePlanes(Point p, float radius) {
    const auto& f = local.lens;
    auto outside = [radius](float distance, float slope) {
        return distance < 0 && distance*distance > radius*radius*(1.f+slope*slope);
    };
    return (p.z < -radius) | (outside(p.x-p.z*f.left,f.left) << 1) |
           (outside(p.z*f.right-p.x,f.right) << 2) | (outside(-p.y-p.z*f.down,f.down) << 3) |
           (outside(p.z*f.up+p.y,f.up) << 4);
}

void drawWheel(const Cabin& cab, float fraction) {
    constexpr unsigned char shade = 12;
    Point centre = cab.wheelCentre;
    centre.x = driverSide(centre.x);
    const float r = cab.wheelRadius;
    if (r <= 0) return;
    const Point origin = local.project(centre);
    // Tilt the column upwards towards the driver. Transform the three axes
    // once per eye instead of projecting every vertex through the car matrix.
    const Point x = local.project(centre+Point{r,0,0})-origin;
    const Point y = local.project(centre+Point{0,.94f*r,.342f*r})-origin;
    const Point z = local.project(centre+Point{0,-.342f*r,.94f*r})-origin;
    const Point mount = origin-z*cab.columnLength;
    if (outsidePlanes(origin,r*local.scale) & outsidePlanes(mount,.24f*r*local.scale)) return;
    const auto& mesh = wheelRim();
    WheelRings points;
    for (int i=0; i<rimSegments; ++i)
        for (int j=0; j<tubeSegments; ++j) {
            const Point p = mesh[i][j];
            points[i][j] = origin+x*p.x+y*p.y+z*p.z;
        }
    for (int i=0; i<rimSegments; ++i) {
        const auto& row = points[i];
        const auto& next = points[(i+1)%rimSegments];
        for (int j=0; j<tubeSegments; ++j) {
            const int k = (j+1)%tubeSegments;
            if (dot(row[j],cross(next[j]-row[j],row[k]-row[j])) < 0)
                lining(row[j],next[j],next[k],row[k],shade);
        }
    }

    // Model X points to the driver's left. A positive road-wheel angle
    // therefore turns the spokes clockwise as seen from the seat.
    const float angle = (steering.previous + (steering.current-steering.previous)*fraction) * (-6.f*6.2831853f/4096);
    const float cs = std::cos(angle), sn = std::sin(angle);
    const Point across = x*cs+y*sn, down = y*cs-x*sn;
    const Point hub = origin-z*.17f;
    for (int i : {0, rimSegments/4, rimSegments/2}) {
        const auto direction = mesh[i][0];
        const Point radial = across*direction.x+down*direction.y;
        const Point tangent = down*direction.x-across*direction.y;
        lining(hub+radial*.14f-tangent*.11f, origin+radial*.92f-tangent*.055f,
               origin+radial*.92f+tangent*.055f, hub+radial*.14f+tangent*.11f,shade);
    }
    for (int i=0; i<rimSegments; i+=4) {
        const auto a = mesh[i][0], b = mesh[(i+4)%rimSegments][0];
        const auto pa = hub+(x*a.x+y*a.y)*.24f, pb = hub+(x*b.x+y*b.y)*.24f;
        lining(hub+z*.055f,pa,pb,pb,shade);
        const Point backA = pa-z*.09f, backB = pb-z*.09f;
        lining(pa,pb,backB,backA,shade);
        lining(backA,backB,mount+(x*b.x+y*b.y)*.16f,mount+(x*a.x+y*a.y)*.16f,8);
    }
}

// Ordering-table primitives are prepended, so a glass fan is submitted
// between a texture reset and a texture bind, in that order.
void mirrorTexture(DR_PSYX_TEX& packet,unsigned id) {
    SetPsyXTexture(&packet,id,256,256);
    addPrim(current->ot+1,&packet);
}

void buildMirror(Mirror& mirror, MirrorProfile profile, float metre, float halfWidth) {
    const float halfW=profile.width*metre*.5f, halfH=profile.height*metre*.5f;
    const Point across=unit(cross({0,1,0},mirror.normal)), down=cross(mirror.normal,across);
    mirror.radius=std::hypot(halfW,halfH);
    mirror.across=across; mirror.down=down;
    const float radius=std::min(halfW,halfH)*.62f;
    mirror.bevel=.004f*metre;
    // Scale both axes equally so changing the glass shape preserves proportions.
    const float sampleScale=profile.sampleHalfWidth*halfWidth/(halfW-mirror.bevel);
    const float curvature=profile.curvature/halfWidth;
    for (int i=0;i<mirrorVertices;++i) {
        const int corner=i/(cornerSegments+1);
        const float angle=(corner+float(i%(cornerSegments+1))/cornerSegments)*1.57079633f;
        const Point radial=across*std::cos(angle)+down*std::sin(angle);
        const float u=(corner==0 || corner==3 ? 1 : -1)*(halfW-radius);
        const float v=(corner<2 ? 1 : -1)*(halfH-radius);
        const Point face=across*u+down*v+radial*radius;
        const Point glass=face-radial*mirror.bevel;
        const Point sample=glass*sampleScale;
        mirror.rim[i]={mirror.centre+face,mirror.centre+glass,
            mirror.centre+sample,unit(mirror.normal+sample*curvature)};
    }
}

void drawMirror(const Cabin& cab, Mirror& mirror) {
    const float bevel=mirror.bevel;
    const Point centre=mirror.centre, normal=mirror.normal;
    const Point origin=local.project(centre);
    const Point x=local.project(centre+mirror.across)-origin, y=local.project(centre+mirror.down)-origin;
    const Point z=local.project(centre+normal)-origin;
    const Point base=local.project(mirror.mount);
    const Point stem=origin-z*(bevel*2);
    lining(base-x*bevel,base+x*bevel,stem+x*bevel,stem-x*bevel,10);
    lining(base-y*bevel,stem-y*bevel,stem+y*bevel,base+y*bevel,8);

    using UV=std::array<unsigned char,2>;
    const float reach=CityUnitsPerMetre(GameLevel)*10.f/local.scale;
    auto uv=[&](Point p, Point n) {
        const Point incident=p-local.eye;
        const Point ray=incident-n*(2*dot(n,incident));
        // Reproject both mirrors onto a common plane ten metres down the road.
        const Point sample=p+ray*((cab.capture.z+reach-p.z)/std::max(.01f,ray.z))-cab.capture;
        const auto& f=CabinMirror::lens;
        auto coord=[](float t) { return static_cast<unsigned char>(std::lround(255.f*std::clamp(t,0.f,1.f))); };
        return UV{coord((sample.x/reach-f.left)/(f.right-f.left)),coord((-sample.y/reach-f.down)/(f.up-f.down))};
    };
    const bool seeBack = dot(local.eye-centre,normal) < -3*bevel;
    const unsigned texture = seeBack ? 0 : CabinMirror::texture();
    const Point thickness = z*(3*bevel);
    struct Vertex { Point face,back,glass; UV uv; };
    std::array<Vertex,mirrorVertices> rim;
    for (int i=0;i<mirrorVertices;++i) {
        const auto& p=mirror.rim[i];
        const Point glass = local.project(p.glass);
        rim[i]={local.project(p.face),glass-thickness,glass,texture ? uv(p.sample,p.normal) : UV{}};
    }
    const auto middle=texture ? uv(centre,normal) : UV{};
    if (texture) mirrorTexture(mirror.reset,0);
    for (int i=0;i<mirrorVertices;++i) {
        const auto& a=rim[i]; const auto& b=rim[(i+1)%mirrorVertices];
        if (texture) {
            auto& q=QuestAddWorldQuad(current->ot+1);
            q.tpage=q.clut=0;
            q.tag.pgxp_index=questUnlitMarker;
            // PSX texture modulation uses 128 for full brightness.
            constexpr unsigned char glassTint = 96;
            q.tag.pad0=q.tag.pad1=q.tag.pad2=glassTint;
            q.points[0]=origin; q.points[1]=a.glass; q.points[2]=q.points[3]=b.glass;
            const std::array<unsigned char,2> coords[]{middle,a.uv,b.uv,b.uv};
            std::memcpy(q.uv,coords,sizeof(coords));
        } else if (!seeBack) lining(origin,a.glass,b.glass,b.glass,30);
    }
    if (texture) mirrorTexture(mirror.bind,texture);
    for (int i=0;i<mirrorVertices;++i) {
        const auto& a=rim[i]; const auto& b=rim[(i+1)%mirrorVertices];
        lining(a.glass,b.glass,b.face,a.face,17);
        lining(a.face,b.face,b.back,a.back,9);
        if (seeBack) lining(stem-z*bevel,a.back,b.back,b.back,7);
    }
}

// Original wing mirrors may use windscreen, paint or untextured polygons.
// Each housing and its glass meet the body at a single window vertex. Find
// that whole attachment before any of its edges can become a window rim.
void markMirrorAttachments(std::vector<SourceFace>& faces, const SVECTOR* vertices, int vertexCount,
                           const std::array<bool,MAX_DENTING_VERTS>& windowMount, float mirrorSize) {
    // Connect faces through every vertex except the possible mounting points.
    // Door panels stay joined to the body. A mirror forms a compact group
    // whose only remaining contact is its mount, on either side of the car.
    std::array<int,MAX_DENTING_VERTS> group;
    std::iota(group.begin(), group.begin()+vertexCount, 0);
    auto root = [&](int v) {
        while (group[v] != v) {
            group[v] = group[group[v]];
            v = group[v];
        }
        return v;
    };
    std::vector<int> faceGroup(faces.size(), -1);
    for (size_t i=0; i<faces.size(); ++i) {
        const auto& face = faces[i];
        int& first = faceGroup[i];
        for (int j=0; j<face.count; ++j) {
            const int v = face.vertices[j];
            if (windowMount[v]) continue;
            if (first < 0) first = v;
            else group[root(v)] = root(first);
        }
    }
    struct Attachment { Bounds bounds; int mount{-1}; bool multipleMounts{}; };
    std::array<Attachment,MAX_DENTING_VERTS> attachments;
    for (size_t i=0; i<faces.size(); ++i) {
        if (faceGroup[i] < 0) continue;
        faceGroup[i] = root(faceGroup[i]);
        auto& part = attachments[faceGroup[i]];
        const auto& face = faces[i];
        for (int j=0; j<face.count; ++j) {
            const int v = face.vertices[j];
            part.bounds.include(position(vertices[v]));
            if (windowMount[v]) {
                if (part.mount >= 0 && part.mount != v) part.multipleMounts = true;
                part.mount = v;
            }
        }
    }
    for (size_t i=0; i<faces.size(); ++i) {
        if (faceGroup[i] < 0) continue;
        const auto& part = attachments[faceGroup[i]];
        if (part.mount >= 0 && !part.multipleMounts && part.bounds.span() < mirrorSize)
            faces[i].material = stockMirror;
    }
}

std::vector<SourceFace> readCabinFaces(const MODEL& model, const unsigned char* polygons,
                                      const SVECTOR* vertices, const Bounds& body, float metre, Bounds& sideWindows) {
    std::vector<SourceFace> faces(model.num_polys);
    std::array<bool,MAX_DENTING_VERTS> windowMount{};
    const float halfWidth = (body.hi.x-body.lo.x)*.5f;
    const float mirrorSize = .4f*halfWidth;
    for (auto& face : faces) {
        const auto* poly = polygons;
        const int type = *poly & 31;
        polygons += PolySizes[type];
        if (type != 0 && type != 1 && (type < 18 || type > 23)) continue;
        const auto* ids = poly + (type == 0 || type == 18 ? 1 : 4);
        const int count = 3 + (type & 1);
        if (*std::max_element(ids,ids+count) >= model.num_vertices) continue;
        face = {ids,count,solid};
        if (type < 20 || poly[1] >= tpage_amount || !texturename_buffer ||
            !tpage_ids[poly[1]] || poly[2] >= tpage_texamts[poly[1]]) continue;
        const char* name = texturename_buffer + tpage_ids[poly[1]][poly[2]].nameoffset;
        Bounds pane;
        float centreX = 0;
        for (int j=0; j<count; ++j) {
            pane.include(position(vertices[ids[j]]));
            centreX += vertices[ids[j]].vx;
        }
        const Point a=position(vertices[ids[0]]), b=position(vertices[ids[1]]), c=position(vertices[ids[2]]);
        const Point normal=cross(b-a,c-a);
        face.material = glassPane(name,normal,centreX);
        // In Chicago and Rio the front door window uses a door texture.
        // The shallow strip above it shares the texture and stays opaque.
        if (tallCabin(body.hi.z-body.lo.z,pane.hi.y-pane.lo.y,metre) &&
            (!std::strcmp(name,"SDRTOP") || !std::strcmp(name,"DOOR")) &&
            std::abs(normal.x)>std::abs(normal.z))
            face.material = centreX>0 ? sideA : sideB;
        if (face.material != solid && pane.span() > mirrorSize) {
            for (int j=0; j<count; ++j)
                if (std::abs(vertices[ids[j]].vx) > .5f*halfWidth) windowMount[ids[j]] = true;
        }
    }
    markMirrorAttachments(faces,vertices,model.num_vertices,windowMount,mirrorSize);
    // The Chicago truck shares glass with its visor and the panels below the
    // sill. Keep the upper windshield triangles that join the main opening.
    for (const auto& face : faces)
        if (face.material == sideA || face.material == sideB)
            for (int i=0; i<face.count; ++i) sideWindows.include(position(vertices[face.vertices[i]]));
    if (sideWindows.valid()) {
        const float header = sideWindows.lo.y + .25f * (sideWindows.hi.y - sideWindows.lo.y);
        const float sill = sideWindows.hi.y - 2;
        std::array<bool,MAX_DENTING_VERTS> mainPane{};
        for (const auto& face : faces) {
            if (face.material != front) continue;
            Bounds bounds;
            for (int i=0; i<face.count; ++i) bounds.include(position(vertices[face.vertices[i]]));
            if (bounds.lo.y < sill && bounds.hi.y > header)
                for (int i=0; i<face.count; ++i) mainPane[face.vertices[i]] = true;
        }
        for (auto& face : faces) {
            if (face.material != front) continue;
            const bool belowSill = std::all_of(face.vertices,face.vertices+face.count,[&](int i) {
                return vertices[i].vy >= sill;
            });
            const bool joined = std::any_of(face.vertices,face.vertices+face.count,[&](int i) { return mainPane[i]; });
            if (belowSill || !joined) face.material = solid;
        }
    }
    return faces;
}
}

// Build the window outlines before the spooler reuses the source polygons.
// Keep indices into the resident mesh so the outlines follow the dented body.
void prepare(int slot, MODEL& model, const CAR_MODEL& bodyMesh, const unsigned char* polygons) {
    auto& cab = cabins[slot];
    Windscreen::forget(cab.glass);
    cab = {};
    const auto* vertices = GET_MODEL_DATA(SVECTOR,&model,vertices);
    if (!model.num_vertices || model.num_vertices > MAX_DENTING_VERTS) return;
    Bounds body, windscreen, rearWindow, sideWindows;
    for (int i=0; i<model.num_vertices; ++i) body.include(position(vertices[i]));
    cab.halfWidth = (body.hi.x-body.lo.x)*.5f;
    const float metre = DriveView::firstPersonScale * CityUnitsPerMetre(GameLevel);
    const auto faces = readCabinFaces(model,polygons,vertices,body,metre,sideWindows);
    struct Edge { int count{}; Point inward{}; };
    std::map<std::array<int,3>,Edge> edges;
    for (const auto& face : faces) {
        const Pane pane = face.material;
        if (pane == solid || pane == stockMirror) continue;
        const auto* ids = face.vertices;
        const int count = face.count;
        Point centre{};
        for (int j=0; j<count; ++j) centre = centre + position(vertices[ids[j]])*(1.f/count);
        for (int j=0; j<count; ++j) {
            const int u=ids[j], v=ids[(j+1)%count];
            const Point p=position(vertices[u]), line=position(vertices[v])-p;
            cab.windows.include(p);
            if (pane == front) windscreen.include(p);
            if (pane == rear) rearWindow.include(p);
            const float length2 = dot(line,line);
            if (length2 < 1) continue;
            auto& edge = edges[{pane,std::min(u,v),std::max(u,v)}];
            ++edge.count;
            const Point inward = centre-p - line*(dot(centre-p,line)/length2);
            if (edge.count == 1) edge.inward = inward*(1.f/std::sqrt(std::max(1.f,dot(inward,inward))));
        }
    }
    if (!windscreen.valid()) return;
    cab.body = &bodyMesh;
    auto keepSolid = [&](const CAR_POLY* triangles, int count, std::vector<int>& indices) {
        for (int i=0; i<count; ++i) {
            const unsigned original = triangles[i].originalindex;
            if (original >= faces.size()) continue;
            const auto& face = faces[original];
            if (face.count && face.material == solid) indices.push_back(i);
        }
    };
    keepSolid(bodyMesh.pGT3, bodyMesh.numGT3, cab.gouraud);
    keepSolid(bodyMesh.pFT3, bodyMesh.numFT3, cab.textured);
    keepSolid(bodyMesh.pB3, bodyMesh.numB3, cab.flat);
    const Point span = windscreen.hi-windscreen.lo;
    cab.floor = body.hi.y;
    if (span.x > 1 && span.y > 1) {
        // Pane coordinates are in windscreen widths. Account for the rake
        // so a circular sweep on the glass projects as an arc from the seat.
        cab.glass.height = std::hypot(span.y,span.z)/span.x;
        auto uv = [&](int i) -> Windscreen::UV {
            const Point p=position(vertices[i]);
            const float u=(p.x-windscreen.lo.x)/span.x;
            return {GameLevel == CITY_NEWCASTLE ? 1.f-u : u,(windscreen.hi.y-p.y)*cab.glass.height/span.y};
        };
        for (const auto& face : faces) {
            if (face.material != front) continue;
            const auto* v=face.vertices;
            for (int i=2; i<face.count; ++i)
                cab.glass.add({v[0],v[i-1],v[i]},uv(v[0]),uv(v[i-1]),uv(v[i]));
        }
        cab.glass.fitWipers();
    }
    // Measure from the top of the windscreen. A short cab limits how far
    // the driver's head can move towards the back of the side windows.
    float back = sideWindows.valid() ? sideWindows.hi.z : body.hi.z;
    if (rearWindow.valid() && rearWindow.lo.z > windscreen.hi.z)
        back = std::min(back, rearWindow.lo.z);
    const float setback = std::clamp((back-windscreen.hi.z)*.42f, 0.f, cab.halfWidth*.60f);
    cab.seat = {windscreen.lo.x+span.x*.72f, windscreen.lo.y+span.y*.43f, windscreen.hi.z+setback};
    const int side=driverSide(1);
    float mountDistance=1e10f, topDistance=1e10f;
    for (const auto& [key,edge] : edges) {
        if (key[0]!=front || edge.count!=1) continue;
        for (int v : {key[1],key[2]}) {
            const Point p=position(vertices[v]);
            const float top=std::abs(p.x)+2*(p.y-windscreen.lo.y);
            if (top<topDistance) {
                topDistance=top;
                cab.interior.mount={0,p.y,p.z};
            }
            const float distance=std::abs((side>0 ? windscreen.hi.x : windscreen.lo.x)-p.x)
                +std::abs(windscreen.hi.y-p.y);
            if (distance<mountDistance && side*p.x>.45f*cab.halfWidth) {
                mountDistance=distance;
                cab.wing.mount=p;
            }
        }
    }
    float nearestCowl = windscreen.lo.z;
    // Give adjoining strips a shared inner corner, including where the
    // windscreen changes slope between its centre and the sides.
    const float width = cab.halfWidth*.024f;
    std::map<std::array<int,2>,Point> corners;
    for (const auto& [key,edge] : edges) {
        if (edge.count != 1) continue;
        for (int vertex : {key[1],key[2]}) {
            auto& sum = corners[{key[0],vertex}];
            sum = sum + edge.inward;
        }
    }
    struct Neighbour { int vertex; Point inward, here, there; bool divider; };
    std::map<std::array<int,2>,std::vector<Neighbour>> joints;
    for (const auto& entry : edges) {
        const auto& key = entry.first;
        const Edge& edge = entry.second;
        const int pane=key[0], a=key[1], b=key[2];
        const Point p=position(vertices[a]), q=position(vertices[b]);
        // Side window textures sometimes span two panes. Retain the upright at
        // a full-height mesh seam, never the diagonal splitting a textured quad.
        const bool mullion = pane >= sideA && std::abs(p.y-q.y)>span.y*.58f &&
                             std::abs(p.z-q.z)<std::abs(p.y-q.y)*.20f;
        if (edge.count != 1 && !mullion) continue;
        const bool dash = pane == front && std::min(p.y,q.y)>windscreen.lo.y+span.y*.60f &&
                          std::abs(p.x-q.x)>std::abs(p.y-q.y);
        if (dash) nearestCowl = std::max({nearestCowl,p.z,q.z});
        auto inset = [&](int v) {
            if (edge.count != 1) return edge.inward*(width*.5f);
            const auto sum = corners.at({pane,v});
            return sum*(width/std::max(.5f,dot(sum,edge.inward)));
        };
        const bool divider = edge.count != 1;
        const Point insetA = inset(a), insetB = inset(b);
        cab.rims.push_back({a,b,insetA,insetB,dash,divider});
        joints[{pane,a}].push_back({b,edge.inward,insetA,insetB,divider});
        joints[{pane,b}].push_back({a,edge.inward,insetB,insetA,divider});
    }
    const float eyeToCowl = cab.seat.z-windscreen.lo.z;
    const float clearDepth = std::max(0.f,cab.seat.z-nearestCowl);
    const float reach = std::min({.56f*eyeToCowl,.92f*cab.halfWidth,.70f*clearDepth});
    // A 40 cm rim at the seated VR scale, smaller where the dash limits reach.
    const float rimRadius = .20f * metre;
    cab.wheelRadius = std::min({rimRadius,.34f*cab.halfWidth,.47f*reach});
    // Fit the seat and column along model Z. The wheel height, diameter
    // and dashboard still follow the original windscreen geometry.
    const auto fit = fitSeat(setback, reach, metre);
    cab.seat.z -= fit.advance;
    cab.wheelCentre = {cab.seat.x, cab.seat.y+.94f*cab.wheelRadius+
        .58f*(windscreen.hi.y-cab.seat.y)*reach/std::max(1.f,eyeToCowl), cab.seat.z-fit.wheelReach};
    // The ends of a curved dash can be much closer than its centre. Reserve
    // space for the tilted rim and attach the column under the dash lip.
    cab.dashDepth = std::clamp(clearDepth-reach-.45f*cab.wheelRadius-2.f,0.f,.40f*cab.halfWidth);
    const float columnDepth = cab.wheelCentre.z-windscreen.lo.z-cab.dashDepth;
    cab.columnLength = columnDepth/(.94f*std::max(1.f,cab.wheelRadius))+.2f;

    const Point neutral=neutralSeat(cab);
    const float w=cab.halfWidth;
    if (mountDistance<1e10f) {
        const bool truck=tallCabin(body.hi.z-body.lo.z,span.y,metre);
        cab.wing.centre=cab.wing.mount+Point{side*.185f,-.105f,.044f}*w;
        if (truck) cab.wing.centre.y=neutral.y+.16f*metre;
        cab.wing.normal=unit(unit(neutral-cab.wing.centre)+unit({side*.19f,.018f,1}));
        buildMirror(cab.wing,truck ? truckMirror : wingMirror,metre,w);
    }
    // Hang the interior mirror below the header on the cabin side of the windscreen.
    cab.interior.centre=cab.interior.mount+Point{0,.105f,.10f}*w;
    // Aim below the horizon so a car pulling up behind stays in the glass.
    cab.interior.normal=unit(unit(neutral-cab.interior.centre)+unit({0,.033f,1}));
    buildMirror(cab.interior,interiorMirror,metre,w);
    // Place the shared capture just beyond the boot so the player's roof
    // cannot obscure the middle mirror or the inner edge of the wing mirror.
    cab.capture={0,neutral.y,body.hi.z+1};

    // Round convex corners of each opening, including both sides of a
    // centre pillar. Straight seams and diagonals within a pane stay open.
    for (const auto& [key,neighbours] : joints) {
        const int vertex = key[1];
        const Point p = position(vertices[vertex]);
        for (size_t i=0; i<neighbours.size(); ++i) {
            for (size_t j=i+1; j<neighbours.size(); ++j) {
                const auto& a = neighbours[i];
                const auto& b = neighbours[j];
                const Point da = position(vertices[a.vertex])-p, db = position(vertices[b.vertex])-p;
                const float la = std::sqrt(dot(da,da)), lb = std::sqrt(dot(db,db));
                const float cosine = dot(da,db)/(la*lb);
                // Changes of slope along a sill are part of the lower rail.
                // Only round the joint where a pillar actually meets that rail.
                const bool lower = p.y > windscreen.lo.y + span.y*.55f;
                if (cosine < -.85f || cosine > .92f ||
                    (lower && std::max(std::abs(da.y)/la,std::abs(db.y)/lb)<.32f)) continue;
                const float sa = a.divider && dot(a.inward,db)<0 ? -1.f : 1.f;
                const float sb = b.divider && dot(b.inward,da)<0 ? -1.f : 1.f;
                if (sa*dot(a.inward,db)<.18f*lb || sb*dot(b.inward,da)<.18f*la) continue;

                // Intersect the actual inside edges of the two strips. The
                // divider has a separate glass edge on each side of its centre.
                const Point a0=a.here*sa, b0=b.here*sb;
                const Point u=da+a.there*sa-a0, v=db+b.there*sb-b0;
                const Point normal=cross(u,v);
                const float area2=dot(normal,normal);
                if (area2<1.f) continue;
                const Point inside = a0+u*(dot(cross(b0-a0,v),normal)/area2);
                const float radius = cab.halfWidth*(lower ? .055f : .10f);
                const float tangent = std::min({radius*std::sqrt((1+cosine)/(1-cosine)),la*.28f,lb*.28f});
                cab.corners.push_back({vertex,a.vertex,b.vertex,inside,a.there*sa,b.there*sb,
                    tangent/std::sqrt(dot(u,u)),tangent/std::sqrt(dot(v,v))});
            }
        }
    }
}

bool available(const CAR_DATA& car) {
    const int slot = car.ap.model;
    if (slot < 0 || slot >= MAX_CAR_RESIDENT_MODELS) return false;
    const auto* source = gCarCleanModelPtr[slot] ? gCarCleanModelPtr[slot] : gCarLowModelPtr[slot];
    const auto& body = gCarCleanModelPtr[slot] ? NewCarModel[slot] : NewLowCarModel[slot];
    // The spooler relocates the source model and DrawCar swaps in dented vertices.
    // The compiled face lists belong to the same resident slot throughout.
    return source && cabins[slot].body == &body && (body.numGT3 || body.numFT3 || body.numB3);
}

VECTOR eye(const CAR_DATA& car) {
    const auto w=world(car,neutralSeat(cabins[car.ap.model]));
    return {int(std::lround(w.x)), int(std::lround(w.y)), int(std::lround(w.z))};
}

static bool visible(const Mirror& mirror) {
    return mirror.radius > 0 && !outsidePlanes(local.project(mirror.centre),mirror.radius*local.scale);
}

void placeMirrorCamera(const CAR_DATA& car) {
    const auto& cab=cabins[car.ap.model];
    const Point w=world(car,cab.capture);
    camera_position={int(std::lround(w.x)),int(std::lround(w.y)),int(std::lround(w.z))};
    camera_matrix=car.hd.drawCarMat;
}

void stepSteering(bool firstTick) {
    if (!subject) { steering = {}; return; }
    const float target=subject->wheel_angle;
    if (firstTick || steering.car!=subject || steering.model!=subject->ap.model) {
        steering={subject,subject->ap.model,target,target};
        return;
    }
    steering.previous=steering.current;
    steering.current+=std::clamp((target-steering.current)*.42f,-42.f,42.f);
}

static Point carAxes(const CAR_DATA& car, Point direction) {
    const auto& m = car.hd.drawCarMat.m;
    auto axis = [&](int j) { return (m[0][j]*direction.x + m[1][j]*direction.y + m[2][j]*direction.z)/ONE; };
    return {axis(0),axis(1),axis(2)};
}

static Point modelEye(const CAR_DATA& car, const VECTOR& eye) {
    const Point delta{float(eye.vx-car.hd.where.t[0]),float(eye.vy+car.hd.where.t[1]),float(eye.vz-car.hd.where.t[2])};
    return (carAxes(car,delta)-position(car.ap.carCos->cog))*(ActiveCheats.cheat13 ? 2.f : 1.f);
}

void stepRain(const CAR_DATA* car, int intensity, bool firstTick) {
    if (car && intensity >= 0 && QuestRainSurfaceY(car->hd.where.t[0], car->hd.where.t[2]) < -car->hd.where.t[1])
        intensity = -1;
    Windscreen::step(car && available(*car) ? &cabins[car->ap.model].glass : nullptr,
                     car ? car->id : -1,intensity,firstTick);
}

bool sheltersRain(const CAR_DATA& car, const Point& head, const Point& tail) {
    const auto& cab=cabins[car.ap.model];
    const auto cog=position(car.ap.carCos->cog);
    const float scale=ActiveCheats.cheat13 ? .5f : 1.f;
    const Point origin{float(car.hd.where.t[0]),float(-car.hd.where.t[1]),float(car.hd.where.t[2])};
    const Point p=carAxes(car,head-origin)-cog, q=carAxes(car,tail-origin)-cog;
    // Include both ends and the width of the streak, even when viewed through
    // a side window. This conservative box also shelters the space below the sill.
    return std::max(p.x,q.x)>=cab.windows.lo.x*scale-5 && std::min(p.x,q.x)<=cab.windows.hi.x*scale+5 &&
           std::max(p.y,q.y)>=cab.windows.lo.y*scale-5 && std::min(p.y,q.y)<=cab.floor*scale+5 &&
           std::max(p.z,q.z)>=cab.windows.lo.z*scale-5 && std::min(p.z,q.z)<=cab.windows.hi.z*scale+5;
}

bool inCabin(const CAR_DATA& car, const VECTOR& eye) {
    const auto& bounds = cabins[car.ap.model].windows;
    const Point p = modelEye(car,eye);
    return p.x >= bounds.lo.x && p.x <= bounds.hi.x && p.y >= bounds.lo.y && p.y <= bounds.hi.y &&
           p.z >= bounds.lo.z && p.z <= bounds.hi.z;
}

bool placeEye(const CAR_DATA& car, float yaw, const DriveView& tracking, bool flying) {
    // Both the seat and the body follow the same suspension. Compose the
    // game look direction and tracked eye in model space, before the integer
    // world camera used for streets and collision queries.
    local.lens=GetPresentationLightView();
    local.scale=ActiveCheats.cheat13 ? .5f : 1.f;
    const float angle = yaw * (6.28318530718f / 4096.f);
    const float c = std::cos(angle), s = std::sin(angle);
    const Point right{c,0,s}, down{0,1,0}, forward{-s,0,c};
    const Point offset = right*tracking.offset[0] + down*tracking.offset[1] + forward*tracking.offset[2];
    const auto& cab = cabins[car.ap.model];
    local.eye = neutralSeat(cab) + offset*(CityUnitsPerMetre(GameLevel)/local.scale);
    for (int i=0; i<3; ++i)
        local.row[i] = right*tracking.rotation[0][i] + down*tracking.rotation[1][i] + forward*tracking.rotation[2][i];
    if (flying) {
        // During a flight the eye can be anywhere between the panes. Project
        // the shell from the same tracked world pose that renders the street.
        local.eye = modelEye(car,camera_position);
        for (int j = 0; j < 3; ++j)
            local.row[j] = carAxes(car,{camera_matrix.m[0][j]/float(ONE),camera_matrix.m[1][j]/float(ONE),
                                        camera_matrix.m[2][j]/float(ONE)});
    }
    local.wingVisible = visible(cab.wing);
    local.interiorVisible = visible(cab.interior);
    return local.wingVisible || local.interiorVisible;
}

bool hasSilhouette() { return !silhouette.empty(); }

void drawSilhouette() {
    QuestDrawCabinSilhouette(silhouette);
    silhouette.clear();
}

void drawWindscreen() {
    QuestDrawWindscreen(wetGlass);
}

void draw(CAR_DATA& car, float fraction) {
    silhouette.clear();
    wetGlass.clear();
    batchSilhouette = QuestPrepareCabinSilhouette();
    const int slot = car.ap.model;
    auto& cab = cabins[slot];
    auto* source = gCarCleanModelPtr[slot];
    const bool full = source != nullptr;
    if (!full) source = gCarLowModelPtr[slot];
    if (!source || source->num_vertices > MAX_DENTING_VERTS) return;
    const auto& body = full ? NewCarModel[slot] : NewLowCarModel[slot];
    auto* vertices = full ? gTempCarVertDump[car.id] : GET_MODEL_DATA(SVECTOR,source,vertices);
    std::array<Point,MAX_DENTING_VERTS> points;
    for (int i=0; i<source->num_vertices; ++i) points[i] = local.project(position(vertices[i]));
    const bool seesGlass = std::any_of(cab.glass.faces.begin(),cab.glass.faces.end(),[&](const Windscreen::Triangle& face) {
        const auto& i=face.vertex;
        return !(outsideEye(points[i[0]]) & outsideEye(points[i[1]]) & outsideEye(points[i[2]]));
    });
    if (seesGlass) {
        // Keep the wet surface outside the rubber seals and the interior mirror.
        const Point outside = local.project({0,0,-2})-local.project({});
        Windscreen::project(cab.glass,points.data(),outside,fraction,wetGlass,
                            [](Point a, Point b, Point c) { lining(a,b,c,c,5); });
    }

    // From the seat both sides of the shell are visible. The outward-facing
    // triangles go through the ordinary car paint, palette and damage renderer.
    static std::vector<CAR_POLY> exterior[3];
    auto split = [&](const CAR_POLY* faces, const std::vector<int>& indices, std::vector<CAR_POLY>& out) {
        out.clear();
        for (int i : indices) {
            const auto& f = faces[i];
            const unsigned idx=f.vindices;
            const unsigned ia=idx&255, ib=(idx>>8)&255, ic=(idx>>16)&255;
            const auto a=points[ia], b=points[ib], c=points[ic];
            if (std::max({a.z,b.z,c.z})<=0) continue;
            if (dot(a,cross(b-a,c-a))>0) out.push_back(f);
            else lining(a,b,c,c);
        }
    };
    split(body.pGT3,cab.gouraud,exterior[0]);
    split(body.pFT3,cab.textured,exterior[1]);
    split(body.pB3,cab.flat,exterior[2]);
    CAR_MODEL shell{int(exterior[1].size()),exterior[1].data(),int(exterior[0].size()),exterior[0].data(),
                    int(exterior[2].size()),exterior[2].data(),vertices,gTempCarVertDump[car.id]};
    MATRIX matrix{};
    for (int i=0;i<3;++i) {
        const auto r=local.row[i]*(local.scale*ONE);
        matrix.m[i][0]=std::lround(r.x); matrix.m[i][1]=std::lround(r.y); matrix.m[i][2]=std::lround(r.z);
    }
    DrawCarBodyFromSeat(car,shell,full,matrix,local.project({}));
    for (const auto& rim : cab.rims) {
        const Point a=position(vertices[rim.a]), b=position(vertices[rim.b]);
        const auto innerA = local.project(a+rim.insetA), innerB = local.project(b+rim.insetB);
        const auto outerA = rim.divider ? points[rim.a]*2-innerA : points[rim.a];
        const auto outerB = rim.divider ? points[rim.b]*2-innerB : points[rim.b];
        lining(outerA,outerB,innerB,innerA);
        if (rim.dash) {
            // Start each panel at the real windscreen/bonnet joint. The dash
            // slopes down towards the seat, leaving the painted bonnet in view.
            const Point lip{0,cab.halfWidth*.09f,cab.dashDepth}, drop{0,cab.halfWidth*.80f,0};
            // The paint uses fixed-point GTE vertices. Overlap its edge with
            // a raised rubber seal so rounding cannot expose slivers of bonnet.
            const Point seal{0,-.014f*cab.halfWidth,0};
            const auto frontA=local.project(a+rim.insetA*.4f+seal), frontB=local.project(b+rim.insetB*.4f+seal);
            const auto la=local.project(a+lip+seal), lb=local.project(b+lip+seal);
            lining(frontA,frontB,lb,la);
            lining(la,lb,local.project(b+lip+drop),local.project(a+lip+drop));
        }
    }
    for (const auto& corner : cab.corners) {
        const Point inner = local.project(position(vertices[corner.vertex])+corner.inset);
        const Point first = (local.project(position(vertices[corner.first])+corner.firstInset)-inner)*corner.alongFirst;
        const Point second = (local.project(position(vertices[corner.second])+corner.secondInset)-inner)*corner.alongSecond;
        // Close the wedges where the two bevels join a sloping pillar. Each
        // arc is tangent to its own pane, including at a shared divider.
        const Point joint=points[corner.vertex];
        lining(joint,inner+first,inner,inner);
        lining(joint,inner,inner+second,inner+second);
        Point previous = inner+first;
        constexpr int segments = 4;
        for (int i=1; i<=segments; ++i) {
            const float t = float(i)/segments, u = 1.f-t;
            const Point next = inner+first*(u*u)+second*(t*t);
            lining(inner,previous,next,next);
            previous = next;
        }
    }
    drawWheel(cab,fraction);
    if (local.wingVisible) drawMirror(cab,cab.wing);
    if (local.interiorVisible) drawMirror(cab,cab.interior);
}
}
