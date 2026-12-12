#include <algorithm>
#include <array>
#include <cmath>
#include "driver2.h"
#include "street_events.h"
#include "street_gunfire.h"
#include "street_event_site.h"
#include "street_population.h"
#include "settings.h"
#include "streets.h"
#include "drive.h"
#include "driver1/runtime/chase_ai.h"
#include "ride_menu.h"
#include "C/cars.h"
#include "C/civ_ai.h"
#include "C/cosmetic.h"
#include "C/cutscene.h"
#include "C/dr2roads.h"
#include "C/felony.h"
#include "C/gamesnd.h"
#include "C/glaunch.h"
#include "C/main.h"
#include "C/motion_c.h"
#include "C/mission.h"
#include "C/objcoll.h"
#include "C/pedest.h"
#include "C/pause.h"
#include "C/players.h"

namespace street_events {
constexpr int metre = 256;
constexpr int kinds = int(Event::count);
StreetRecording recording;
unsigned randomState, tick, nextAttempt, finishTick, workerSeed;
bool enabled;
Event active = Event::count, last = Event::count;
CAR_DATA *driver{}, *patrol{}, *parked{};
PEDESTRIAN* porter{};
std::array<XZPAIR, 40> trail;
int oldest, points;
unsigned slowChaseTicks;

unsigned next(unsigned n) {
    randomState = randomState * 1664525u + 1013904223u;
    return unsigned((uint64_t(randomState) * n) >> 32);
}
int distance(int x, int z, int bx, int bz) { return int(std::hypot(float(x - bx), float(z - bz))); }
bool modernStreetEvents() { return recording.newEncounters; }
bool missionCar(const CAR_DATA& car) {
    if (car.inform || car.controlType == CONTROL_TYPE_LEAD_AI || car.controlType == CONTROL_TYPE_CUTSCENE)
        return true;
    for (int i = 0; i < NumPlayers; ++i)
        if (player[i].targetCarId == car.id || player[i].playerCarId == car.id)
            return true;
    return false;
}
bool ambientCar(const CAR_DATA* car) {
    return car && car->controlType == CONTROL_TYPE_CIV_AI && unsigned(car->id) < MAX_CARS &&
           !car->inform && !reservedSlots[car->id] &&
           (GameType == GAME_TAKEADRIVE || !missionCar(*car));
}
bool inRange(int x, int z, int y) {
    const auto& p = MainPlayer.pos;
    const int d = distance(x, z, p[0], p[2]);
    if (d < 18 * metre || d > 60 * metre || std::abs(y - p[1]) >= 700)
        return false;
    if (GameType != GAME_TAKEADRIVE) {
        // Keep the spawn clear of the next second of a scripted vehicle's route.
        for (int i = 0; i < MAX_CARS; ++i) {
            const auto& c = car_data[i];
            if (c.controlType == CONTROL_TYPE_NONE || !missionCar(c) || std::abs(c.hd.where.t[1] - y) > 500)
                continue;
            const float dx = x - c.hd.where.t[0], dz = z - c.hd.where.t[2];
            constexpr float oneSecond = float(driveGameHz) / ONE;
            const float vx = c.st.n.linearVelocity[0] * oneSecond, vz = c.st.n.linearVelocity[2] * oneSecond;
            const float t = std::clamp((dx * vx + dz * vz) / std::max(1.f, vx * vx + vz * vz), 0.f, 1.f);
            if (std::hypot(dx - t * vx, dz - t * vz) < 6 * metre)
                return false;
        }
    }
    return true;
}
bool ground(int x, int z, int hint, int& type, int& height) {
    if (!QuestRoadMapResidentAt(x, z))
        return false;
    VECTOR pos{x, hint, z};
    auto* plane = QuestStaticGroundCell(&pos);
    if (!plane)
        return false;
    type = plane->surface;
    height = sdHeightOnPlane(&pos, plane);
    return !QuestPedestrianExcluded(x, z, -height);
}
bool footpath(int surface) { return surface == 12 || surface == SURF_CONCRETE || surface == SURF_ALLEY; }
bool clear(int x, int z, int y, int gap) {
    for (const auto& c : car_data) {
        if (c.controlType == CONTROL_TYPE_NONE || std::abs(c.hd.where.t[1] - y) > 400)
            continue;
        if (distance(x, z, c.hd.where.t[0], c.hd.where.t[2]) < gap)
            return false;
    }
    return true;
}

VECTOR Road::at(int side, int along) const {
    const int sn = RSIN(angle), cs = RCOS(angle);
    return {x + FIXED(side * cs + along * sn), y, z + FIXED(-side * sn + along * cs)};
}
Road crossingRoad{};
int crossingSide;
unsigned companionTick;
bool roadAt(int x, int z, Road& r) {
    int type, height;
    if (!ground(x, z, MainPlayer.pos[1], type, height) || !IS_STRAIGHT_SURFACE(type - 32))
        return false;
    const int id = type - 32;
    const auto& s = *GET_STRAIGHT(id);
    const int dx = x - s.Midx, dz = z - s.Midz, sn = RSIN(s.angle), cs = RCOS(s.angle);
    const int along = FIXED(dx * sn + dz * cs);
    if (std::abs(along) + 550 >= s.length / 2)
        return false;
    r = {s.Midx + FIXED(along * sn),      s.Midz + FIXED(along * cs),   height, s.angle,
         int(ROAD_LANES_COUNT(&s)) * 512, int(ROAD_WIDTH_IN_LANES(&s)), id};
    return r.lanes >= 2 && r.lanes <= 12;
}
bool sidewalk(const Road& r, int sign, VECTOR& out, int along) {
    for (int offset = 110; offset <= 920; offset += 135) {
        auto p = r.at(sign * (r.halfWidth + offset), along);
        int t, h;
        if (!ground(p.vx, p.vz, r.y, t, h) || !footpath(t) || std::abs(h - r.y) > 160)
            continue;
        p.vy = h + 90;
        if (!CellEmpty(&p, 90, true))
            continue;
        p.vy = h;
        out = p;
        return true;
    }
    return false;
}
int travelHeading() {
    if (MainPlayer.playerType == PLAYER_TYPE_CAR && MainPlayer.playerCarId >= 0 &&
        MainPlayer.playerCarId < MAX_CARS)
        return car_data[MainPlayer.playerCarId].hd.direction;
    return MainPlayer.dir;
}
bool tooCloseAhead(int x, int z) {
    const auto& p = MainPlayer.pos;
    const int dx = x - p[0], dz = z - p[2];
    const int heading = travelHeading();
    return distance(x, z, p[0], p[2]) < 32 * metre && FIXED(dx * RSIN(heading) + dz * RCOS(heading)) > 300;
}
void resumeTraffic(CAR_DATA& car, const Road& r) {
    EXTRA_CIV_DATA data{};
    data.surfInd = r.id;
    if (recording.newEncounters) {
        const auto& s = *GET_STRAIGHT(r.id);
        const auto& pos = car.hd.where.t;
        const int along =
            int((int64_t(pos[0] - s.Midx) * RSIN(s.angle) + int64_t(pos[2] - s.Midz) * RCOS(s.angle)) / ONE);
        data.distAlongSegment = std::clamp(s.length / 2 + along, 0, int(s.length));
    }
    data.thrustState = CIV_AI_THRUST_ACCELERATE;
    car.ai.c = {};
    InitCivState(&car, &data);
}
// Seed the civilian planner at the nearest legal lane, including exits if a
// pursuit ended in a junction. The first route node can be inside the lane;
// the physical car stays exactly where the encounter left it.
void rejoinTraffic(CAR_DATA& car) {
    const auto& pos = car.hd.where.t;
    int bestCost = INT_MAX, bestLane = 0, nodeX = 0, nodeZ = 0;
    EXTRA_CIV_DATA route{};
    auto consider = [&](int id) {
        DRIVER2_ROAD_INFO info{};
        if (!GetSurfaceRoadInfo(&info, id))
            return;
        int along, heading;
        if (info.straight) {
            const auto& s = *info.straight;
            if (s.angle < 0 || s.angle >= 2048 || s.length <= 0)
                return;
            const int64_t dot =
                int64_t(pos[0] - s.Midx) * RSIN(s.angle) + int64_t(pos[2] - s.Midz) * RCOS(s.angle);
            along = std::clamp(int(s.length / 2 + dot / ONE), 0, int(s.length));
            heading = s.angle;
        } else {
            const auto& c = *info.curve;
            const int arc = (c.end - c.start) & 4095;
            int angle = (ratan2(pos[0] - c.Midx, pos[2] - c.Midz) - c.start) & 4095;
            if (angle > arc)
                angle = 4096 - angle < angle - arc ? 0 : arc;
            along = angle & (c.inside < 10 ? 0xf80 : c.inside < 20 ? 0xfc0 : 0xfe0);
            heading = c.start + along + 1024;
        }
        for (int lane = 0; lane < int(ROAD_WIDTH_IN_LANES(&info)); ++lane) {
            if (!ROAD_IS_AI_LANE(&info, lane) || ROAD_IS_PARKING_ALLOWED_AT(&info, lane))
                continue;
            const int yaw = (heading + ROAD_LANE_DIR(&info, lane) * 2048) & 4095;
            int x, z;
            GetNodePos(info.straight, nullptr, info.curve, along, nullptr, &x, &z, lane);
            const int cost = distance(pos[0], pos[2], x, z) + std::abs(DIFF_ANGLES(car.hd.direction, yaw));
            if (cost >= bestCost)
                continue;
            bestCost = cost;
            bestLane = lane;
            nodeX = x;
            nodeZ = z;
            route.surfInd = id;
            route.angle = yaw;
            route.distAlongSegment = along;
        }
    };
    auto inspect = [&](int x, int z) {
        int t, h;
        if (!ground(x, z, pos[1], t, h) || std::abs(h - pos[1]) > 600)
            return;
        const int id = t - 32;
        if (IS_JUNCTION_SURFACE(id)) {
            for (int exit : GET_JUNCTION(id)->ExitIdx)
                if (IS_ROAD_SURFACE(exit))
                    consider(exit);
        } else if (IS_ROAD_SURFACE(id))
            consider(id);
    };
    inspect(pos[0], pos[2]);
    if (bestCost == INT_MAX)
        for (int dir = 0; dir < 4096; dir += 512)
            inspect(pos[0] + FIXEDH(1500 * RSIN(dir)), pos[2] + FIXEDH(1500 * RCOS(dir)));
    if (bestCost == INT_MAX)
        return;
    const int x = pos[0], z = pos[2];
    car.controlFlags &= ~(CONTROL_FLAG_WAS_PARKED | CONTROL_FLAG_COP_SLEEPING);
    car.ai.c = {};
    car.ai.c.currentLane = bestLane;
    route.thrustState = CIV_AI_THRUST_ACCELERATE;
    car.hd.where.t[0] = nodeX;
    car.hd.where.t[2] = nodeZ;
    InitCivState(&car, &route);
    car.ai.c.currentLane = bestLane;
    car.hd.where.t[0] = x;
    car.hd.where.t[2] = z;
}

bool eligible(const CAR_DATA& c) {
    return ambientCar(&c) && c.controlFlags == 0 &&
           c.ai.c.ctrlState == CIV_AI_CTRL_DRIVE && c.ai.c.thrustState == CIV_AI_THRUST_ACCELERATE &&
           c.ai.c.pnode && c.totalDamage < 600 && !CarHasSiren(c.ap.model) &&
           inRange(c.hd.where.t[0], c.hd.where.t[2], c.hd.where.t[1]);
}
bool carSpace() {
    if (numCivCars >= maxCivCars || (GameType != GAME_TAKEADRIVE && (Mission.CarTarget || requestStationaryCivCar)))
        return false;
    int free = 0;
    for (int i = 0; i < MAX_CARS; i++)
        free += car_data[i].controlType == CONTROL_TYPE_NONE && !reservedSlots[i];
    return free >= 3;
}
int parkCar(VECTOR p, int yaw, int model) {
    VECTOR check = p;
    check.vy += 120;
    if (!clear(p.vx, p.vz, p.vy, 1400) || !CellEmpty(&check, 300, true))
        return -1;
    LONGVECTOR4 pos{p.vx, p.vy, p.vz};
    // Police and detailed bodies such as the cab keep their own paint.
    return CreateStationaryCivCar(yaw & 4095, 0, 0, &pos, model, model > 0 && model <= 4 ? int(next(6)) : 0, 0);
}
int bodyModel(bool cargo) {
    int best = -1, score = -1;
    for (int i = 0; i < SPECIAL_CAR_SLOT; i++) {
        const int model = residentCarModels[i];
        if (model <= 0 || model > 4 || CarHasSiren(i))
            continue;
        const auto& box = car_cosmetics[i].colBox;
        const int s = cargo ? int(box.vy) * box.vz : int(next(1024));
        if (s > score) {
            score = s;
            best = model;
        }
    }
    return best;
}

void walkOn(PEDESTRIAN* p) {
    p->type = PED_ACTION_CIVWALK;
    p->fpRestState = CivPedWalk;
    SetupCivPedWalk(p);
}
void crossStreet(PEDESTRIAN* p) {
    const int dx = p->target.vx - p->position.vx, dz = p->target.vz - p->position.vz;
    const int remaining = distance(dx, dz, 0, 0);
    if (remaining < 42) {
        walkOn(p);
        return;
    }
    const int step = std::min(remaining, int(p->speed));
    const int x = p->position.vx + dx * step / remaining, z = p->position.vz + dz * step / remaining;
    int t, h;
    if (!ground(x, z, -p->position.vy - 130, t, h) ||
        (t < 32 && !footpath(t) && !(GameType == GAME_SECRET && t == SURF_GRASS)) ||
        std::abs(h + p->position.vy + 130) > 170) {
        walkOn(p);
        return;
    }
    p->dir.vy = (ratan2(dx, dz) + 2048) & 4095;
    p->position = {x, -h - 130, z};
    p->frame1 = (p->frame1 + 1) % 31;
}
bool spawnRunner(const VECTOR& from, const VECTOR& to, int surface) {
    if (!inRange(from.vx, from.vz, from.vy) || tooCloseAhead(from.vx, from.vz) ||
        !clear(from.vx, from.vz, from.vy, 750))
        return false;
    const int steps = std::max(1, distance(from.vx, from.vz, to.vx, to.vz) / 160);
    int prev = from.vy;
    for (int i = 1; i <= steps; i++) {
        int x = from.vx + (to.vx - from.vx) * i / steps, z = from.vz + (to.vz - from.vz) * i / steps, t, h;
        if (!ground(x, z, prev, t, h) || (t != surface && !footpath(t)) || std::abs(h - prev) > 90)
            return false;
        VECTOR test{x, h + 90, z};
        if (!CellEmpty(&test, 85, true))
            return false;
        prev = h;
    }
    if (num_pedestrians >= MAX_PLACED_PEDS || ThisMotion <= PED_ACTION_CIVRUN)
        return false;
    auto* p = CreatePedestrian();
    if (!p)
        return false;
    p->pedType = CIVILIAN;
    p->padId = -1;
    p->pallet = next(5) + 16 * next(5);
    p->type = PED_ACTION_CIVRUN;
    SetupCivPedWalk(p);
    p->position = {from.vx, -from.vy - 130, from.vz};
    p->target = to;
    p->speed = 30 + next(11);
    p->fpRestState = crossStreet;
    crossStreet(p);
    return true;
}

bool startCrossing(const Road& r, int sign) {
    VECTOR from{}, to{};
    return sidewalk(r, sign, from) && sidewalk(r, -sign, to, 170) && spawnRunner(from, to, r.id + 32);
}

// Secret circuits have paved track and grass shoulders but no civilian lane graph.
bool trackside(Event kind, int x, int z, int angle) {
    int t, h;
    if ((kind != Event::crossing && kind != Event::parking) ||
        !ground(x, z, MainPlayer.pos[1], t, h) || t != SURF_GRASS || !inRange(x, z, h) || tooCloseAhead(x, z))
        return false;
    const VECTOR start{x, h, z};
    for (int i = 0; i < 8; ++i) {
        const Road edge{x, z, h, angle + i * 512, 0, 0, -1};
        int kerb = 0;
        int height = h;
        for (int offset = 320; offset <= 2000; offset += 240) {
            const auto p = edge.at(0, offset);
            int nextHeight;
            if (!ground(p.vx, p.vz, height, t, nextHeight) || std::abs(nextHeight - height) > 90 ||
                (t != SURF_GRASS && t != SURF_CONCRETE))
                break;
            height = nextHeight;
            if (t == SURF_CONCRETE) {
                kerb = offset;
                break;
            }
        }
        if (!kerb || std::abs(height - h) > 100)
            continue;
        if (kind == Event::parking) {
            if (!carSpace())
                return false;
            bool supported = true;
            // This car stays on the verge. Don't assign it a route on the circuit.
            for (int along : {-310, 310}) {
                for (int across : {-170, 170}) {
                    const VECTOR wheel = edge.at(along, across);
                    supported &= ground(wheel.vx, wheel.vz, h, t, height) &&
                                 t == SURF_GRASS && std::abs(height - h) < 60;
                }
            }
            if (!supported)
                continue;
            const int model = bodyModel(false);
            const int id = model < 0 ? -1 : parkCar(start, edge.angle + 1024, model);
            if (id < 0)
                continue;
            parked = &car_data[id];
            return true;
        }
        for (int length = kerb + 200; length <= kerb + 6400; length += 200) {
            auto other = edge.at(0, length);
            if (!ground(other.vx, other.vz, height, t, other.vy))
                break;
            height = other.vy;
            if (t == SURF_GRASS) {
                if (length - kerb >= 600 && spawnRunner(start, other, SURF_GRASS)) {
                    companionTick = 0;
                    return true;
                }
                break;
            }
            if (t != SURF_CONCRETE)
                break;
        }
    }
    return false;
}

bool roadside(Event kind, const Road& r, int sign) {
    if (kind >= Event::spill)
        return startIncident(kind, r, sign);
    if (kind == Event::crossing) {
        if (!startCrossing(r, sign))
            return false;
        crossingRoad = r;
        crossingSide = sign;
        companionTick = next(3) == 0 ? tick + 12 + next(21) : 0;
        return true;
    }
    if (!carSpace())
        return false;
    const auto& s = *GET_STRAIGHT(r.id);
    const int outer = sign > 0 ? 0 : r.lanes - 1;
    int lane = outer;
    // Double-park alongside the legal parking strip, or stop in the outer traffic lane.
    if (kind == Event::parking && ROAD_IS_PARKING_ALLOWED_AT(&s, outer))
        lane += sign;
    if (!ROAD_IS_AI_LANE(&s, lane) && !ROAD_IS_PARKING_ALLOWED_AT(&s, lane))
        return false;
    const bool reverse = ROAD_LANE_DIR(&s, lane);
    const int yaw = (r.angle + (reverse ? 2048 : 0)) & 4095;
    VECTOR p = r.at(r.halfWidth - (lane * 512 + 256) + sign * 65, 0), kerb{};
    int surface, height;
    if (!inRange(p.vx, p.vz, p.vy) || tooCloseAhead(p.vx, p.vz) || !ground(p.vx, p.vz, p.vy, surface, height) ||
        surface != r.id + 32 || !sidewalk(r, sign, kerb, reverse ? 660 : -660))
        return false;
    p.vy = height;
    const int model = bodyModel(kind == Event::delivery);
    if (model < 0 || !clear(p.vx, p.vz, p.vy, 1400))
        return false;
    if (kind == Event::delivery) {
        workerSeed = next(0x7fffffff);
        porter = QuestShopPorter(kerb.vx, kerb.vy, kerb.vz, workerSeed);
        if (!porter)
            return false;
    }
    int slot = parkCar(p, yaw + (kind == Event::parking ? sign * 105 : 0), model);
    if (slot < 0) {
        if (porter)
            DestroyPedestrian(porter);
        porter = nullptr;
        return false;
    }
    parked = &car_data[slot];
    return true;
}

bool playerHasPriority() {
    return recording.yieldChaseToPlayer && *GetPlayerFelony(&MainPlayer) != 0;
}

struct JunctionRun {
    XZPAIR start;
    int heading, crossingHeading, entry, finish, initialDamage, peakSpeed;
    unsigned deadline;

