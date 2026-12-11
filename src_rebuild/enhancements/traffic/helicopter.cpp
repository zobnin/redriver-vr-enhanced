#include <algorithm>
#include <cmath>
#include "driver2.h"
#include "C/camera.h"
#include "C/cars.h"
#include "C/cop_ai.h"
#include "C/draw.h"
#include "C/cutscene.h"
#include "C/debris.h"
#include "C/felony.h"
#include "C/main.h"
#include "C/mission.h"
#include "C/players.h"
#include "ambient_models.h"
#include "distant_cars.h"
#include "helicopter.h"
#include "lighting.h"
#include "drive.h"
#include "ride_menu.h"
#include "scenery.h"
#include "street_audio.h"
#include "world_quad.h"

namespace {
constexpr float tau = 6.283185307f;
// World units per metre and per Driver 2 unit. Driver 1 cities use 375 units a metre.
float unit = 256.f, scale = 1.f;
// The civilian pass uses a Driver 1 city's own helicopter when its pack has one. Frisco's
// points along +X; the turning rotor sits on the mast behind its cabin roof. Los Angeles'
// model is untextured, so the city atlas omits it and the Driver 2 helicopter flies there.
struct Airframe {
    int model = -1;                       // A city model, or -1 for the imported Driver 2 helicopter.
    float yaw = 0;                        // Added to the heading.
    float rotorBack = 120, rotorUp = 470; // The mast, in the model's units.
};
Airframe civilianFrame;
struct Pose {
    float x, y, z, yaw;
};
struct Aircraft {
    Pose previous{}, current{}, render{};
    float vx{}, vz{}, rotor{}, ticks{};
    bool flying{};
};
Aircraft civilian, patrol;
uint32_t randomState;
int nextPass, departTicks;
float orbit, passAltitude, visibility;
bool tracking;
HelicopterBeam beam{};
using Position = std::array<float, 3>;
struct Gimbal {
    float side{}, forward{}, surfaceY{}; // Body-local horizontal travel per unit of downward travel.
};
Gimbal aim, previousAim;
float beaconClock;
Position socket(const Pose &p, float side, float down, float forward) {
    const float c = std::cos(p.yaw), s = std::sin(p.yaw);
    return {p.x + side * c + forward * s, p.y + down, p.z - side * s + forward * c};
}
HelicopterBeam projectLamp(const Pose &p, const Gimbal &g) {
    const auto from = socket(p, 0, 15 * scale, 105 * scale);
    const float drop = std::max(unit, g.surfaceY - from[1]);
    return {from, socket(p, g.side * drop, 15 * scale + drop, 105 * scale + g.forward * drop), 0.f};
}
void stepGimbal(const Position &player) {
    const auto &p = patrol.current;
    const auto from = socket(p, 0, 15 * scale, 105 * scale);
    const float c = std::cos(p.yaw), s = std::sin(p.yaw);
    const float dx = player[0] - from[0], dz = player[2] - from[2];
    const float surfaceY = player[1] + .45f * unit;
    // Aim slightly short. The aircraft's orbit carries the pool around a stopped car.
    const float gain = .89f / std::max(unit, surfaceY - from[1]);
    const float side = (c * dx - s * dz) * gain, forward = (s * dx + c * dz) * gain;
    if (patrol.ticks <= 1.f) {
        previousAim = aim = {side, forward, surfaceY};
        return;
    }
    previousAim = aim;
    // Slew the mount in the aircraft's frame. Translation and yaw carry the lamp
    // immediately, while the operator takes a moment to reacquire after a turn.
    const float a = side - aim.side, b = forward - aim.forward;
    const float follow = std::min(.085f, .048f / std::max(.001f, std::hypot(a, b)));
    aim.side += a * follow;
    aim.forward += b * follow;
    aim.surfaceY += .22f * (surfaceY - aim.surfaceY);
}
float randomUnit() {
    randomState = 1664525u * randomState + 1013904223u;
    return float(randomState >> 8) / 16777216.f;
}
std::array<float, 3> playerPosition() {
    const int id = MainPlayer.playerCarId;
    if (unsigned(id) < MAX_CARS) {
        const auto &p = car_data[id].hd.where.t;
        return {float(p[0]), -float(p[1]), float(p[2])};
    }
    return {float(MainPlayer.pos[0]), -float(MainPlayer.pos[1]) - 135.f, float(MainPlayer.pos[2])};
}
void launch(Aircraft &air, Pose pose) {
    air = {};
    air.current = air.previous = air.render = pose;
    air.flying = true;
}
void fly(Aircraft &air, float desiredY) {
    auto &p = air.current;
    air.previous = p;
    p.x += air.vx;
    p.z += air.vz;
    // Start climbing before a tall block, then ease back down after clearing it.
    const float clearance = QuestAircraftClearanceY(p.x, p.z);
    const float ahead = QuestAircraftClearanceY(p.x + 26 * air.vx, p.z + 26 * air.vz);
    p.y = std::min(clearance, p.y + .055f * (std::min({desiredY, clearance, ahead}) - p.y));
    if (std::hypot(air.vx, air.vz) > 12.f) {
        const float turn = std::remainder(std::atan2(air.vx, air.vz) - p.yaw, tau);
        p.yaw += std::clamp(turn, -.042f, .042f);
    }
    ++air.ticks;
}
void stepCivilian(const std::array<float, 3> &target) {
    if (!civilian.flying) {
        if (--nextPass > 0)
            return;
        const float yaw = randomUnit() * tau;
        const float dx = std::sin(yaw), dz = std::cos(yaw);
        const float offset = (randomUnit() - .5f) * 170.f * unit;
        passAltitude = target[1] - (57.f + randomUnit() * 28.f) * unit;
        Pose pose{target[0] - dx * 310 * unit + dz * offset, passAltitude,
                  target[2] - dz * 310 * unit - dx * offset, yaw};
        pose.y = std::min(pose.y, QuestAircraftClearanceY(pose.x, pose.z));
        launch(civilian, pose);
        const float speed = (230.f + 85.f * randomUnit()) * scale;
        civilian.vx = dx * speed;
        civilian.vz = dz * speed;
    }
    fly(civilian, passAltitude);
    // Finish outside the city draw distance, even when the player follows the pass.
    if (civilian.ticks > 500 &&
        std::hypot(civilian.current.x - target[0], civilian.current.z - target[2]) > 325 * unit) {
        civilian.flying = false;
        nextPass = int((55.f + 70.f * randomUnit()) * driveGameHz);
    }
}
void stepPatrol(const std::array<float, 3> &target, bool wanted) {
    if (!patrol.flying) {
        if (!wanted)
            return;
        orbit = randomUnit() * tau;
        const float dx = std::sin(orbit), dz = std::cos(orbit);
        Pose pose{target[0] + 185 * unit * dx, target[1] - 52 * unit, target[2] + 185 * unit * dz,
                  orbit + tau / 2};
        pose.y = std::min(pose.y, QuestAircraftClearanceY(pose.x, pose.z));
        launch(patrol, pose);
        patrol.vx = -dx * 310 * scale;
        patrol.vz = -dz * 310 * scale;
    }
    const auto &p = patrol.current;
    if (wanted) {
        departTicks = 0;
        orbit = std::fmod(orbit + .009f, tau);
        const float dx = target[0] + 20 * unit * std::sin(orbit) - p.x;
        const float dz = target[2] + 20 * unit * std::cos(orbit) - p.z;
        const float gain = std::min(.065f, 620.f * scale / std::max(1.f, std::hypot(dx, dz)));
        patrol.vx += .13f * (dx * gain - patrol.vx);
        patrol.vz += .13f * (dz * gain - patrol.vz);
    } else {
        ++departTicks;
        patrol.vx += .07f * (std::sin(p.yaw) * 395.f * scale - patrol.vx);
        patrol.vz += .07f * (std::cos(p.yaw) * 395.f * scale - patrol.vz);
    }
    const float above = (wanted ? 31.f + 1.2f * std::sin(orbit * 2) : 66.f) * unit;
    fly(patrol, target[1] - above);
    if (!wanted && departTicks > 180 && std::hypot(p.x - target[0], p.z - target[2]) > 320 * unit)
        patrol.flying = false;
}
void rotorSound(const Aircraft &air, StreetSound sound, float level, float pitch) {
    const auto &p = air.current;
    float gain = 0;
    if (air.flying) {
        const float distance = std::hypot(p.x-camera_position.vx, p.y-camera_position.vy, p.z-camera_position.vz) / unit;
        // A pass starts 310 m away. Ease out its last audible metres before the aircraft despawns.
        const float edge = std::clamp((310.f - distance) / 100.f, 0.f, 1.f);
        gain = level * (70.f / (70.f + distance)) * edge * edge * (3.f - 2.f * edge);
    }
    QuestStreetSound(sound, p.x, p.y, p.z, gain, pitch);
}
void drawLens(const Position &position, const TEXTURE_DETAILS &texture, float radius, int red, int green,
              int blue) {
    const auto &m = inv_camera_matrix.m;
    auto eye = [&](int i) {
        return ((position[0] - camera_position.vx) * m[i][0] + (position[1] - camera_position.vy) * m[i][1] +
                (position[2] - camera_position.vz) * m[i][2]) /
               ONE;
    };
    const float x = eye(0), y = eye(1), z = eye(2);
    if (z < 64 || texture.coords.u0 == texture.coords.u1)
        return;
    auto &q = QuestAddLampQuad();
    const auto &uv = texture.coords;
    const int u[] = {uv.u0, uv.u1, uv.u3, uv.u2}, v[] = {uv.v0, uv.v1, uv.v3, uv.v2};
    for (int i = 0; i < 4; ++i) {
        q.uv[i][0] = u[i];
        q.uv[i][1] = v[i];
        q.points[i] = {x + (i == 0 || i == 3 ? -radius : radius), y + (i < 2 ? -radius : radius), z};
    }
    q.tpage = (texture.tpageid & ~0x60) | 0x20;
    q.clut = texture.clutid;
    q.tag.pad0 = red;
    q.tag.pad1 = green;
    q.tag.pad2 = blue;
}
} // namespace

