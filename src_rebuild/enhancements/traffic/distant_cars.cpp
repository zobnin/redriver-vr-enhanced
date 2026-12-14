#include <algorithm>
#include <array>
#include <cmath>
#include "driver2.h"
#include "C/camera.h"
#include "C/cars.h"
#include "C/cosmetic.h"
#include "C/draw.h"
#include "C/glaunch.h"
#include "C/main.h"
#include "C/mission.h"
#include "C/system.h"
#include "C/texture.h"
#include "distant_cars.h"
#include "actor_appearance.h"
#include "scenery.h"
#include "lighting.h"
#include "world_quad.h"

namespace {
using Point = QuestEyePoint;

struct CarView {
    float axes[3][3];
    Point origin;

    CarView(const MATRIX& modelToEye, const VECTOR& translation)
        : origin{float(translation.vx), float(translation.vy), float(translation.vz)} {
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                axes[i][j] = modelToEye.m[i][j] / float(ONE);
    }
    CarView(const VECTOR_NOPAD& centre, const MATRIX& body) {
        const float dx = centre.vx - camera_position.vx, dy = centre.vy - camera_position.vy,
                    dz = centre.vz - camera_position.vz;
        float t[3];
        for (int i = 0; i < 3; ++i) {
            const auto& r = inv_camera_matrix.m[i];
            t[i] = (r[0] * dx + r[1] * dy + r[2] * dz) / ONE;
            for (int j = 0; j < 3; ++j)
                axes[i][j] =
                    (r[0] * body.m[0][j] + r[1] * body.m[1][j] + r[2] * body.m[2][j]) / float(ONE * ONE);
        }
        origin = {t[0], t[1], t[2]};
    }

    Point point(float x, float y, float z) const {
        auto dot = [&](int i) { return x * axes[i][0] + y * axes[i][1] + z * axes[i][2]; };
        return {origin.x + dot(0), origin.y + dot(1), origin.z + dot(2)};
    }
};

bool frontFacing(const Point& a, const Point& b, const Point& c) {
    const float bx = b.x - a.x, by = b.y - a.y, bz = b.z - a.z;
    const float cx = c.x - a.x, cy = c.y - a.y, cz = c.z - a.z;
    return a.x * (by * cz - bz * cy) + a.y * (bz * cx - bx * cz) + a.z * (bx * cy - by * cx) > 0;
}

// These packets carry eye coordinates through PsyCross without narrowing to a PSX short.
// CPU backface rejection also keeps the cost proportional to the visible half of the body.
void face(int owner, const Point& a, const Point& b, const Point& c, const Point& d, unsigned page,
          unsigned clut, unsigned ua, unsigned ub, unsigned uc, unsigned ud, int colour,
          bool twoSided = false, unsigned short marker = 0) {
    if (std::max({a.z, b.z, c.z, d.z}) < 32)
        return;
    if (!twoSided && !frontFacing(a, b, c))
        return;
    auto& q = QuestAddWorldQuad(current->ot + std::clamp(int((a.z + b.z + c.z + d.z) / 32), 1, OTSIZE - 3));
    QuestSetCarShadowOwner(&q.tag, owner);
    if (marker) q.tag.pgxp_index = marker | QuestAppearance::drawing;
    q.points[0] = a;
    q.points[1] = b;
    q.points[2] = c;
    q.points[3] = d;
    const unsigned uv[] = {ua, ub, uc, ud};
    for (int i = 0; i < 4; ++i) {
        q.uv[i][0] = uv[i];
        q.uv[i][1] = uv[i] >> 8;
    }
    q.tpage = page;
    q.clut = clut;
    q.tag.pad0 = colour;
    q.tag.pad1 = colour >> 8;
    q.tag.pad2 = colour >> 16;
}

// Axle parts are in car space. The axle ends pivot with the suspension and the
// steered wheels, while the spring hangers and the gearbox stay on the chassis.
// A coarse housing uses every other point of the close tyre profile.
constexpr float circle[][2] = {
    {-1, 0}, {-.92388f, -.38268f}, {-.70711f, -.70711f}, {-.38268f, -.92388f},
    {0, -1}, {.38268f, -.92388f}, {.70711f, -.70711f}, {.92388f, -.38268f},
    {1, 0}, {.92388f, .38268f}, {.70711f, .70711f}, {.38268f, .92388f},
    {0, 1}, {-.38268f, .92388f}, {-.70711f, .70711f}, {-.92388f, .38268f}
};

struct Hub {
    float x, y, z;
};

struct AxleMesh {
    const CarView& view;
    int owner, ambient;