    int travel(const CAR_DATA& car) const {
        const auto& p = car.hd.where.t;
        return int((int64_t(p[0]-start.x)*RSIN(heading) + int64_t(p[2]-start.z)*RCOS(heading))/ONE);
    }
} junctionRun;

bool approachJunction(const CAR_DATA& car) {
    const auto& p = car.hd.where.t;
    Road road;
    if (!roadAt(p[0], p[2], road)) return false;
    const auto& s = *GET_STRAIGHT(road.id);
    const bool forward = std::abs(DIFF_ANGLES(car.hd.direction, road.angle)) < 1024;
    const int heading = (road.angle + (forward ? 0 : 2048)) & 4095;
    if (std::abs(DIFF_ANGLES(car.hd.direction, heading)) > 180) return false;
    const int junction = s.ConnectIdx[forward ? 0 : 2];
    if (!IS_JUNCTION_SURFACE(junction)) return false;
    const int along = int((int64_t(p[0]-s.Midx)*RSIN(heading) + int64_t(p[2]-s.Midz)*RCOS(heading))/ONE);
    const int entry = s.length/2 - along;
    const int metre = CityUnitsPerMetre(GameLevel);
    if (entry < 4*metre || entry > 38*metre) return false;

    // The run goes straight through, so the opposite arm must carry the road on;
    // at a T-junction or a dead end the car would plough into the wall.
    if (recording.throughJunctions) {
        const auto& arms = GET_JUNCTION(junction)->ExitIdx;
        int arm = 0;
        while (arm < 4 && arms[arm] != road.id) ++arm;
        if (arm == 4) return false;
        const int onward = arms[(arm+2)%4];
        if (!IS_STRAIGHT_SURFACE(onward) || onward == road.id) return false;
        const auto& ahead = *GET_STRAIGHT(onward);
        const bool aheadForward = std::abs(DIFF_ANGLES(ahead.angle, heading)) < 1024;
        if (std::abs(RSIN(ahead.angle-heading)) > ONE/10 || ahead.length < 12*metre ||
            ahead.ConnectIdx[aheadForward ? 0 : 2] < 0 ||
            int64_t(ahead.Midx-s.Midx)*RSIN(heading) + int64_t(ahead.Midz-s.Midz)*RCOS(heading) <= 0)
            return false;
    }

    // Measure the crossing road so the override lasts through the far-side lanes.
    int halfWidth = road.halfWidth;
    for (int exit : GET_JUNCTION(junction)->ExitIdx) {
        if (!IS_STRAIGHT_SURFACE(exit)) continue;
        const auto* cross = GET_STRAIGHT(exit);
        if (std::abs(RSIN(cross->angle-heading)) > ONE/2)
            halfWidth = std::max(halfWidth, int(ROAD_LANES_COUNT(cross))*512);
    }
    const int drift = (next(2) ? 1 : -1) * (96 + int(next(145)));
    junctionRun = {{p[0], p[2]}, heading, (heading+drift)&4095, entry, entry+2*halfWidth+6*metre,
                   car.totalDamage, car.hd.speed, tick + 210};
    return true;
}

bool moving(Event kind) {
    if (kind == Event::chase && (playerHasPriority() || !recording.police || !CopsAllowed || (GameType != GAME_TAKEADRIVE && gDontPingInCops) ||
                                 !carSpace() || !CarHasSiren(3)))
        return false;
    const int start = next(MAX_CARS);
    for (int i = 0; i < MAX_CARS; i++) {
        auto& c = car_data[(start + i) % MAX_CARS];
        if (!eligible(c))
            continue;
        if (kind == Event::weaving) {
            if (recording.recklessJunctions && !approachJunction(c)) continue;
            driver = &c;
            return true;
        }
        // Candidates still follow the civilian speed limit until the chase starts.
        if (c.hd.speed < 42 || std::abs(c.wheel_angle) > 100)
            continue;
        Road r;
        const auto& pos = c.hd.where.t;
        if (!roadAt(pos[0], pos[2], r))
            continue;
        const int sn = RSIN(c.hd.direction), cs = RCOS(c.hd.direction);
        const int gap = CityLength(GameLevel, 2700);
        VECTOR tail{pos[0] - FIXED(gap * sn), pos[1], pos[2] - FIXED(gap * cs)};
        int t, h;
        if (!ground(tail.vx, tail.vz, tail.vy, t, h) || t != r.id + 32 || !inRange(tail.vx, tail.vz, h) ||
            tooCloseAhead(tail.vx, tail.vz))
            continue;
        tail.vy = h;
        const int id = parkCar(tail, c.hd.direction, residentCarModels[3]);
        if (id < 0)
            continue;
        driver = &c;
        patrol = &car_data[id];
        // The parked-car allocator reserves a real, stealable car. Release its
        // wheel locks and the original sleeping-roadblock flag before pursuit.
        patrol->controlFlags = 0;
        resumeTraffic(*patrol, r);
        for (int axis : {0, 2})
            patrol->st.n.linearVelocity[axis] = c.st.n.linearVelocity[axis];
        patrol->hd.wheel_speed = c.hd.wheel_speed;
        slowChaseTicks = 0;
        oldest = 0;
        points = 1;
        trail[0] = {pos[0], pos[2]};
        return true;
    }
    return false;
}
bool startEvent(Event kind) {
    if (kind == Event::spill && recording.rareSpills && next(4) != 0)
        return false;
    if (kind == Event::weaving || kind == Event::chase)
        return moving(kind);
    if (kind == Event::taxi) {
        VECTOR entrance{};
        Road r{};
        if (QuestCasinoCabStand(entrance) && roadAt(entrance.vx, entrance.vz, r)) {
            const int side =
                FIXED((entrance.vx - r.x) * RCOS(r.angle) - (entrance.vz - r.z) * RSIN(r.angle)) >= 0 ? 1 : -1;
            if (startIncident(kind, r, side))
                return true;
        }
    }
    const int heading = travelHeading();
    const int phase = next(1024);
    // A passage candidate checks the two walls, both exits and the walkable strip.
    const int samples = kind == Event::alleyShootout ? 12 : 40;
    for (int i = 0; i < samples; i++) {
        const bool around = GameType == GAME_SECRET || i % 4 == 0;
        const int angle = heading + (around ? phase + i * 1565 : int(next(1751)) - 875);
        const int length = (22 + next(32)) * metre;
        Road r{};
        const int x = MainPlayer.pos[0] + FIXED(length * RSIN(angle));
        const int z = MainPlayer.pos[2] + FIXED(length * RCOS(angle));
        if (kind == Event::alleyShootout && startAlleyShootout(x,z,heading))
            return true;
        if (!roadAt(x, z, r)) {
            if (GameType == GAME_SECRET && trackside(kind, x, z, angle))
                return true;
            continue;
        }
        const int sign = next(2) ? 1 : -1;
        if (roadside(kind, r, sign) || roadside(kind, r, -sign))
            return true;
    }
    return false;
}

void endEvent() {
    if ((active >= Event::spill && active < Event::count) || trafficStopActive()) {
        finishIncident();
    } else if (active == Event::weaving && recording.recklessJunctions && ambientCar(driver)) {
        rejoinTraffic(*driver);
    } else if (recording.newEncounters && active == Event::chase) {
        if (QuestIsStreetPatrol(patrol))
            rejoinTraffic(*patrol);
        if (ambientCar(driver))
            rejoinTraffic(*driver);
    } else if (QuestIsStreetPatrol(patrol)) {
        // Rejoin the original route planner if the chase ended on a straight.
        // A patrol already in an intersection can be left as a stopped civilian.
        Road r;
        if (roadAt(patrol->hd.where.t[0], patrol->hd.where.t[2], r))
            resumeTraffic(*patrol, r);
        else {
            patrol->ai.c.ctrlState = CIV_AI_CTRL_EMPTY;
            patrol->ai.c.thrustState = CIV_AI_THRUST_STOP;
        }
        patrol->ai.c.brakeLight = 0;
    }
    QuestFinishShopPorter(porter, workerSeed);
    if (recording.newEncounters && GameType != GAME_SECRET && (active == Event::parking || active == Event::delivery) &&
        ambientCar(parked) && parked->hd.speed <= 18)
        rejoinTraffic(*parked);
    driver = patrol = parked = nullptr;
    porter = nullptr;
    active = Event::count;
    nextAttempt = tick + recording.population.wait(230 + next(350));
}
} // namespace street_events

