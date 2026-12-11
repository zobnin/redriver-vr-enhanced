#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include "driver2.h"
#include "settings.h"
#include "ambient_traffic.h"
#include "ambient_models.h"
#include "helicopter.h"
#include "C/camera.h"
#include "C/debris.h"
#include "C/draw.h"
#include "C/main.h"
#include "C/mission.h"
#include "C/models.h"
#include "C/system.h"
#include "C/players.h"
#include "city_gpu.h"
#include "scenery.h"
#include "world_quad.h"

namespace {
constexpr float pi = 3.14159265f;
struct Point {
    float x, y, z;
};
struct Pose {
    Point position;
    float dx, dz;
};
struct Lane {
    int city, x, z;
    bool northSouth;
    float length;
};
// Open reaches between the original embankments, piers and beach meshes.
constexpr Lane lanes[] = {{0, -118000, -6000, false, 72000},   {0, 36000, -450, false, 81000},
                          {0, -175000, -216000, true, 168000}, {0, -22000, 310000, true, 112000},
                          {1, 207000, 80000, false, 55000},    {1, 82000, 28000, false, 90000},
                          {3, -170000, -529000, false, 60000},
                          // Strips sampled on both sides of the turn from the PS1 water and road cells.
                          {CITY_MIAMI, 20000, 17000, true, 60000}, {CITY_FRISCO, -547000, 63500, true, 60000},
                          // Miami's bays and canals, clear of the mapped shore by 3,000 units on each side.
                          {CITY_MIAMI, -27000, 40000, true, 220000}, {CITY_MIAMI, 165000, 150000, true, 120000},
                          {CITY_MIAMI, 60000, 82000, false, 150000}, {CITY_MIAMI, -170000, 440000, false, 90000},
                          {CITY_MIAMI, -355000, 345000, false, 66000}, {CITY_MIAMI, -10000, 463000, false, 160000},
                          {CITY_LA, -574000, -217000, true, 60000}, {CITY_NEWYORK, -214000, -98500, true, 60000},
                          {CITY_NEWCASTLE, -58000, 5000, false, 48000}};
// Driver 2 distances and speeds; Driver 1 cities scale them by their larger units.
float scale = 1, turn = 850;
// Driver 1 models from the city's own pack, or -1 to use the Driver 2 airframe or launch.
int nativePlane = -1, nativeBoat = -1;
constexpr float speedboatY = -163; // The PS1 mooring height of Case for a Key's speedboat.
struct Launch {
    float distance, speed;
};
std::array<Launch, std::size(lanes)> launches;
uint32_t randomState;
int untilFlight, flightTick;
Pose flight;
constexpr int vapourLife = 112;
struct Vapour {
    Point origin;
    int born = -vapourLife;
};
std::array<Vapour, vapourLife> vapour;
int airTick, nextPuff;
bool enabled, active, planeAvailable, boatAvailable, helicopterAvailable, patrolAvailable;
float speed;
uint32_t randomValue() {
    randomState = 1664525u * randomState + 1013904223u;
    return randomState >> 8;
}

Pose boatPose(const Lane &lane, float distance) {
    const float arc = pi * turn, length = lane.length;
    float t = fmodf(distance, 2 * (length + arc));
    if (t < 0)
        t += 2 * (length + arc);
    float x, z, dx, dz;
    if (t < length) {
        x = t;
        z = -turn;
        dx = 1;
        dz = 0;
    } else if ((t -= length) < arc) {
        float a = t / turn;
        x = length + turn * sinf(a);
        z = -turn * cosf(a);
        dx = cosf(a);
        dz = sinf(a);
    } else if ((t -= arc) < length) {
        x = length - t;
        z = turn;
        dx = -1;
        dz = 0;
    } else {
        float a = (t - length) / turn;
        x = -turn * sinf(a);
        z = turn * cosf(a);
        dx = -cosf(a);
        dz = -sinf(a);
    }
    if (lane.northSouth) {
        std::swap(x, z);
        std::swap(dx, dz);
    }
    x += lane.x;
    z += lane.z;
    return {{x, QuestTrafficWaterY(x, z), z}, dx, dz};
}

// A continuous yaw for the city vertex shader. Driver 1 hulls point along +X, airliners along +Z.
float continuousYaw(float dx, float dz, bool noseZ) {
    const float a = noseZ ? atan2f(dx, dz) : atan2f(-dz, dx);
    return -1.f - fmodf(a + 2 * pi, 2 * pi);
}
bool inRange(const Point &p, float limit) {
    const auto &camera = MainPlayer.cameraPos;
    float x = camera.vx - p.x, z = camera.vz - p.z;
    return x * x + z * z < limit * limit;
}
CityInstance instance(const Pose &p, bool plane) {
    // The airframe's propeller faces local -X; the launch's bow faces +X.
    int yaw = std::lround(atan2f(-p.dz, p.dx) * 32 / pi) + (plane ? 32 : 0);
    return {p.position.x, p.position.y + (plane ? 0.f : 100.f * scale), p.position.z, float(yaw & 63)};
}
void ribbon(Point a, Point b, Point widthA, Point widthB, int intensity) {
    if (intensity <= 0)
        return;
    QuestEyePoint eye[4];
    auto transform = [](Point p, Point w, float sign) {
        float x = p.x + sign * w.x - camera_position.vx, y = p.y + sign * w.y - camera_position.vy,
              z = p.z + sign * w.z - camera_position.vz;
        const auto &m = inv_camera_matrix.m;
        auto dot = [&](int i) { return (x * m[i][0] + y * m[i][1] + z * m[i][2]) / ONE; };
        return QuestEyePoint{dot(0), dot(1), dot(2)};
    };
    eye[0] = transform(a, widthA, -1);
    eye[1] = transform(a, widthA, 1);
    eye[2] = transform(b, widthB, 1);
    eye[3] = transform(b, widthB, -1);
    if (std::max({eye[0].z, eye[1].z, eye[2].z, eye[3].z}) < 32)
        return;
    auto &q = QuestAddEffectQuad();
    std::copy_n(eye, 4, q.points);
    q.tpage = (smoke_texture.tpageid & ~0x60) | 0x20; // Add the PSX smoke mask over sky or water.
    q.clut = smoke_texture.clutid;
    const auto &uv = smoke_texture.coords;
    const unsigned char coords[][2] = {{uv.u0, uv.v0}, {uv.u1, uv.v1}, {uv.u3, uv.v3}, {uv.u2, uv.v2}};
    memcpy(q.uv, coords, sizeof(coords));
    q.tag.pad0 = q.tag.pad1 = q.tag.pad2 = intensity;
}

void drawWake(const Lane &lane, const Launch &launch) {
    constexpr int segments = 12;
    for (float side : {-1.f, 1.f}) {
        Point previous{}, edge{};
        for (int i = 0; i <= segments; ++i) {
            float f = float(i) / segments;
            // The speedboat's transom is 1,500 units behind its centre.
            const float stern = nativeBoat >= 0 ? 1450.f : 800.f * scale;
            auto p = boatPose(lane, launch.distance - stern - i * launch.speed * 5);
            const float lateral = side * (275.f + f * 1150.f) * scale, spread = (105 + 80 * f) * scale;
            Point center{p.position.x - p.dz * lateral, p.position.y - 12, p.position.z + p.dx * lateral};
            Point width{-p.dz * spread, 0, p.dx * spread};
            if (i)
                ribbon(previous, center, edge, width,
                       int((1.f - (i - .5f) / segments) * std::clamp(NightAmbient, 24, 110) * .82f));
            previous = center;
            edge = width;
        }
    }
}
} // namespace

