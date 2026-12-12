#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include "driver2.h"
#include "C/camera.h"
#include "C/debris.h"
#include "C/draw.h"
#include "C/mission.h"
#include "scenery.h"
#include "weather.h"
#include "driver_seat.h"
#include "world_quad.h"

namespace CityWeather {
namespace {
struct Drop {
    VECTOR_NOPAD position;
    int speed, surfaceY;
};
constexpr int radius = 2304, above = 1350, below = 768;
std::array<Drop, MAX_RAIN_DROPS> drops;
int active;
VECTOR wind;
// Camera travel over the last tick: streaks are drawn relative to the viewer,
// so when driving the drops ahead fly at the camera like the PSX screen trails.
VECTOR lastCamera, cameraStep;
bool haveLastCamera;
float flash;
uint32_t seed;

// Weather must not consume the random sequence used by traffic and replays.
int sample(int range) {
    seed = 1664525u * seed + 1013904223u;
    return int((uint64_t(seed) * range) >> 32);
}

QuestEyePoint rotate(float x, float y, float z) {
    const auto& m = inv_camera_matrix.m;
    auto axis = [&](int i) { return (m[i][0]*x + m[i][1]*y + m[i][2]*z) / ONE; };
    return {axis(0), axis(1), axis(2)};
}
}

void reset() {
    active = 0;
    flash = 0;
    haveLastCamera = false;
    cameraStep = {};
    seed = 0x37ad125bu ^ uint32_t(gCurrentMissionNumber);
}

void strike(float brightness) { flash = std::max(flash, brightness); }
float skyFlash() { return gWeather == WEATHER_RAIN && !NoRainIndoors ? flash : 0.f; }

void step(int rainIntensity, bool viewerTravel) {
    flash = gWeather == WEATHER_RAIN && flash > .002f ? flash * .84f : 0.f;
    const bool snow = gWeather == WEATHER_SNOW && !NoRainIndoors;
    if (rainIntensity < 0 && !snow) {
        active = 0;
        haveLastCamera = false;
        cameraStep = {};
        return;
    }

    cameraStep = {};
    if (!viewerTravel) {
        // Scripted cameras fly freely; the drops keep falling straight in front of them.
        haveLastCamera = false;
    } else if (haveLastCamera) {
        const VECTOR travel{camera_position.vx-lastCamera.vx, camera_position.vy-lastCamera.vy,
            camera_position.vz-lastCamera.vz};
        // A longer jump is a camera cut, not motion.
        constexpr int maxTravel = 1200;
        if (std::abs(travel.vx) < maxTravel && std::abs(travel.vy) < maxTravel && std::abs(travel.vz) < maxTravel)
            cameraStep = travel;
    }
    if (viewerTravel) {
        lastCamera = camera_position;
        haveLastCamera = true;
    }

    GetSmokeDrift(&wind);
    const int count = snow ? 100 : std::min<int>(drops.size(), 120 + 2*rainIntensity);
    for (int i = 0; i < count; ++i) {
        auto& d = drops[i];
        auto& p = d.position;
        const bool outside = i >= active || std::abs(p.vx-camera_position.vx) > radius ||
            std::abs(p.vz-camera_position.vz) > radius || p.vy < camera_position.vy-above-128;
        if (outside || p.vy >= camera_position.vy+below) {
            p.vx = camera_position.vx + sample(2*radius) - radius;
            p.vz = camera_position.vz + sample(2*radius) - radius;
            p.vy = camera_position.vy - above + (outside ? sample(above+below) : 0);
            d.speed = snow ? 7 + sample(8) : 77 + sample(43);
        }
        p.vx -= 2*wind.vx;
        p.vy += d.speed;
        p.vz -= 2*wind.vz;
        d.surfaceY = QuestRainSurfaceY(p.vx, p.vz);
    }
    active = count;
}

void drawRain(float tickFraction, bool fromCabin) {
    // Both eyes project the same world-space streak at the same simulation time.
    const auto drift = rotate(-2*wind.vx, 0, -2*wind.vz);
    const auto down = rotate(0, 1, 0);
    const auto travel = rotate(cameraStep.vx, cameraStep.vy, cameraStep.vz);
    for (int i = 0; i < active; ++i) {
        const auto& d = drops[i];
        const auto& p = d.position;
        if (p.vy >= d.surfaceY) continue;
        if (fromCabin) {
            const float dx=-2.f*wind.vx, dz=-2.f*wind.vz, t=1.f-tickFraction;
            const QuestEyePoint h{p.vx-t*dx,p.vy-t*d.speed,p.vz-t*dz};
            if (DriverSeat::sheltersRain(*DriverSeat::subject,h,{h.x-dx,h.y-d.speed,h.z-dz})) continue;
        }
        auto head = rotate(p.vx-camera_position.vx, p.vy-camera_position.vy, p.vz-camera_position.vz);
        const QuestEyePoint velocity{drift.x+d.speed*down.x, drift.y+d.speed*down.y, drift.z+d.speed*down.z};
        head.x -= (1.f-tickFraction)*velocity.x;
        head.y -= (1.f-tickFraction)*velocity.y;
        head.z -= (1.f-tickFraction)*velocity.z;
        if (gWeather == WEATHER_SNOW) {
            if (head.z < 120 || std::abs(head.x)>2*head.z || std::abs(head.y)>2*head.z) continue;
            const float size = 2.f + (i % 3);
            auto& q = QuestAddLampQuad();
            q.tpage = questFlatPage;
            q.clut = 0;
            q.points[0] = {head.x-size,head.y,head.z};
            q.points[1] = {head.x,head.y-size,head.z};
            q.points[2] = {head.x,head.y+size,head.z};
            q.points[3] = {head.x+size,head.y,head.z};
            q.tag.pad0 = q.tag.pad1 = q.tag.pad2 = 125;
            continue;
        }
        // The trail follows the drop's motion as the moving viewer sees it.
        const QuestEyePoint tail{head.x-velocity.x+travel.x, head.y-velocity.y+travel.y, head.z-velocity.z+travel.z};
        if (std::min(head.z,tail.z) < 160 || std::abs(head.x) > 2*head.z+128 || std::abs(head.y) > 2*head.z+128)
            continue;

        const float dx = tail.x*head.z-head.x*tail.z, dy = tail.y*head.z-head.y*tail.z;
        const float scale = std::max(1.8f, head.z*.0018f) / std::max(1.f,std::hypot(dx,dy));
        const float x = -dy*scale, y = dx*scale;
        auto& q = QuestAddLampQuad(); // Additive, depth-tested; the untextured tail tapers to black.
        q.tpage = questFlatPage;
        q.clut = 0;
        q.points[0] = {head.x-x, head.y-y, head.z};
        q.points[1] = {head.x+x, head.y+y, head.z};
        q.points[2] = {tail.x+x, tail.y+y, tail.z};
        q.points[3] = {tail.x-x, tail.y-y, tail.z};
        const int light = 54 + (d.speed-77)/2;
        q.tag.pad0 = light;
        q.tag.pad1 = light+6;
        q.tag.pad2 = light+15;
    }
}
}