using namespace street_events;

const StreetPopulation& RideStreetPopulation() { return recording.population; }
bool StreetPopulationFollowsPlayer() { return enabled; }

unsigned QuestResetStreetEvents(unsigned freshSeed, bool playableCity) {
    if (!NoPlayerControl && !gLoadedReplay) {
        recording.seed = playableCity ? freshSeed | 1u : 0;
        recording.police = QuestRidePoliceEnabled();
        recording.extended = recording.newEncounters = recording.yieldChaseToPlayer = recording.rareSpills = true;
        recording.recklessJunctions = recording.throughJunctions = true;
        const auto& settings = GetEnhancementSettings();
        recording.population = {EnhancementEnabled(Enhancement::streetScenery) ? settings.streetDensity : 0,
                                EnhancementEnabled(Enhancement::events) ? settings.eventFrequency : 0};
    }
    enabled = playableCity && !AttractMode && recording.seed != 0;
    QuestResetGunfire();
    resetIncidents();
    active = last = Event::count;
    tick = 0;
    driver = patrol = parked = nullptr;
    porter = nullptr;
    randomState = recording.seed;
    nextAttempt = recording.population.wait(95 + next(135));
    return enabled ? recording.seed : freshSeed;
}
bool QuestStreetGunfireEnabled() { return enabled && recording.newEncounters && (GameType != GAME_TAKEADRIVE || recording.police); }
bool QuestStreetEventsEnabled() { return enabled && recording.population.frequency > 0; }
bool QuestRecordedPolice(bool setting) {
    return GameType == GAME_TAKEADRIVE && (NoPlayerControl || gLoadedReplay) && recording.seed ? recording.police : setting;
}
void QuestSaveStreetEvents(REPLAY_SAVE_HEADER& h) {
    if (enabled)
        recording.save(h.reserved2);
}
void QuestLoadStreetEvents(const REPLAY_SAVE_HEADER& h) {
    recording = StreetRecording::load(h.reserved2);
}
void QuestForgetEventCar(CAR_DATA* c) {
    forgetIncidentCar(c);
    if (c == driver)
        driver = nullptr;
    if (c == patrol)
        patrol = nullptr;
    if (c == parked)
        parked = nullptr;
}
void street_events::swapCarRef(CAR_DATA*& car, int first, int second) {
    if (car == &car_data[first])
        car = &car_data[second];
    else if (car == &car_data[second])
        car = &car_data[first];
}
void QuestSwapEventCars(int first, int second) {
    swapCarRef(driver, first, second);
    swapCarRef(patrol, first, second);
    swapCarRef(parked, first, second);
    swapIncidentCars(first, second);
}
bool QuestIsStreetPatrol(const CAR_DATA* c) {
    return c == patrol && active == Event::chase && ambientCar(c);
}
bool QuestStreetEventCar(const CAR_DATA* c) {
    return c && (c == driver || c == patrol || c == parked || incidentCar(c));
}
bool QuestStreetEventHazards(const CAR_DATA* c) {
    return incidentHazards(c) ||
           (c == parked && (active == Event::parking || active == Event::delivery) && ambientCar(c));
}
bool QuestDriveEventCar(CAR_DATA* c) {
    if (driveIncidentCar(c))
        return true;
    if (active == Event::weaving && recording.recklessJunctions && c == driver && ambientCar(c)) {
        const int heading = junctionRun.travel(*c) < junctionRun.entry ? junctionRun.heading : junctionRun.crossingHeading;
        const int steer = std::clamp(DIFF_ANGLES(c->hd.direction, heading), -255, 255);
        c->wheel_angle += std::clamp(steer-c->wheel_angle, -45, 45);
        const int desired = CityLength(GameLevel, 205);
        c->thrust = std::clamp((desired-c->hd.speed)*160, 0, CityLength(GameLevel, 7700));
        c->ai.c.brakeLight = 0;
        return true;
    }
    if (!QuestIsStreetPatrol(c))
        return false;
    if (!ambientCar(driver)) {
        c->thrust = 0;
        return true;
    }
    const auto &pos = c->hd.where.t, &lead = driver->hd.where.t;
    int look = CityLength(GameLevel, 700) + std::min(int(c->hd.speed) * 9, CityLength(GameLevel, 1750));
    while (points > 1 && distance(pos[0], pos[2], trail[oldest].x, trail[oldest].z) < look) {
        oldest = (oldest + 1) % trail.size();
        --points;
    }
    const auto target = trail[oldest];
    const int turn = DIFF_ANGLES(c->hd.direction, ratan2(target.x - pos[0], target.z - pos[2]));
    const int separation = distance(pos[0], pos[2], lead[0], lead[2]);
    int desired = std::clamp(driver->hd.speed + (separation - CityLength(GameLevel, 1700)) / 32, 0, CityLength(GameLevel, 245));
    if (std::abs(turn) > 400)
        desired = std::min(desired, CityLength(GameLevel, 80));
    int steer = std::clamp(turn, -310, 310);
    if (IsDriver1City(GameLevel))
        desired = Driver1ChaseSpeed(*c, steer, desired);
    c->wheel_angle += std::clamp(steer - c->wheel_angle, -55, 55);
    c->thrust = std::clamp((desired - c->hd.speed) * 170, CityLength(GameLevel, -4800), CityLength(GameLevel, 5900));
    c->ai.c.brakeLight = c->thrust < 0;
    return true;
}
void QuestEventDriving(CAR_DATA* c, int& steer, int& thrust, bool obstacleAhead) {
    if (c != driver || !ambientCar(c) || c->ai.c.thrustState != CIV_AI_THRUST_ACCELERATE ||
        c->ai.c.ctrlState != CIV_AI_CTRL_DRIVE)
        return;
    if (active == Event::weaving) {
        // Reproduce the steering recorded by QEV1–QEV6.
        const int phase = int((tick * 45u + recording.seed) & 8191u);
        const int sway = FIXED(93 * RSIN(phase) + 33 * RSIN(phase * 2 + 920));
        steer = std::clamp(steer + sway, -360, 360);
        if (thrust > 0)
            thrust = thrust * (100 + FIXED(48 * RSIN(phase / 2))) / 100;
    } else if (active == Event::chase && !obstacleAhead) {
        int target = CityLength(GameLevel, std::clamp(210 - std::abs(steer) / 2, 76, 210));
        if (IsDriver1City(GameLevel)) {
            const int turn = c->ai.c.turnNode;
            if (unsigned(turn) < std::size(c->ai.c.targetRoute)) {
                const auto& corner = c->ai.c.targetRoute[turn];
                const auto& pos = c->hd.where.t;
                const int gap = distance(pos[0], pos[2], corner.x, corner.z);
                target = std::min(target, CityLength(GameLevel, 78) + gap / 65);
            }
            target = Driver1ChaseSpeed(*c, steer, target);
        }
        thrust = std::clamp((target - c->hd.speed) * 180, CityLength(GameLevel, -5400), CityLength(GameLevel, 8500));
        c->ai.c.brakeLight = thrust < 0;
    }
}
void QuestStepStreetEvents() {
    // A recorded chase drives the target while the player still controls Tanner.
    if (!QuestStreetEventsEnabled() || pauseflag || game_over || gInGameCutsceneActive ||
        (GameType == GAME_TAKEADRIVE ? gInGameChaseActive : gInGameCutsceneDelay))
        return;
    ++tick;
    collectAbandonedProps();
    if (active == Event::chase && playerHasPriority()) {
        endEvent();
        return;
    }
    if (active != Event::count) {
        if (active == Event::crossing && tick == companionTick) {
            auto from = crossingRoad.at(0, 145);
            crossingRoad.x = from.vx;
            crossingRoad.z = from.vz;
            startCrossing(crossingRoad, crossingSide);
        }
        if (active == Event::chase && recording.newEncounters && ambientCar(driver) &&
            QuestIsStreetPatrol(patrol)) {
            if (trafficStopActive()) {
                if (stepIncident() || tick >= finishTick)
                    endEvent();
                return;
            }
            const auto& s = driver->hd.where.t;
            const auto& p = patrol->hd.where.t;
            const int unit = CityUnitsPerMetre(GameLevel);
            const int gap = distance(s[0], s[2], p[0], p[2]);
            slowChaseTicks =
                driver->hd.speed < CityLength(GameLevel, 26) && gap < 12 * unit ? slowChaseTicks + 1 : 0;
            if ((slowChaseTicks >= 35 || tick >= finishTick || driver->totalDamage > 2600) && gap < 14 * unit &&
                distance(s[0], s[2], MainPlayer.pos[0], MainPlayer.pos[2]) < 75 * unit) {
                beginTrafficStop(*driver, *patrol);
                finishTick = tick + 420;
                return;
            }
        }
        bool ended = tick >= finishTick;
        if (active >= Event::spill)
            ended |= stepIncident();
        if (active == Event::chase || active == Event::weaving)
            ended |= !ambientCar(driver) || driver->totalDamage > 2600;
        if (active == Event::weaving && recording.recklessJunctions && !ended) {
            junctionRun.peakSpeed = std::max(junctionRun.peakSpeed, int(driver->hd.speed));
            ended = tick >= junctionRun.deadline || junctionRun.travel(*driver) >= junctionRun.finish ||
                    driver->totalDamage > junctionRun.initialDamage ||
                    junctionRun.peakSpeed-driver->hd.speed > CityLength(GameLevel, 85);
        }
        if (active == Event::chase) {
            ended |= !QuestIsStreetPatrol(patrol);
            if (!ended) {
                const auto& l = driver->hd.where.t;
                const auto& p = patrol->hd.where.t;
                const auto& lastPoint = trail[(oldest + points - 1) % trail.size()];
                if (distance(p[0], p[2], l[0], l[2]) > 43 * CityUnitsPerMetre(GameLevel))
                    ended = true;
                else if (distance(l[0], l[2], lastPoint.x, lastPoint.z) > CityLength(GameLevel, 260)) {
                    if (points == int(trail.size())) {
                        oldest = (oldest + 1) % trail.size();
                        --points;
                    }
                    trail[(oldest + points++) % trail.size()] = {l[0], l[2]};
                }
            }
        }
        if (active == Event::parking || active == Event::delivery)
            ended |= !ambientCar(parked) || parked->hd.speed > 18;
        if (ended)
            endEvent();
        return;
    }
    if (tick < nextAttempt)
        return;
    // Sample without replacement. A street without a shop can still host traffic events.
    std::array<Event, kinds> order{};
    const bool nightCity = gTimeOfDay == TIME_NIGHT && GameType != GAME_SECRET;
    const int available = recording.newEncounters && nightCity ? kinds
                          : recording.extended                 ? int(Event::alleyShootout)
                                                               : int(Event::spill);
    for (int i = 0; i < available; ++i)
        order[i] = Event(i);
    for (int n = available; n > 1; --n)
        std::swap(order[n - 1], order[next(n)]);
    for (int i = 0; i < available; ++i) {
        const Event kind = order[i];
        if (kind == last || !startEvent(kind))
            continue;
        active = last = kind;
        finishTick = tick +
                     (kind >= Event::spill                                ? 2100
                      : kind == Event::crossing                           ? 210
                      : kind == Event::parking || kind == Event::delivery ? 680
                                                                          : 470) +
                     next(230);
        return;
    }
    nextAttempt = tick + recording.population.wait(45 + next(40));
}

bool QuestIncidentReactionsEnabled() { return QuestStreetEventsEnabled() && recording.extended; }