void QuestResetTraffic(uint32_t seed, bool allow) {
    QuestResetHelicopters(seed);
    enabled = allow && EnhancementEnabled(Enhancement::traffic);
    randomState = seed;
    scale = QuestTrafficScale();
    turn = 850 * scale;
    active = false;
    flightTick = airTick = nextPuff = 0;
    vapour.fill(Vapour{});
    untilFlight = 180 + randomValue() % 451;
    for (size_t i = 0; i < launches.size(); ++i)
        launches[i] = {float(randomValue() % int(2 * (lanes[i].length + pi * turn))), (44.f + randomValue() % 22) * scale};
}

void QuestStepTraffic() {
    if (!enabled || !QuestHasCity())
        return;
    QuestStepHelicopters(helicopterAvailable, patrolAvailable);
    for (size_t i = 0; i < launches.size(); ++i) {
        if (lanes[i].city != GameLevel)
            continue;
        const float loop = 2 * (lanes[i].length + pi * turn);
        auto &b = launches[i];
        b.distance = fmodf(b.distance + b.speed, loop);
    }
    ++airTick;
    if (!active) {
        if (--untilFlight > 0)
            return;
        const auto &p = MainPlayer.cameraPos;
        float a = (randomValue() % 64) * pi / 32;
        flight.dx = cosf(a);
        flight.dz = sinf(a);
        float offset = (int(randomValue() % 42001) - 21000) * scale;
        flight.position = {p.vx - 110000 * scale * flight.dx - offset * flight.dz,
                           p.vy - (37000 + int(randomValue() % 15000)) * scale,
                           p.vz - 110000 * scale * flight.dz + offset * flight.dx};
        speed = (400.f + randomValue() % 151) * scale;
        active = true;
        flightTick = 0;
    }
    flight.position.x += flight.dx * speed;
    flight.position.z += flight.dz * speed;
    const auto& p = flight.position;
    // An airliner leaves no smoke trail.
    if (nativePlane < 0) {
        vapour[nextPuff] = {{p.x - 840 * scale * flight.dx, p.y - 245 * scale, p.z - 840 * scale * flight.dz}, airTick};
        nextPuff = (nextPuff + 1) % vapour.size();
    }
    if (++flightTick * speed > 242000 * scale) {
        active = false;
        untilFlight = 1350 + randomValue() % 1801;
    }
}