    void panel(Point a, Point b, Point c, Point d, float light) const {
        const int grey = std::clamp(int(ambient * light), 0, 255);
        face(owner, a, b, c, d, questFlatPage, 0, 0, 0, 0, 0, grey * 0x010101);
    }

    template<size_t N = 8>
    std::array<Point, N> section(Hub hub, float height, float depth, float sn = 0, float cs = 1) const {
        std::array<Point, N> ring;
        for (size_t i = 0; i < ring.size(); ++i) {
            const auto& p = circle[i * std::size(circle) / N];
            const float dz = p[1] * depth;
            ring[i] = view.point(hub.x + sn * dz, hub.y + p[0] * height, hub.z + cs * dz);
        }
        return ring;
    }

    template<size_t N>
    void join(const std::array<Point, N>& left, const std::array<Point, N>& right, float brightness = 1.f) const {
        constexpr float shade[] = {.42f, .31f, .22f, .16f, .17f, .25f, .36f, .46f};
        for (size_t i = 0; i < left.size(); ++i) {
            const size_t j = (i + 1) % left.size();
            panel(left[i], right[i], right[j], left[j], shade[i * std::size(shade) / N] * brightness);
        }
    }

    template<size_t N>
    void cap(const std::array<Point, N>& ring, bool right, float shade) const {
        for (size_t i = 1; i + 2 < ring.size(); i += 2) {
            if (right)
                panel(ring[0], ring[i + 2], ring[i + 1], ring[i], shade);
            else
                panel(ring[0], ring[i], ring[i + 1], ring[i + 2], shade);
        }
    }

    // Map the original spinning rim artwork onto the circular end of the
    // tread. A separate rectangular PSX wheel face can stick through the
    // shoulders and give one tyre two outlines when viewed from behind.
    template<size_t N>
    void rim(const std::array<Point, N>& ring, Point centre, const CarWheelMesh& wheel,
             int wheelNumber, int side, float radius) const {
        // All sectors lie on one plane. Reject its hidden side before mapping UVs.
        if (!frontFacing(centre, ring[side], ring[1 - side])) return;
        const auto& f = (GET_MODEL_DATA(POLYFT4, wheel.model, poly_block))[side];
        const auto& a = wheel.vertices[f.v0];
        const auto& b = wheel.vertices[f.v1];
        const auto& d = wheel.vertices[f.v3];
        const float by = b.vy - a.vy, bz = b.vz - a.vz, dy = d.vy - a.vy, dz = d.vz - a.vz;
        const float determinant = by * dz - bz * dy;
        if (!determinant) return;
        const auto uv = [&](float y, float z) {
            const float u = ((y - a.vy) * dz - (z - a.vz) * dy) / determinant;
            const float v = (by * (z - a.vz) - bz * (y - a.vy)) / determinant;
            // Keep the disc's two UV triangles, including mirrored half rims.
            const float t = std::max(0.f, u + v - 1.f);
            const auto coord = [&](int a, int b, int c, int d) {
                return unsigned(std::clamp(std::lround(a + u*(b-a) + v*(d-a) + t*(a-b+c-d)), 0L, 255L));
            };
            return coord(f.uv0.u, f.uv1.u, f.uv2.u, f.uv3.u) |
                  (coord(f.uv0.v, f.uv1.v, f.uv2.v, f.uv3.v) << 8);
        };
        const unsigned page = texture_pages[f.texture_set], clut = texture_cluts[f.texture_set][f.texture_id];
        const unsigned light = CarWheelColour(wheelNumber, side), mid = uv(0, 0);
        unsigned prevUV = uv(-radius, 0);
        for (size_t i = 0; i < N; ++i) {
            const size_t j = (i + 1) % N;
            const auto& p = circle[j * std::size(circle) / N];
            const unsigned nextUV = uv(p[0] * radius, p[1] * radius);
            if (side == 0)
                face(owner, centre, ring[i], ring[j], ring[j], page, clut, mid, prevUV, nextUV, nextUV, light, true);
            else
                face(owner, centre, ring[j], ring[i], ring[i], page, clut, mid, nextUV, prevUV, prevUV, light, true);
            prevUV = nextUV;
        }
    }

