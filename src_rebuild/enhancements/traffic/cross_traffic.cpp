#include <algorithm>
#include <array>
#include <cmath>
#include <vector>
#include "driver2.h"
#include "settings.h"
#include "C/camera.h"
#include "C/cars.h"
#include "C/civ_ai.h"
#include "C/cutscene.h"
#include "C/dr2roads.h"
#include "C/main.h"
#include "C/map.h"
#include "C/mission.h"
#include "C/players.h"
#include "scenery.h"
#include "distant_cars.h"
#include "traffic_lanes.h"
#include "actor_appearance.h"

namespace quest_traffic {
namespace {
constexpr int samples = 15;
struct Crossing {
    int junction, arm, heading;
    VECTOR_NOPAD lane[samples];
};
struct Passing {
    const Crossing* route{};
    int start, duration, model, palette;
};
std::vector<Crossing> crossings;
std::array<Passing, 8> passing;
VECTOR_NOPAD previousEye{};
bool havePreviousEye = false;
VECTOR_NOPAD observer() {
    const auto& p = MainPlayer.cameraPos;
    return {p.vx, p.vy, p.vz};
}
} // namespace

unsigned hash(unsigned v) {
    v ^= v >> 16;
    v *= 0x7feb352du;
    v ^= v >> 15;
    v *= 0x846ca68bu;
    return v ^ (v >> 16);
}
float separation(const VECTOR_NOPAD& a, const VECTOR_NOPAD& b) {
    return hypotf(float(a.vx - b.vx), float(a.vz - b.vz));
}
VECTOR_NOPAD laneEnd(const DRIVER2_STRAIGHT& r, int lane, bool high) {
    const float sn = RSIN(r.angle) / float(ONE), cs = RCOS(r.angle) / float(ONE);
    const int along = (high ? 1 : -1) * (r.length / 2);
    const int side = ROAD_LANES_COUNT(&r) * 512 - lane * 512 - 256;
    return {r.Midx + int(along * sn + side * cs), 0, r.Midz + int(along * cs - side * sn)};
}
bool usable(const DRIVER2_STRAIGHT& r, int lane, bool reverse) {
    return ROAD_IS_AI_LANE(&r, lane) && !ROAD_IS_PARKING_ALLOWED_AT(&r, lane) &&
           bool(ROAD_LANE_DIR(&r, lane)) == reverse;
}
namespace {
void addCrossing(int junction, int arm) {
    const int metre = CurrentTrafficDistances().metre(), step = 4 * metre;
    const auto& j = Driver2JunctionsPtr[junction];
    const int from = j.ExitIdx[arm], to = j.ExitIdx[(arm + 2) % 4];
    if (!IS_STRAIGHT_SURFACE(from) || !IS_STRAIGHT_SURFACE(to) || from == to)
        return;
    const auto& a = *GET_STRAIGHT(from);
    const auto& b = *GET_STRAIGHT(to);
    if (a.length < 30 * metre || b.length < 30 * metre || a.angle >= 2048 || b.angle >= 2048)
        return;
    const float sx = RSIN(a.angle) / float(ONE), sz = RCOS(a.angle) / float(ONE);
    const int sign = (b.Midx - a.Midx) * sx + (b.Midz - a.Midz) * sz > 0 ? 1 : -1;
    const int heading = (a.angle + (sign < 0 ? 2048 : 0)) & 4095;
    const float dx = sx * sign, dz = sz * sign;
    const float bx = RSIN(b.angle) / float(ONE), bz = RCOS(b.angle) / float(ONE);
    const float agreement = bx * dx + bz * dz;
    if (std::abs(agreement) < .995f)
        return;
    // Pick a through lane whose two ends line up across the junction.
    VECTOR_NOPAD centre{};
    float best = 1.25f * metre;
    for (int i = 0; i < int(ROAD_WIDTH_IN_LANES(&a)); ++i) {
        if (!usable(a, i, sign < 0))
            continue;
        const auto p = laneEnd(a, i, sign > 0);
        for (int k = 0; k < int(ROAD_WIDTH_IN_LANES(&b)); ++k) {
            if (!usable(b, k, agreement < 0))
                continue;
            const auto q = laneEnd(b, k, agreement < 0);
            const float ex = q.vx - p.vx, ez = q.vz - p.vz, lateral = std::abs(ex * dz - ez * dx);
            const float gap = ex * dx + ez * dz;
            if (lateral >= best || gap < -metre || gap > 36 * metre)
                continue;
            best = lateral;
            centre = {(p.vx + q.vx) / 2, 0, (p.vz + q.vz) / 2};
        }
    }
    if (best >= 1.25f * metre)
        return;
    Crossing route{junction, arm, heading, {}};
    for (int i = 0; i < samples; ++i) {
        const int along = (i - samples / 2) * step;
        auto& p = route.lane[i];
        p.vx = centre.vx + std::lround(along * dx);
        p.vz = centre.vz + std::lround(along * dz);
        int road;
        if (!QuestRoadDeck(p.vx, p.vz, road, p.vy) ||
            (road != from && road != to && road != (junction | 0x2000)) ||
            (i && std::abs(p.vy - route.lane[i - 1].vy) > step / 5))
            return;
    }
    crossings.push_back(route);
}
VECTOR_NOPAD position(const Passing& car, float tick) {
    const float t = std::clamp((tick - car.start) / car.duration, 0.f, 1.f) * (samples - 1);
    const int i = std::min(int(t), samples - 2);
    const auto& a = car.route->lane[i];
    const auto& b = car.route->lane[i + 1];
    auto lerp = [&](int x, int y) { return x + int((t - i) * (y - x)); };
    return {lerp(a.vx, b.vx), lerp(a.vy, b.vy), lerp(a.vz, b.vz)};
}
} // namespace

bool hidden(const VECTOR_NOPAD& eye, const VECTOR_NOPAD& p, int heading) {
    // Test both ends of the roof; occluding a bumper alone is insufficient.
    const int dx = RSIN(heading) * 660 / ONE, dz = RCOS(heading) * 660 / ONE;
    return QuestBuildingHides(eye, {p.vx + dx, p.vy - 380, p.vz + dz}) &&
           QuestBuildingHides(eye, {p.vx - dx, p.vy - 380, p.vz - dz});
}
bool crossingUsesJunction(int junction, int fromTick, int toTick) {
    return std::any_of(passing.begin(), passing.end(), [&](const Passing& p) {
        return p.route && p.route->junction == junction && fromTick <= p.start + 3*p.duration/4 &&
               p.start + p.duration/4 <= toTick;
    });
}
static bool enabled() {
    return EnhancementEnabled(Enhancement::traffic) && QuestHasCity() && MissionHeader && !(MissionHeader->type & 4) && !gInGameCutsceneActive;
}
} // namespace

