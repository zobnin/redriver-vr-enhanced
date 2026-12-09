#include <algorithm>
#include <array>
#include <cmath>
#include "street_gunfire.h"
#include "street_audio.h"
#include "street_events.h"
#include "scenery.h"
#include "world_quad.h"
#include "C/bcollide.h"
#include "C/camera.h"
#include "C/cars.h"
#include "C/cop_ai.h"
#include "C/cutscene.h"
#include "C/debris.h"
#include "C/draw.h"
#include "C/main.h"
#include "C/mission.h"
#include "C/pause.h"
#include "C/pedest.h"
#include "C/players.h"
#include "C/system.h"

namespace {
struct Shot {
    VECTOR_NOPAD from, to;
    int expires{};
};
std::array<Shot, 16> shots{};
unsigned nextShot;

float carHit(const CAR_DATA& car, const VECTOR_NOPAD& from, const VECTOR_NOPAD& to) {
    const auto& box = car.hd.oBox;
    // Project the segment onto each collision-box axis in physics coordinates.
    const int offset[] = {from.vx - box.location.vx, -from.vy - box.location.vy, from.vz - box.location.vz};
    const int delta[] = {to.vx - from.vx, from.vy - to.vy, to.vz - from.vz};
    float enter = 0, leave = 1;
    for (int col = 0; col < 3; ++col) {
        float start = 0, travel = 0;
        for (int row = 0; row < 3; ++row) {
            const float axis = car.hd.where.m[row][col] / float(ONE);
            start += axis * offset[row];
            travel += axis * delta[row];
        }
        const float half = box.length[col];
        if (std::abs(travel) < .01f) {
            if (std::abs(start) > half)
                return 1.f;
        } else {
            const float a = (-half - start) / travel, b = (half - start) / travel;
            enter = std::max(enter, std::min(a, b));
            leave = std::min(leave, std::max(a, b));
            if (enter > leave)
                return 1.f;
        }
    }
    return enter;
}

QuestEyePoint eyePoint(const VECTOR_NOPAD& point) {
    const int x = point.vx - camera_position.vx, y = point.vy - camera_position.vy,
              z = point.vz - camera_position.vz;
    auto axis = [&](int i) {
        const auto& m = inv_camera_matrix.m[i];
        return (m[0] * float(x) + m[1] * float(y) + m[2] * float(z)) / ONE;
    };
    return {axis(0), axis(1), axis(2)};
}
void streak(QuestEyePoint a, QuestEyePoint b, float width, int brightness) {
    if (std::max(a.z, b.z) < 8)
        return;
    const float x = b.x - a.x, y = b.y - a.y, scale = width / std::max(1.f, std::hypot(x, y));
    auto& q = QuestAddLampQuad();
    q.tpage = questFlatPage;
    q.clut = 0;
    q.tag.pad0 = brightness;
    q.tag.pad1 = brightness * 3 / 4;
    q.tag.pad2 = brightness / 3;
    q.points[0] = {a.x - y * scale, a.y + x * scale, a.z};
    q.points[1] = {a.x + y * scale, a.y - x * scale, a.z};
    q.points[2] = {b.x + y * scale, b.y - x * scale, b.z};
    q.points[3] = {b.x - y * scale, b.y + x * scale, b.z};
}
} // namespace

void QuestResetGunfire() {
    shots = {};
    nextShot = 0;
}

void QuestFireStreetShot(const PEDESTRIAN& actor, VECTOR_NOPAD target, bool roadblock) {
    const int unit = CityUnitsPerMetre(GameLevel);
    const int angle = ratan2(target.vx - actor.position.vx, target.vz - actor.position.vz);
    const VECTOR_NOPAD from{actor.position.vx + FIXEDH(unit / 3 * RSIN(angle)),
                            actor.position.vy - CityLength(GameLevel, 65),
                            actor.position.vz + FIXEDH(unit / 3 * RCOS(angle))};
    float first = QuestTraceBuildingWalls(from, target).fraction;
    CAR_DATA* hit = nullptr;
    for (int slot = 0; slot < MAX_CARS; ++slot) {
        auto& car = car_data[slot];
        if (car.controlType == CONTROL_TYPE_NONE || !car.ap.carCos)
            continue;
        const float fraction = carHit(car, from, target);
        if (fraction < first) {
            first = fraction;
            hit = &car;
        }
    }
    VECTOR_NOPAD end{from.vx + int((target.vx - from.vx) * first), from.vy + int((target.vy - from.vy) * first),
                     from.vz + int((target.vz - from.vz) * first)};
    shots[nextShot++ % shots.size()] = {from, end, FrameCnt + 2};
    // Separate voices let successive reports overlap and retain their own position.
    constexpr StreetSound reports[] = {StreetSound::gunshot1, StreetSound::gunshot2, StreetSound::gunshot3};
    QuestStreetCue(reports[(nextShot - 1) % std::size(reports)], from.vx, from.vy, from.vz, .95f, 85.f,
                   .98f + float(nextShot % 5) * .01f);
    if (first < 1.f) {
        VECTOR point{end.vx, end.vy, end.vz}, velocity{0, -4, 0};
        Setup_Sparks(&point, &velocity, 3, 1);
    }
    if (roadblock && unsigned(MainPlayer.playerCarId) < MAX_CARS && hit == &car_data[MainPlayer.playerCarId] &&
        !gInvincibleCar) {
        const int side = FIXEDH((end.vx - hit->hd.where.t[0]) * RCOS(hit->hd.direction) -
                                (end.vz - hit->hd.where.t[2]) * RSIN(hit->hd.direction));
        ApplyDamage(hit, side < 0 ? 2 : 5, 65, 0);
        hit->ap.needsDenting = 1;
    }
}

void QuestRoadblockFire(PEDESTRIAN& officer) {
    if (!QuestStreetGunfireEnabled() || gStopPadReads || gInGameCutsceneActive || pauseflag || game_over ||
        (officer.type != PED_ACTION_COPSTAND && officer.type != PED_ACTION_COPCROUCH) ||
        MainPlayer.playerType != PLAYER_TYPE_CAR || unsigned(MainPlayer.playerCarId) >= MAX_CARS ||
        !numRoadblockCars)
        return;
    const unsigned phase = FrameCnt + unsigned(&officer - pedestrians) * 13;
    if (phase % 37)
        return;
    const auto& car = car_data[MainPlayer.playerCarId];
    const auto& centre = car.hd.oBox.location;
    const int unit = CityUnitsPerMetre(GameLevel);
    if (std::hypot(float(centre.vx - officer.position.vx), float(centre.vz - officer.position.vz)) > 22 * unit ||
        std::abs(centre.vy + officer.position.vy) > 3 * unit)
        return;
    const unsigned n = (phase / 37 + officer.position.vx) * 2654435761u;
    VECTOR_NOPAD target{centre.vx + (int(n & 255) - 128) * unit / 128,
                        -centre.vy + (int(n >> 24) - 128) * unit / 256,
                        centre.vz + (int((n >> 8) & 255) - 128) * unit / 128};
    QuestFireStreetShot(officer, target, true);
}

void QuestDrawStreetGunfire() {
    for (const auto& shot : shots) {
        if (shot.expires <= FrameCnt)
            continue;
        const auto a = eyePoint(shot.from), b = eyePoint(shot.to);
        const float flash = CityLength(GameLevel, 18);
        streak({a.x - flash, a.y, a.z}, {a.x + flash, a.y + 1, a.z}, flash * .65f, 255);
        streak(a, b, float(CityLength(GameLevel, 3)), 165);
    }
}