    template<size_t N, class Along>
    void tyre(const Along& along, float left, float right, float radius, float sn, float cs,
              const CarWheelMesh& wheel, int wheelNumber) const {
        const float shoulder = radius * .94f;
        const auto sideL = section<N>(along(left), shoulder, shoulder, sn, cs);
        const auto sideR = section<N>(along(right), shoulder, shoulder, sn, cs);
        const auto treadL = section<N>(along(left * .78f), radius, radius, sn, cs);
        const auto treadR = section<N>(along(right * .78f), radius, radius, sn, cs);
        // The bearing stays hidden behind transparent texels in the disc art.
        cap(section(along(left * .92f), shoulder, shoulder, sn, cs), false, .075f);
        cap(section(along(right * .92f), shoulder, shoulder, sn, cs), true, .075f);
        join(sideL, treadL, .32f);
        join(treadL, treadR, .39f);
        join(treadR, sideR, .32f);
        const auto centre = [&](float x) {
            const auto p = along(x);
            return view.point(p.x, p.y, p.z);
        };
        rim(sideL, centre(left), wheel, wheelNumber, 0, shoulder);
        rim(sideR, centre(right), wheel, wheelNumber, 1, shoulder);
    }

    Hub wheelSocket(Hub hub, float wheel, float sn, float cs, bool close,
                    const CarWheelMesh& posed, int wheelNumber) const {
        // The disc mesh supplies the two sidewall planes in the city's own units.
        const auto [leftX, rightX] = std::minmax(posed.vertices[0].vx, posed.vertices[4].vx);
        const auto along = [&](float x) { return Hub{hub.x + x * cs, hub.y, hub.z - x * sn}; };
        if (view.origin.z < wheel * 45.f)
            tyre<16>(along, leftX, rightX, wheel, sn, cs, posed, wheelNumber);
        else
            tyre<8>(along, leftX, rightX, wheel, sn, cs, posed, wheelNumber);

        const bool towardRight = hub.x < 0;
        const float inside = towardRight ? rightX : leftX;
        if (!close)
            return along(inside);
        const float depth = wheel * (towardRight ? .25f : -.25f);
        const auto flange = section(along(inside), wheel * .37f, wheel * .37f, sn, cs);
        const auto bearing = section(along(inside + depth), wheel * .21f, wheel * .21f, sn, cs);
        if (towardRight)
            join(flange, bearing, .75f);
        else
            join(bearing, flange, .75f);
        cap(bearing, towardRight, .20f);
        return along(inside + depth * .88f);
    }