using namespace quest_traffic;

void QuestInitCrossTraffic() {
    passing = {};
    crossings.clear();
    buildAvenues();
    havePreviousEye = false;
    if (!QuestHasCity() || !Driver2JunctionsPtr || !Driver2StraightsPtr)
        return;
    for (int j = 0; j < NumDriver2Junctions; ++j)
        for (int arm = 0; arm < 4; ++arm)
            addCrossing(j, arm);
}

void QuestStepCrossTraffic() {
    if (!enabled()) {
        clearAvenueCars();
        passing = {};
        havePreviousEye = false;
        return;
    }
    const auto distances = CurrentTrafficDistances();
    const int metre = distances.metre(), nearEdge = distances.backgroundStartMetres();
    const auto eye = observer();
    if (havePreviousEye && separation(eye, previousEye) > 8*metre) {
        // A camera cut is a new viewpoint, not a velocity to extrapolate.
        clearAvenueCars();
        passing = {};
        havePreviousEye = false;
    }
    const int vx = havePreviousEye ? eye.vx - previousEye.vx : 0;
    const int vz = havePreviousEye ? eye.vz - previousEye.vz : 0;
    previousEye = eye;
    havePreviousEye = true;
    const int now = CameraCnt;
    for (auto& car : passing) {
        if (!car.route)
            continue;
        const int elapsed = now - car.start;
        if (elapsed < 0 || elapsed >= car.duration || separation(eye, position(car, float(now))) < nearEdge * metre)
            car = {};
        else if (elapsed > car.duration / 2 && (now & 3) == 0 &&
                 hidden(eye, position(car, float(now)), car.route->heading))
            car = {};
    }
    const int occupiedCrossings = int(std::count_if(passing.begin(), passing.end(),
        [](const Passing& p) { return p.route != nullptr; }));
    const int avenueCars = stepAvenues(eye, vx, vz, now, int(passing.size()) - occupiedCrossings, !crossings.empty());
    int freeSlots = int(passing.size()) - occupiedCrossings - avenueCars;
    if ((now & 7) != 0 || freeSlots <= 0)
        return;
    for (const auto& r : crossings) {
        const unsigned seed = hash((r.junction * 4u + r.arm) ^ ((GameLevel + 1u) * 0x9e3779b9u));
        const int cycle = 512, duration = 94 + int(seed % 30);
        // Traffic lights repeat every 512 simulation ticks. Cross during the green interval.
        const bool signals = Driver2JunctionsPtr[r.junction].flags & 1;
        const int middle = signals ? (r.arm % 2 ? 0 : 256) + 32 + int(seed % 76) : int(seed % cycle);
        if (((now - frameStart - middle + duration / 2) & (cycle - 1)) >= 8)
            continue;
        if (avenueUsesJunction(r.junction, now + duration/4, now + 3*duration/4)) continue;
        const auto& mid = r.lane[samples / 2];
        const float d = separation(mid, eye);
        if (d < 155 * metre || d > CityViewRadius(GameLevel) - 15 * metre)
            continue;
        const float along =
            (mid.vx - eye.vx) * RSIN(r.heading) / float(ONE) + (mid.vz - eye.vz) * RCOS(r.heading) / float(ONE);
        if (std::abs(along) > d * .63f)
            continue;
        if (std::any_of(passing.begin(), passing.end(),
                        [&](const Passing& p) { return p.route && p.route->junction == r.junction; }))
            continue;
        auto free = std::find_if(passing.begin(), passing.end(), [](const Passing& p) { return !p.route; });
        if (free == passing.end())
            break;
        const VECTOR_NOPAD predicted{eye.vx + vx * duration, eye.vy, eye.vz + vz * duration};
        if (separation(mid, predicted) < (nearEdge + 25) * metre || !hidden(predicted, r.lane[samples - 1], r.heading))
            continue;
        if (!hidden(eye, r.lane[0], r.heading) || !hidden(eye, r.lane[samples - 1], r.heading))
            continue;
        if (hidden(eye, mid, r.heading))
            continue;
        // A pursuit target or a parked mission vehicle can already occupy the distant road.
        // Give the full crossing to the simulated vehicle in that case.
        const bool occupied = std::any_of(car_data, car_data + MAX_CARS, [&](const CAR_DATA& car) {
            if (car.controlType == CONTROL_TYPE_NONE)
                return false;
            const auto& t = car.hd.where.t;
            const float x = float(t[0] - mid.vx), z = float(t[2] - mid.vz);
            const float sn = RSIN(r.heading) / float(ONE), cs = RCOS(r.heading) / float(ONE);
            return std::abs(x * cs - z * sn) < 4 * metre && std::abs(x * sn + z * cs) < 34 * metre &&
                   std::abs(-t[1] - mid.vy) < 4 * metre;
        });
        if (occupied)
            continue;
        const unsigned variant = hash(seed + unsigned(now >> 9));
        const int model = variant % 3;
        if (!gCarCleanModelPtr[model])
            continue;
        *free = {&r, now, duration, model, int((variant >> 8) % 6)};
        if (!--freeSlots) break;
    }
}

void QuestDrawCrossTraffic(float fraction) {
    if (!enabled()) return;
    const auto distances = CurrentTrafficDistances();
    const int metre = distances.metre();
    drawAvenues(observer(), float(CameraCnt - 1) + fraction);
    for (const auto& car : passing)
        if (car.route) {
            const float tick = float(CameraCnt - 1) + fraction;
            const auto p = position(car, tick);
            const float metres = separation(p, observer()) / metre;
            // A sharp turn can uncover an exit that was sheltered at spawn. Fade on
            // the moving approach to the endpoint, before the lane or gameplay range ends.
            const float coverage =
                std::clamp(std::min({QuestAppearance::entrance(tick - car.start), (metres - distances.backgroundStartMetres()) / 25.f,
                                     (CityViewRadius(GameLevel) / float(metre) - metres) / 24.f,
                                     (car.duration - (tick - car.start)) / 14.f}),
                           0.f, 1.f);
            if (coverage > 0.f)
                QuestDrawCrossingBody(car.model, car.palette, p, car.route->heading, coverage);
        }
}
