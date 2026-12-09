#include "driver2.h"
#include "driver1/cities.h"
#include "driver1/ground.h"
#include "chase_replay.h"
#include "chase_ai.h"
#include "chassis.h"
#include "surface.h"
#include "traffic_random.h"
#include "C/cars.h"
#include "C/civ_ai.h"
#include "C/convert.h"
#include "C/dr2roads.h"
#include "C/handling.h"
#include "C/mission.h"
#include "C/replays.h"
#include "C/system.h"
#include <algorithm>
#include <array>

extern char AnalogueUnpack[16];

namespace Driver1 {
namespace {
char chaseFile[] = "D1PACK1\\REPLAY.BLK";
constexpr int trafficOffset = 3000;
struct ChaseTake {
    unsigned char stream[4600];
    int32_t duration, x, y, z, heading;
    unsigned char positions[600];
};
static_assert(sizeof(ChaseTake) == 5220 && offsetof(ChaseTake, positions) == 4620);
ChaseTake take;
int chaseTick, deadline, replayFramesLeft, padOffset, repeat, nextTrafficPing;
bool chaseLoaded;
std::array<int, 23> trafficSlots;

CAR_DATA* freeCar() {
    for (int i = 0; i < MAX_CARS; ++i)
        if (!car_data[i].controlType && !reservedSlots[i]) return &car_data[i];
    return nullptr;
}

int createTrafficCar(const TrafficPoint& point, int targetX, int targetZ, int tick, int id) {
    CAR_DATA* car = freeCar();
    if (!car) return -1;
    LONGVECTOR4 pos{point.x, 0, point.z};
    EXTRA_CIV_DATA civ{};
    const int random = trafficRandom(tick, id);
    const int ps1Model = 2 + ((point.road == -2 ? tick : random) & 1);
    int model = civilianSlot(ps1Model);
    if (!gCarCleanModelPtr[model]) model = 3 - model;
    if (!gCarCleanModelPtr[model]) return -1;
    int lane = 0;
    int spawnX = point.x, spawnZ = point.z;
    if (point.road == -2) {
        civ.thrustState = CIV_AI_THRUST_STOP;
        civ.ctrlState = CIV_AI_CTRL_EMPTY;
        civ.controlFlags = CONTROL_FLAG_WAS_PARKED;
        civ.angle = point.heading;
    } else {
        if (!IS_STRAIGHT_SURFACE(point.road)) return -1;
        auto* road = GET_STRAIGHT(point.road);
        const int dx = point.x - road->Midx, dz = point.z - road->Midz;
        const int sn = RSIN(road->angle), cs = RCOS(road->angle);
        const int along = FIXEDH(dx * sn + dz * cs) + road->length / 2;
        civ.distAlongSegment = MAX(0, MIN(road->length, along));
        civ.surfInd = point.road;
        // A ping selects a road and a longitudinal position. The original road bound,
        // lead position and recorded slot determine the direction on two-way streets.
        const bool eastWest = road->angle == 1024;
        const auto* source = point.source;
        const int origin = source ? source->origin * 1500 : (eastWest ? point.x : point.z);
        bool reverse = (eastWest ? origin >= targetX : origin < targetZ) ^ bool(random & 1);
        int lateral = eastWest ? point.z : point.x;
        if (source) {
            if (!source->lanes[reverse]) reverse = !reverse;
            if (!source->lanes[reverse]) return -1;
            const int sample = trafficRandom(tick, source->id);
            const int offset = source->parking ? sample & 255 : (sample & 511) - 256;
            const int across = 1500 * (sample % source->lanes[reverse]) - offset;
            lateral = 1500 * source->firstLane[reverse] + (eastWest != reverse ? -across : across);
        }
        int best = INT_MAX;
        for (int l = 0; l < ROAD_WIDTH_IN_LANES(road); ++l) {
            if (!ROAD_IS_AI_LANE(road, l) || ROAD_IS_PARKING_ALLOWED_AT(road, l)) continue;
            int x, z;
            GetNodePos(road, nullptr, nullptr, civ.distAlongSegment, nullptr, &x, &z, l);
            const bool wrongDir = bool(ROAD_LANE_DIR(road, l)) != reverse;
            const int score = ABS((eastWest ? z : x) - lateral) + (wrongDir ? 1 << 24 : 0);
            if (score >= best) continue;
            best = score;
            lane = l;
            pos[0] = x;
            pos[2] = z;
        }
        if (best == INT_MAX) return -1;
        spawnX = pos[0];
        spawnZ = pos[2];
        if (source && bool(ROAD_LANE_DIR(road, lane)) == reverse)
            (eastWest ? spawnZ : spawnX) = lateral;
        civ.angle = (road->angle + (ROAD_LANE_DIR(road, lane) ? 2048 : 0)) & 4095;
        civ.ctrlState = CIV_AI_CTRL_DRIVE;
        civ.thrustState = CIV_AI_THRUST_ACCELERATE;
    }
    // The PS1 chase traffic mode permits close spawns, even inside another civilian's footprint.
    civ.palette = GameLevel == CITY_NEWYORK && ps1Model == 3 ? 5 : 1 + tick % 4;
    InitCar(car, civ.angle, &pos, CONTROL_TYPE_CIV_AI, model, 0, (char*)&civ);
    // InitCivState seeds its path from a Driver 2 lane centre. Start the car and
    // its first node at the lateral offset used by Driver 1 on this tick.
    if (car->ai.c.pnode) {
        car->hd.where.t[0] = car->ai.c.pnode->x = spawnX;
        car->hd.where.t[2] = car->ai.c.pnode->z = spawnZ;
        car->st.n.fposition[0] = spawnX * 16;
        car->st.n.fposition[2] = spawnZ * 16;
    }
    car->ai.c.currentLane = lane;
    ++numCivCars;
    return car->id;
}
} // namespace

void resetChase() {
    chaseTick = deadline = replayFramesLeft = padOffset = repeat = nextTrafficPing = 0;
    chaseLoaded = false;
}

bool loadChase(int entry, int& x, int& z, int& heading) {
    int offset;
    resetChase();
    if (LoadfileSeg(chaseFile, reinterpret_cast<char*>(&offset), entry * 4, sizeof(offset)) != sizeof(offset) ||
        offset < 0 || LoadfileSeg(chaseFile, reinterpret_cast<char*>(&take), offset, sizeof(take)) != sizeof(take))
        return false;
    if (take.duration <= 0 || take.duration > 30000) return false;
    // Some retail takes extend the pad runs into the start of the ping table.
    for (int ticks = 0, padBytes = 0; ticks < take.duration; padBytes += 3) {
        if (padBytes + 3 > int(sizeof(take.stream))) return false;
        ticks += take.stream[padBytes + 2] + 1;
    }
    x = take.x;
    z = take.z;
    heading = take.heading & 4095;
    deadline = replayFramesLeft = take.duration;
    chaseLoaded = true;
    trafficSlots.fill(-1);
    Driver1ResetChaseRoute(take.positions, take.duration);
    return true;
}

int spawnChaseLead(int entry, int modelSlot, int palette) {
    CAR_DATA* car = freeCar();
    if (!car || !gCarCleanModelPtr[modelSlot]) return -1;
    LONGVECTOR4 start{};
    int heading;
    if (!loadChase(entry, start[0], start[2], heading)) return -1;
    start[1] = take.y;
    InitCar(car, heading, &start, CONTROL_TYPE_LEAD_AI, modelSlot, palette, nullptr);
    return car->id;
}

void forgetTrafficCar(int slot) {
    if (!chaseLoaded) return;
    for (int& mapped : trafficSlots)
        if (mapped == slot) mapped = -1;
}

bool recordedTrafficCar(int slot) {
    if (!chaseLoaded) return false;
    return std::find(trafficSlots.begin(), trafficSlots.end(), slot) != trafficSlots.end();
}

bool stepChaseTraffic() {
    if (!chaseLoaded || !haveGround()) return false;
    if (!maxCivCars || chaseTick >= take.duration - 20) return true;
    int x = take.x, z = take.z;
    for (int i = 0; i < MAX_CARS; ++i)
        if (car_data[i].controlType == CONTROL_TYPE_LEAD_AI) {
            x = car_data[i].hd.where.t[0];
            z = car_data[i].hd.where.t[2];
            break;
        }
    while (nextTrafficPing < 400) {
        const auto* p = take.stream + trafficOffset + 4 * nextTrafficPing;
        const int frame = int16_t(p[0] | (p[1] << 8));
        if (frame > chaseTick) break;
        ++nextTrafficPing;
        if (p[3] == 255) continue;
        const unsigned id = p[2];
        if (id >= trafficSlots.size()) continue;
        int& slot = trafficSlots[id];
        if (slot >= 0 && car_data[slot].controlType == CONTROL_TYPE_CIV_AI) PingOutCar(&car_data[slot]);
        slot = -1;
        if (p[3] == 254) continue; // The recorded civilian left the scene.
        TrafficPoint point;
        if (Driver1::trafficPoint(x, z, p[3], point)) slot = createTrafficCar(point, x, z, chaseTick, id);
    }
    return true;
}

int chaseFramesLeft() {
    return deadline - chaseTick;
}

void resetChaseTimer() {
    if (!chaseLoaded) return;
    deadline = chaseTick + take.duration;
}

void showChaseTimer() {
    Mission.timer[0].showPaused(chaseFramesLeft() * MR_TIMER::unitsPerTick);
}

bool stepChaseCar(CAR_DATA* car) {
    if (chaseTick >= deadline) return false;
    if (!chaseTick) setReplayStartPose(*car, take.heading, take.y);
    // The mission deadline advances once per simulation tick even when the
    // local route correction pauses or seeks the controller stream.
    ++chaseTick;
    if (replayFramesLeft <= 0) {
        ProcessCarPad(car, 0, 0, 0);
        return true;
    }
    if (!Driver1RecoveringChase()) {
        auto* pad = take.stream + padOffset;
        if (!repeat) repeat = pad[2] + 1;
        const int angle = pad[0] & 15;
        ProcessCarPad(car, ((pad[0] << 8) | pad[1]) & 0xa0fc, AnalogueUnpack[angle], angle ? 1 : 0);
        if (!--repeat) padOffset += 3;
    }
    Driver1FollowChaseRoute(*car);
    if (Driver1RecoveringChase()) return true;
    const int resume = Driver1TakeResumeTick();
    if (resume >= 0) {
        int tick = 0;
        padOffset = 0;
        while (tick + take.stream[padOffset+2] + 1 <= resume && tick < take.duration) {
            tick += take.stream[padOffset+2] + 1;
            padOffset += 3;
        }
        repeat = tick + take.stream[padOffset+2] + 1 - resume;
        replayFramesLeft = take.duration - resume;
        return true;
    }
    --replayFramesLeft;
    return true;
}

} // namespace Driver1