    // The stamped rear cover has a raised lip and a domed face. Lighting the
    // bevel separately keeps the circular outline visible under a flat bed.
    void differentialCover(Hub centre, float wheel, int rearward) const {
        constexpr float outline[][2] = {{0, -1},       {-.5f, -.866f}, {-.866f, -.5f}, {-1, 0},
                                        {-.866f, .5f}, {-.5f, .866f},  {0, 1},         {.5f, .866f},
                                        {.866f, .5f},  {1, 0},         {.866f, -.5f},  {.5f, -.866f}};
        constexpr size_t count = std::size(outline);
        Point lip[count], dome[count];
        const auto point = [&](float x, float y, float z) {
            return view.point(centre.x + rearward * x * wheel, centre.y + (y + .025f) * wheel,
                              centre.z + rearward * z * wheel);
        };
        for (size_t i = 0; i < count; ++i) {
            lip[i] = point(outline[i][0] * .48f, outline[i][1] * .45f, .42f);
            dome[i] = point(outline[i][0] * .38f, outline[i][1] * .35f, .535f);
        }
        const auto boss = point(0, 0, .615f);
        for (size_t i = 0; i < count; ++i) {
            const size_t j = (i + 1) % count;
            const float light = -(outline[i][1] + outline[j][1]) * .5f + (outline[i][0] + outline[j][0]) * .23f;
            panel(lip[i], lip[j], dome[j], dome[i], .33f + .14f * light);
            panel(dome[i], dome[j], boss, boss, .29f + .056f * light);
        }
    }