void QuestPlaceTraffic(CityMesh *traffic) {
    if (!enabled)
        return;
    QuestPlaceHelicopters(traffic);
    auto &plane = traffic[trafficPlane], &boat = traffic[trafficBoat];
    if (active && nativePlane >= 0) {
        const auto &p = flight.position;
        QuestPlaceCityModel(nativePlane, {p.x, p.y, p.z, continuousYaw(flight.dx, flight.dz, true)});
    } else if (plane.count && active)
        plane.visible.push_back(instance(flight, true));
    for (size_t i = 0; boatAvailable && i < launches.size(); ++i) {
        if (lanes[i].city != GameLevel)
            continue;
        const auto p = boatPose(lanes[i], launches[i].distance);
        if (!inRange(p.position, 80000 * scale))
            continue;
        if (nativeBoat >= 0)
            QuestPlaceCityModel(nativeBoat, {p.position.x, p.position.y + speedboatY, p.position.z,
                                             continuousYaw(p.dx, p.dz, false)});
        else
            boat.visible.push_back(instance(p, false));
    }
}
void QuestTrafficAssetsReady(const CityMesh *traffic) {
    // Driver 1 cities fly and sail their own models where the pack has one.
    auto model = [](const char *name) {
        const int type = IsDriver1City(GameLevel) ? FindModelIdxWithName(name) : -1;
        return QuestCityModel(type) ? type : -1;
    };
    nativePlane = model("BOEING");
    nativeBoat = model("SPEEDBOAT");
    const bool imported = traffic[trafficHelicopter].count && traffic[trafficRotor].count;
    planeAvailable = nativePlane >= 0 || traffic[trafficPlane].count;
    boatAvailable = nativeBoat >= 0 || traffic[trafficBoat].count;
    helicopterAvailable = QuestUseHelicopterModel(model("HELICOPTER"), imported);
    patrolAvailable = imported && traffic[trafficPatrol].count;
}

void QuestDrawTrafficTrails() {
    if (!enabled || !QuestHasCity() || smoke_texture.coords.u0 == smoke_texture.coords.u1)
        return;
    for (size_t i = 0; boatAvailable && i < launches.size(); ++i)
        if (lanes[i].city == GameLevel && inRange(boatPose(lanes[i], launches[i].distance).position, 80000 * scale))
            drawWake(lanes[i], launches[i]);
    if (!planeAvailable || nativePlane >= 0) return;
    // Smoke is deposited in world space. It continues dispersing after the plane leaves.
    for (const auto& puff : vapour) {
        const int age = airTick - puff.born;
        if (age < 0 || age >= vapourLife) continue;
        const float f = float(age) / vapourLife;
        const float phase = float(puff.born % 83) * .077f;
        Point centre = {puff.origin.x + age * (2.5f + .8f*sinf(phase)) * scale,
                        puff.origin.y - 1.6f*age*scale, puff.origin.z + age*(1.f + .9f*cosf(phase)) * scale};
        const float radius = (310.f + 690.f * f) * scale;
        const auto& eye = inv_camera_matrix.m;
        Point right{radius*eye[0][0]/ONE, radius*eye[0][1]/ONE, radius*eye[0][2]/ONE};
        Point down{radius*eye[1][0]/ONE, radius*eye[1][1]/ONE, radius*eye[1][2]/ONE};
        Point a{centre.x-down.x,centre.y-down.y,centre.z-down.z};
        Point b{centre.x+down.x,centre.y+down.y,centre.z+down.z};
        ribbon(a,b,right,right,int((1.f-f)*(1.f-f)*std::clamp(NightAmbient,18,115)*.83f));
    }
}