bool QuestUseHelicopterModel(int model, bool imported) {
    civilianFrame = model >= 0 ? Airframe{model, -tau / 4, 110, 790} : Airframe{};
    return civilianFrame.model >= 0 || imported;
}

void QuestResetHelicopters(uint32_t seed) {
    scale = QuestTrafficScale();
    unit = 256.f * scale;
    civilian = patrol = {};
    randomState = seed ^ 0x426c6175u;
    nextPass = int((9.f + 18.f * randomUnit()) * driveGameHz);
    departTicks = 0;
    tracking = false;
    visibility = 0;
    beam = {};
    previousAim = aim = {};
}
void QuestStepHelicopters(bool civilianAvailable, bool patrolAvailable) {
    if (GameLevel == 1) return; // Havana has no ambient or pursuit helicopters.
    const auto target = playerPosition();
    const bool scriptedFlight = GameLevel == 3 && (gCurrentMissionNumber == 39 || gCurrentMissionNumber == 40);
    if (civilianAvailable && !scriptedFlight)
        stepCivilian(target);
    tracking = patrolAvailable && copsAreInPursuit && CopsAllowed && QuestRidePoliceEnabled() && !gInGameCutsceneActive &&
               (GameType == GAME_TAKEADRIVE || !gDontPingInCops) &&
               *GetPlayerFelony(&MainPlayer) * 10 > 9 * FELONY_MAX_VALUE;
    stepPatrol(target, tracking);
    if (tracking)
        stepGimbal(target);
    const bool inRange =
        tracking && std::hypot(patrol.current.x - target[0], patrol.current.z - target[2]) < 88.f * unit;
    visibility += .20f * (float(inRange) - visibility);
    rotorSound(civilian, StreetSound::rotor, .80f, .94f);
    rotorSound(patrol, StreetSound::patrolRotor, .96f, 1.02f);
}
void QuestPrepareHelicopters(float fraction) {
    beam.strength = 0;
    if (!QuestHasCity())
        return;
    for (auto *air : {&civilian, &patrol}) {
        if (!air->flying)
            continue;
        const auto &a = air->previous, &b = air->current;
        air->render = {a.x + (b.x - a.x) * fraction, a.y + (b.y - a.y) * fraction, a.z + (b.z - a.z) * fraction,
                       a.yaw + (b.yaw - a.yaw) * fraction};
        air->rotor = std::fmod((air->ticks - 1.f + fraction) * 1.15f, tau);
    }
    beaconClock = patrol.ticks - 1.f + fraction;
    if (!tracking || visibility < .01f || QuestLampDarkness() <= 0.f)
        return;
    auto lerp = [fraction](float a, float b) { return a + (b - a) * fraction; };
    beam = projectLamp(patrol.render, {lerp(previousAim.side, aim.side), lerp(previousAim.forward, aim.forward),
                                       lerp(previousAim.surfaceY, aim.surfaceY)});
    beam.strength = visibility * QuestLampDarkness();
    const auto &o = beam.origin, &t = beam.target;
    const auto hit = QuestTraceBuildingWalls({int(o[0]), int(o[1]), int(o[2])}, {int(t[0]), int(t[1]), int(t[2])});
    if (hit.fraction < 1.f) {
        beam.wallNormal = {hit.normalX, 0.f, hit.normalZ};
        beam.wallDistance =
            std::max(.001f, hit.fraction * ((t[0] - o[0]) * hit.normalX + (t[2] - o[2]) * hit.normalZ) / unit);
    }
}
const HelicopterBeam *QuestHelicopterSearchlight() {
    return beam.strength > .005f ? &beam : nullptr;
}
void QuestPlaceHelicopters(CityMesh *traffic) {
    for (auto *air : {&civilian, &patrol}) {
        if (!air->flying)
            continue;
        const Pose &p = air->render;
        // A negative placement angle selects continuous yaw in the city vertex shader.
        auto yaw = [](float a) { return -1.f - std::fmod(std::fmod(a, tau) + tau, tau); };
        const bool native = air == &civilian && civilianFrame.model >= 0;
        if (native)
            QuestPlaceCityModel(civilianFrame.model, {p.x, p.y, p.z, yaw(p.yaw + civilianFrame.yaw)});
        else
            traffic[air == &patrol ? trafficPatrol : trafficHelicopter].visible.push_back({p.x, p.y, p.z, yaw(p.yaw)});
        if (!traffic[trafficRotor].count)
            continue;
        const float back = native ? civilianFrame.rotorBack : 120 * scale, up = native ? civilianFrame.rotorUp : 470 * scale;
        traffic[trafficRotor].visible.push_back(
            {p.x - back * std::sin(p.yaw), p.y - up, p.z - back * std::cos(p.yaw), yaw(air->rotor)});
    }
    if (patrol.flying) {
        for (int side : {-1, 1}) {
            const float phase = std::fmod(beaconClock + (side > 0 ? 17.f : 0.f), 34.f);
            const float pulse =
                std::clamp(1.f - std::min(std::abs(phase - 3.f), std::abs(phase - 9.f)) / 2.8f, 0.f, 1.f);
            const float power = .14f + .86f * pulse;
            const auto lamp = socket(patrol.render, side * 158.f * scale, -42.f * scale, 22.f * scale);
            drawLens(lamp, light_texture, (35.f + 45.f * pulse) * scale, int((side < 0 ? 250 : 22) * power),
                     int((side < 0 ? 18 : 63) * power), int((side < 0 ? 9 : 255) * power));
        }
    }
    if (QuestHelicopterSearchlight()) {
        const int white = int(155 * beam.strength);
        drawLens(beam.origin, flare_texture, 55.f * scale, white, white, white);
    }
}