    // A short longitudinal section for either a flat spring or the rounder
    // propeller shaft. Winding follows increasing model Z.
    void longitudinal(Hub a, Hub b, float halfWidth, float halfHeight) const {
        if (a.z > b.z)
            std::swap(a, b);
        const Hub ends[] = {a, b};
        Point rim[2][4];
        for (int i = 0; i < 2; ++i) {
            const auto& p = ends[i];
            rim[i][0] = view.point(p.x - halfWidth, p.y - halfHeight, p.z);
            rim[i][1] = view.point(p.x + halfWidth, p.y - halfHeight, p.z);
            rim[i][2] = view.point(p.x + halfWidth, p.y + halfHeight, p.z);
            rim[i][3] = view.point(p.x - halfWidth, p.y + halfHeight, p.z);
        }
        constexpr float shade[] = {.34f, .24f, .14f, .27f};
        for (int i = 0; i < 4; ++i) {
            const int j = (i + 1) % 4;
            panel(rim[0][i], rim[1][i], rim[1][j], rim[0][j], shade[i]);
        }
    }
};

bool drawAxles(const CarView& view, const CAR_COSMETICS& cos, const CAR_DATA* car, int ambient) {
    const float wheel = cos.wheelSize;
    if (wheel < 6 || view.origin.z > wheel * 235.f)
        return false;
    // Commit to the complete assembly only if all four wheel models are available.
    CarWheelMesh wheels[4];
    for (int w = 0; w < 4; ++w)
        if (!BuildCarWheelMesh(wheels[w], car, w, cos.wheelSize))
            return false;
    const AxleMesh mesh{view, car ? car->id + 1 : 0, ambient};
    const bool close = view.origin.z < wheel * 95.f;
    for (int axle = 0; axle < 2; ++axle) {
        const int steer = !axle && car ? car->wheel_angle : 0;
        const float sn = RSIN(steer) / float(ONE), cs = RCOS(steer) / float(ONE);
        Hub ends[2];
        for (int side = 0; side < 2; ++side) {
            const int w = axle + 2 * side;
            const int x = CarWheelRenderX(cos, w);
            const Hub hub{float(x), float(CarWheelRenderY(cos, car, w)), float(-cos.wheelDisp[w].vz)};
            ends[side] = mesh.wheelSocket(hub, wheel, sn, cs, close, wheels[w], w);
        }
        if (ends[0].x > ends[1].x)
            std::swap(ends[0], ends[1]);
        const float span = ends[1].x - ends[0].x;
        if (span < wheel)
            continue;
        const auto between = [&](float t) {
            const auto& a = ends[0];
            const auto& b = ends[1];
            return Hub{a.x + t * span, a.y + t * (b.y - a.y), a.z + t * (b.z - a.z)};
        };
        const float tube = wheel * .115f;
        auto ring = mesh.section(ends[0], tube, tube, sn, cs);
        if (axle == 1) {
            // Cast the differential and its shoulders into the beam. The
            // changing section gives the cover a round silhouette from behind.
            const auto bulge = [&](float x, float height, float depth) {
                auto centre = between(.5f + x * wheel / span);
                centre.y += .07f * height * wheel;
                auto next = mesh.section(centre, height * wheel, depth * wheel);
                mesh.join(ring, next);
                ring = next;
            };
            if (close)
                bulge(-.79f, .115f, .115f);
            bulge(-.54f, .29f, .32f);
            if (close)
                bulge(-.33f, .47f, .46f);
            bulge(0, .54f, .52f);
            if (close)
                bulge(.33f, .47f, .46f);
            bulge(.54f, .29f, .32f);
            if (close)
                bulge(.79f, .115f, .115f);
            if (close) {
                const float frontZ = -(cos.wheelDisp[0].vz + cos.wheelDisp[2].vz) * .5f;
                const float frontY = (CarWheelRenderY(cos, nullptr, 0) + CarWheelRenderY(cos, nullptr, 2)) * .5f;
                const auto centre = between(.5f);
                mesh.differentialCover(centre, wheel, centre.z > frontZ ? 1 : -1);
                mesh.longitudinal(centre, {centre.x, frontY - wheel * .66f, frontZ + (centre.z - frontZ) * .2f},
                                  wheel * .105f, wheel * .105f);
            }
        }
        mesh.join(ring, mesh.section(ends[1], tube, tube, sn, cs));

        if (close) {
            const float mountY =
                (CarWheelRenderY(cos, nullptr, axle) + CarWheelRenderY(cos, nullptr, axle + 2)) * .5f -
                wheel * .72f;
            for (float track : {.18f, .82f}) {
                auto seat = between(track);
                seat.y -= tube * .65f;
                for (float direction : {-1.f, 1.f})
                    mesh.longitudinal(seat, {seat.x, mountY, seat.z + direction * 1.13f * wheel}, wheel * .11f,
                                      wheel * .055f);
            }
        }
    }
    return true;
}

void drawWheels(const CarView& view, const CAR_COSMETICS& cos, const CAR_DATA* car, int ambient) {
    if (drawAxles(view, cos, car, ambient)) return;
    for (int w = 0; w < 4; ++w) {
        CarWheelMesh mesh;
        if (!BuildCarWheelMesh(mesh, car, w, cos.wheelSize))
            continue;
        const float steer = car && !(w & 1) ? car->wheel_angle * (6.2831853f / ONE) : 0.f;
        const float s = sinf(steer), c = cosf(steer);
        const auto& offset = cos.wheelDisp[w];
        const int hubX = CarWheelRenderX(cos, w), hubY = CarWheelRenderY(cos, car, w);
        const auto point = [&](int i) {
            const auto& v = mesh.vertices[i];
            return view.point(hubX + v.vx * c + v.vz * s, hubY + v.vy, -offset.vz + v.vz * c - v.vx * s);
        };
        const auto* polys = GET_MODEL_DATA(POLYFT4, mesh.model, poly_block);
        const auto page = texture_pages[polys->texture_set],
                   clut = texture_cluts[polys->texture_set][polys->texture_id];
        for (int i = 0; i < mesh.model->num_polys; ++i) {
            const auto& f = polys[i];
            const auto uv = [](const UV_INFO& p) { return unsigned(p.u) | (unsigned(p.v) << 8); };
            const unsigned light = CarWheelColour(w, i);
            face(car ? car->id + 1 : 0, point(f.v0), point(f.v1), point(f.v2), point(f.v3), page, clut, uv(f.uv0),
                 uv(f.uv1), uv(f.uv2), uv(f.uv3), light, true);
        }
    }
}

void render(int model, int palette, const VECTOR_NOPAD& centre, const MATRIX& matrix, const CAR_DATA* car,
            unsigned char opacity) {
    if (!opacity) return;
    QuestAppearance::Draw appearance(opacity);
    const int owner = car ? car->id + 1 : 0;
    if (unsigned(model) >= MAX_CAR_RESIDENT_MODELS || !QuestEyeSphereInView(centre, 900))
        return;
    MODEL* source = gCarCleanModelPtr[model];
    const bool full = source != nullptr;
    if (!full)
        source = gCarLowModelPtr[model];
    if (!source || source->num_vertices > MAX_DENTING_VERTS)
        return;
    const auto& mesh = full ? NewCarModel[model] : NewLowCarModel[model];
    // The original renderer changes mesh.vlist to the most recently drawn car's dent buffer.
    const auto* verts = car && full ? gTempCarVertDump[car->id] : GET_MODEL_DATA(SVECTOR, source, vertices);
    const auto* damage = car ? (full ? gTempHDCarUVDump[car->id] : gTempLDCarUVDump[car->id]) : nullptr;
    const auto& cosmetics = car_cosmetics[model];
    const auto& cog = cosmetics.cog;
    const float scale = ActiveCheats.cheat13 ? .5f : 1.f;
    CarView view(centre, matrix);
    std::array<Point, MAX_DENTING_VERTS> points;
    for (int i = 0; i < source->num_vertices; ++i)
        points[i] = view.point(cog.vx + scale * verts[i].vx, cog.vy + scale * verts[i].vy,
                               cog.vz + scale * verts[i].vz);
    const int ambient = std::clamp(int(combointensity & 255), 24, 128);
    const bool daylightPaint = IsDriver1City(GameLevel) && gTimeOfDay == TIME_DAY;
    auto faces = [&](const CAR_POLY* list, int count, bool painted, bool textured) {
        for (int i = 0; i < count; ++i) {
            const auto& f = list[i];
            unsigned ids = f.vindices;
            const int a = ids & 255, b = (ids >> 8) & 255, c = (ids >> 16) & 255;
            if (std::max({a, b, c}) >= source->num_vertices)
                continue;
            unsigned page = questFlatPage, clut = 0, ua = 0, ub = 0, uc = 0;
            if (textured) {
                page = unsigned(f.tpage_uv1) >> 16;
                if (painted) {
                    // The packed signed index is relative to civ_clut[1].
                    const int index = carPaletteStride + (f.clut_uv0 >> 16) + std::clamp(palette, 0, 5);
                    if (unsigned(index) >= std::size(civ_clut) * carPaletteStride)
                        continue;
                    clut = civ_clut[index / carPaletteStride][index % carPaletteStride / 6][index % 6];
                } else
                    clut = unsigned(f.clut_uv0) >> 16;
                const int offset =
                    damage && unsigned(f.originalindex) < (full ? MAX_DENTING_UVS : MAX_DENTING_LOD_UVS)
                        ? (unsigned char)damage[f.originalindex].u3
                        : 0;
                ua = f.clut_uv0 + unsigned(offset);
                ub = f.tpage_uv1 + unsigned(offset);
                uc = f.uv3_uv2 + unsigned(offset);
            }
            const int bodyLight = gTimeOfDay == TIME_NIGHT ? ambient / 4 : ambient;
            const int shade = textured ? (painted ? bodyLight : ambient / 2) : 6;
            face(owner, points[a], points[b], points[c], points[c], page, clut, ua, ub, uc, uc,
                 shade * 0x010101, false, painted && daylightPaint ? questPaintMarker : 0);
        }
    };
    faces(mesh.pB3, mesh.numB3, false, false);
    faces(mesh.pFT3, mesh.numFT3, false, true);
    faces(mesh.pGT3, mesh.numGT3, true, true);
    if (full)
        drawWheels(view, cosmetics, car, ambient);
    if (gLightsOn && (!car || CarNightLightsOn(car))) {
        // Beyond a block a stock lens can be smaller than a single eye-buffer pixel.
        // Keep a small opaque core on each background car, with the usual depth test.
        const float lensWidth = car ? 12.f : std::clamp(view.origin.z * .00095f, 12.f, 67.f);
        const float lensHeight = car ? 5.f : std::clamp(view.origin.z * .00075f, 5.f, 52.f);
        const float facing = view.origin.x*view.axes[0][2] + view.origin.y*view.axes[1][2] +
                             view.origin.z*view.axes[2][2];
        float frontZ = cog.vz + cosmetics.headLight.vz, rearZ = cog.vz + cosmetics.brakeLight.vz;
        if (!car && source->num_vertices) {
            const auto ends = std::minmax_element(verts, verts+source->num_vertices,
                [](const SVECTOR& a, const SVECTOR& b) { return a.vz < b.vz; });
            // Several stock lenses sit inside the bumper. Keep the enlarged cores just on its surface.
            frontZ = std::min(frontZ, cog.vz + scale*ends.first->vz - 8.f);
            rearZ = std::max(rearZ, cog.vz + scale*ends.second->vz + 8.f);
        }
        for (int rear = 0; rear < 2; ++rear) {
            if (!car && (rear ? facing > 0 : facing < 0)) continue;
            const auto& l = rear ? cosmetics.brakeLight : cosmetics.headLight;
            for (int side = 0; side < 2; ++side) {
                if (car && car->ap.damage[(rear ? 4 : 0) + side] >= 1000)
                    continue;
                const float x = (side ? -l.vx : l.vx) + cog.vx, y = cog.vy + l.vy, z = rear ? rearZ : frontZ;
                // A small lens on the body is occluded naturally when viewed from the opposite end.
                face(owner, view.point(x - lensWidth, y - lensHeight, z), view.point(x + lensWidth, y - lensHeight, z),
                     view.point(x - lensWidth, y + lensHeight, z), view.point(x + lensWidth, y + lensHeight, z), questFlatPage, 0, 0, 0, 0, 0,
                     rear ? 0x11119c : 0xaed8ec, true, questLensMarker);
            }
        }
    }
}
} // namespace

// Cast from the light source through the real roof mesh towards this eye.
 // The flare and its emissive core must clear the same outside face.
bool QuestDrawBeaconLens(const CAR_DATA& car, float pulse, SVECTOR& lamp) {
    const auto opacity = QuestAppearance::car(car.id);
    auto* mesh = gCarCleanModelPtr[car.ap.model];
    if (!opacity || !mesh || !mesh->num_vertices) return false;
    const auto& t = car.hd.where.t;
    CarView view({t[0], -t[1], t[2]}, car.hd.drawCarMat);
    const auto origin = view.point(lamp.vx, lamp.vy, lamp.vz);
    if (origin.z < 32) return false;
    const float distance = std::sqrt(origin.x*origin.x + origin.y*origin.y + origin.z*origin.z);
    float dir[3];
    for (int j = 0; j < 3; ++j)
        dir[j] = -(origin.x*view.axes[0][j] + origin.y*view.axes[1][j] + origin.z*view.axes[2][j]) / distance;
    const auto& cog = car.ap.carCos->cog;
    const float scale = ActiveCheats.cheat13 ? .5f : 1.f;
    const auto* v = GET_MODEL_DATA(SVECTOR, mesh, vertices);
    const auto& body = NewCarModel[car.ap.model];
    float nearest = 240.f;
    auto scan = [&](const CAR_POLY* list, int count) {
        for (int i = 0; i < count; ++i) {
            unsigned ids = list[i].vindices;
            int a = ids & 255, b = (ids >> 8) & 255, c = (ids >> 16) & 255;
            if (std::max({a,b,c}) >= mesh->num_vertices) continue;
            if (std::min({v[a].vy,v[b].vy,v[c].vy}) * scale + cog.vy > lamp.vy + 8) continue;
            float ux = (v[b].vx-v[a].vx)*scale, uy = (v[b].vy-v[a].vy)*scale, uz = (v[b].vz-v[a].vz)*scale;
            float vx = (v[c].vx-v[a].vx)*scale, vy = (v[c].vy-v[a].vy)*scale, vz = (v[c].vz-v[a].vz)*scale;
            float px = dir[1]*vz-dir[2]*vy, py = dir[2]*vx-dir[0]*vz, pz = dir[0]*vy-dir[1]*vx;
            float det = ux*px + uy*py + uz*pz;
            if (std::abs(det) < .001f) continue;
            float x = lamp.vx-cog.vx-v[a].vx*scale, y = lamp.vy-cog.vy-v[a].vy*scale, z = lamp.vz-cog.vz-v[a].vz*scale;
            float u = (x*px+y*py+z*pz)/det;
            float qx = y*uz-z*uy, qy = z*ux-x*uz, qz = x*uy-y*ux;
            float w = (dir[0]*qx+dir[1]*qy+dir[2]*qz)/det;
            float hit = (vx*qx+vy*qy+vz*qz)/det;
            if (u >= 0 && w >= 0 && u+w <= 1 && hit >= 0) nearest = std::min(nearest, hit);
        }
    };
    scan(body.pGT3, body.numGT3);
    scan(body.pFT3, body.numFT3);
    scan(body.pB3, body.numB3);
    if (nearest == 240.f) return false;
    // The other end of a continuous light bar occludes this end in a side view.
    if (nearest > 65.f * scale) return false;
    lamp.vx += std::lround(dir[0]*(nearest+4.f));
    lamp.vy += std::lround(dir[1]*(nearest+4.f));
    lamp.vz += std::lround(dir[2]*(nearest+4.f));
    auto p = view.point(lamp.vx, lamp.vy, lamp.vz);
    const int intensity = 90 + int(std::abs(pulse) * 165);
    const int colour = pulse > 0 ? intensity | ((intensity/6)<<8) | ((intensity/10)<<16) :
                                   (intensity/9) | ((intensity/3)<<8) | (intensity<<16);
    QuestAppearance::Draw appearance(opacity);
    const float w = 9.f * scale, h = 5.f * scale;
    face(car.id+1, {p.x-w,p.y-h,p.z}, {p.x+w,p.y-h,p.z}, {p.x-w,p.y+h,p.z}, {p.x+w,p.y+h,p.z},
         questFlatPage, 0, 0, 0, 0, 0, colour, true, questLensMarker);
    return true;
}

bool QuestDrawCarAxles(const CAR_DATA& car, const MATRIX& modelToEye, const VECTOR& eye) {
    return drawAxles(CarView(modelToEye, eye), car_cosmetics[car.ap.model], &car, std::clamp(int(combointensity & 255), 24, 128));
}

void QuestDrawDistantCar(const CAR_DATA& car) {
    const auto& t = car.hd.where.t;
    render(car.ap.model, car.ap.palette, {t[0], -t[1], t[2]}, car.hd.drawCarMat, &car, QuestAppearance::car(car.id));
    if (QuestEyeSphereInView({t[0], -t[1], t[2]}, 900) && QuestBeaconActive(&car)) {
        SVECTOR lamp{};
        const float pulse = QuestBeaconPulse(car, lamp);
        QuestDrawBeaconLens(car, pulse, lamp);
    }
}

void QuestDrawCrossingBody(int model, int palette, const VECTOR_NOPAD& road, int heading, float coverage) {
    const int c = RCOS(heading), s = RSIN(heading);
    MATRIX m{};
    m.m[0][0] = -c;
    m.m[0][2] = -s;
    m.m[1][1] = ONE;
    m.m[2][0] = s;
    m.m[2][2] = -c;
    render(model, palette, {road.vx, road.vy + car_cosmetics[model].wheelDisp[0].vy, road.vz}, m, nullptr,
           QuestAppearance::opacity(coverage));
}


void QuestDrawRecordedCar(int model, int palette, const VECTOR_NOPAD& centre, const MATRIX& matrix) {
    render(model, palette, centre, matrix, nullptr, 255);
}
