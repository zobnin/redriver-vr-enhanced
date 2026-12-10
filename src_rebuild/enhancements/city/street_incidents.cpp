#include <algorithm>
#include <array>
#include <cmath>
#include <vector>
#include "street_event_site.h"
#include "driver1/cities.h"
#include "driver1/runtime/chassis.h"
#include "street_events.h"
#include "street_gunfire.h"
#include "street_audio.h"
#include "scenery.h"
#include "street_jobs.h"
#include "streets.h"
#include "props.h"
#include "civilian_body.h"
#include "C/camera.h"
#include "C/cars.h"
#include "C/civ_ai.h"
#include "C/debris.h"
#include "C/dr2roads.h"
#include "C/draw.h"
#include "C/mission.h"
#include "C/gamesnd.h"
#include "C/main.h"
#include "C/motion_c.h"
#include "C/objcoll.h"
#include "C/pedest.h"
#include "C/players.h"
#include "C/sound.h"

namespace street_events {
namespace {
enum class Stage {
    approach,
    contact,
    pullOver,
    reverse,
    straighten,
    leaveSeat,
    meet,
    work,
    collect,
    lift,
    returnLoad,
    board,
    depart
};
struct Vehicle {
    CAR_DATA* car{};
    VECTOR goal{};
    int speed{};
};
struct Actor {
    PEDESTRIAN* ped{};
    VECTOR goal{};
    int pace{}, face{};
    int doorClip{-1};
    unsigned doorTick{};
};
struct Incident {
    Event kind{Event::count};
    Stage stage{};
    unsigned since{}, seed{};
    Road road{};
    int sign{}, travel{}, curb{}, lane{}, collected{};
    VECTOR escape[2]{};
    bool carrying{}, horn{}, touchedBumpers{};
    int collisionDamage{};
    VECTOR pavement{}, hole{};
    Vehicle vehicles[2]{};
    Actor actors[2]{};
    std::array<unsigned, 4> objects{};
} scene;
struct Witness {
    unsigned start{}, end{};
    int heading{}, speed{};
};
std::array<Witness, MAX_PEDESTRIANS> audience{};
VECTOR crash{};
unsigned lastCrash{};
std::array<bool, MAX_CARS> taxiSigns{}, disabledVehicles{};
struct AbandonedProp {
    unsigned handle, collectAt;
};
std::vector<AbandonedProp> abandoned;

VECTOR at(int side, int forward) { return scene.road.at(scene.sign * side, scene.travel * forward); }
VECTOR offset(const CAR_DATA& car, int side, int along) {
    const auto& p = car.hd.where.t;
    return Road{p[0], p[2], p[1], car.hd.direction}.at(side, along);
}
int curbSide() { return scene.travel * scene.sign; }
VECTOR door(int i, int side, int along = 0) {
    const auto& c = *scene.vehicles[i].car;
    return offset(c, side * (c.ap.carCos->colBox.vx + 45), along);
}
int heading() { return (scene.road.angle + (scene.travel < 0 ? 2048 : 0)) & 4095; }
unsigned age() { return tick - scene.since; }
void stage(Stage s) {
    scene.stage = s;
    scene.since = tick;
}
void aim(int i, VECTOR p, int speed) {
    auto& v = scene.vehicles[i];
    v.goal = p;
    v.speed = speed;
}
bool nearGoal(int i, int gap) {
    const auto& v = scene.vehicles[i];
    const auto& t = v.car->hd.where.t;
    return distance(t[0], t[2], v.goal.vx, v.goal.vz) < gap;
}
void planFromCurrentPosition(CAR_DATA& c, const Road& r) {
    const int x = c.hd.where.t[0], z = c.hd.where.t[2];
    resumeTraffic(c, r);
    c.hd.where.t[0] = x;
    c.hd.where.t[2] = z;
}
void stop(int i) {
    auto& v = scene.vehicles[i];
    v.speed = 0;
}
void horn(CAR_DATA& c) {
    const auto& p = c.hd.where.t;
    Start3DSoundVolPitch(-1, SOUND_BANK_CARS, GetCarBankSample(c.ap.model) * 3 + 2, p[0], p[1], p[2], -1800, 4096);
}
void cue(StreetSound sound, VECTOR p, float gain = .44f) {
    QuestStreetCue(sound, p.vx, -p.vy, p.vz, gain, 28.f, 1.f);
}
void advanceActor(PEDESTRIAN* p) {
    for (auto& actor : scene.actors)
        if (actor.ped == p) {
            const int dx = actor.goal.vx - p->position.vx, dz = actor.goal.vz - p->position.vz;
            const int d = distance(dx, dz, 0, 0);
            int dir = actor.face;
            p->speed = 0;
            if (actor.pace && d > 8 && actor.doorClip < 0) {
                dir = (ratan2(dx, dz) + 2048) & 4095;
                const int step = std::min(d, actor.pace);
                const int x = p->position.vx + dx * step / d, z = p->position.vz + dz * step / d;
                int t, h;
                if (ground(x, z, -p->position.vy - 130, t, h) && (footpath(t) || t >= 32) &&
                    std::abs(h + p->position.vy + 130) < 180) {
                    p->position = {x, -h - 130, z};
                    p->speed = step;
                    p->frame1 = (p->frame1 + 1) % 31;
                }
            }
            p->dir.vy = (p->dir.vy + std::clamp(DIFF_ANGLES(p->dir.vy, dir), -120, 120)) & 4095;
            return;
        }
    walkOn(p);
}
bool addActor(int i, VECTOR p, int face, bool exiting = false) {
    if (num_pedestrians >= MAX_PLACED_PEDS || ThisMotion <= PED_ACTION_CIVWALK)
        return false;
    int t, h;
    if (!ground(p.vx, p.vz, p.vy, t, h) || (!footpath(t) && t < 32))
        return false;
    VECTOR test{p.vx, h + 90, p.vz};
    if (!CellEmpty(&test, 65, true))
        return false;
    auto* ped = CreatePedestrian();
    if (!ped)
        return false;
    auto& a = scene.actors[i];
    ped->pedType = CIVILIAN;
    ped->padId = -1;
    ped->type = PED_ACTION_CIVWALK;
    ped->pallet = next(5) + 16 * next(5);
    SetupCivPedWalk(ped);
    ped->speed = 0;
    ped->dir.vy = face;
    ped->position = {p.vx, -h - 130, p.vz};
    ped->fpRestState = advanceActor;
    a = {ped, p, 0, face, exiting ? PED_ACTION_GETOUTCAR : -1, tick};
    return true;
}
void go(int i, VECTOR goal, int pace = 14) {
    auto& a = scene.actors[i];
    a.goal = goal;
    a.pace = pace;
}
bool arrived(int i, int gap = 75) {
    const auto& a = scene.actors[i];
    return a.ped && distance(a.ped->position.vx, a.ped->position.vz, a.goal.vx, a.goal.vz) < gap;
}
void look(int i, VECTOR pos) {
    auto& a = scene.actors[i];
    a.pace = 0;
    a.face = (ratan2(pos.vx - a.ped->position.vx, pos.vz - a.ped->position.vz) + 2048) & 4095;
}
void board(int i) {
    auto& a = scene.actors[i];
    a.pace = 0;
    const auto& pos = scene.vehicles[scene.kind == Event::accident ? i : 0].car->hd.where.t;
    look(i, {pos[0], pos[1], pos[2]});
    a.doorClip = PED_ACTION_GETINCAR;
    a.doorTick = tick;
}
bool roadPoint(const Road& r, VECTOR& p) {
    int t, h;
    if (!ground(p.vx, p.vz, r.y, t, h) || t != 32 + r.id || std::abs(h - r.y) > 300)
        return false;
    p.vy = h;
    return true;
}
bool realTaxi(int model) {
    return IsDriver1City(GameLevel) && model >= 0 && model == Driver1::taxiBody(GameLevel);
}
// Use the city's own cab when it is resident. Otherwise take a saloon and add a roof sign:
// a pickup has a short, forward cabin and a van has a full-length roof.
// Prefer a centred passenger cabin from the car models resident in this city.
int passengerCarModel() {
    for (int i = 0; i < MAX_CAR_RESIDENT_MODELS; ++i)
        if (realTaxi(residentCarModels[i]) && gCarCleanModelPtr[i])
            return residentCarModels[i];
    int best = -1, bestError = 1000;
    for (int i = 0; i < SPECIAL_CAR_SLOT; ++i) {
        auto* mesh = gCarCleanModelPtr[i];
        const int model = residentCarModels[i];
        if (!mesh || !mesh->num_vertices || model < 1 || model > 4 || CarHasSiren(i))
            continue;
        const auto* v = GET_MODEL_DATA(SVECTOR, mesh, vertices);
        int top = v[0].vy, bottom = top, front = v[0].vz, rear = front;
        for (int j = 1; j < mesh->num_vertices; ++j) {
            top = std::min(top, int(v[j].vy));
            bottom = std::max(bottom, int(v[j].vy));
            front = std::min(front, int(v[j].vz));
            rear = std::max(rear, int(v[j].vz));
        }
        int first = rear, last = front;
        for (int j = 0; j < mesh->num_vertices; ++j)
            if (v[j].vy <= top + (bottom - top) / 6) {
                first = std::min(first, int(v[j].vz));
                last = std::max(last, int(v[j].vz));
            }
        const int length = std::max(1, rear - front);
        const int error =
            std::abs(100 * (last - first) / length - 48) + 100 * std::abs(last + first - front - rear) / length;
        if (error < bestError) {
            best = model;
            bestError = error;
        }
    }
    return best;
}
int spillVehicle() {
    if (!IsDriver1City(GameLevel)) return bodyModel(true);
    for (int slot = 0; slot < MAX_CAR_RESIDENT_MODELS; ++slot)
        if (Driver1::hasCargoBed(slot) && residentCarModels[slot] >= 0 && !CarHasSiren(slot))
            return residentCarModels[slot];
    return -1;
}
bool addCar(int i, VECTOR p, int model) {
    if (!roadPoint(scene.road, p) || !inRange(p.vx, p.vz, p.vy) || tooCloseAhead(p.vx, p.vz))
        return false;
    const int slot = parkCar(p, heading(), model);
    if (slot < 0)
        return false;
    auto& c = car_data[slot];
    c.controlFlags &= ~(CONTROL_FLAG_WAS_PARKED | CONTROL_FLAG_COP_SLEEPING);
    planFromCurrentPosition(c, scene.road);
    scene.vehicles[i] = {&c, p, 0};
    return true;
}
void rollback() {
    for (auto& a : scene.actors)
        if (a.ped)
            DestroyPedestrian(a.ped);
    for (auto& v : scene.vehicles)
        if (ambientCar(v.car))
            PingOutCar(v.car);
    for (auto id : scene.objects)
        QuestRemoveEventProp(id);
    scene = {};
}

int rearDistance(const CAR_DATA& car) { return car.ap.carCos->colBox.vz + 85; }
void collectNext() {
    ++scene.collected;
    stage(Stage::collect);
}
void startDeparture() {
    aim(0, at(scene.lane, 3200), 35);
    stage(Stage::depart);
}
} // namespace

// Four points on one walkable passage: two firing positions and a way out
// at either end. Some levels also mark ordinary pavement SURF_ALLEY, so
// verify the walls and reject passages that cross a traffic lane.
bool startAlleyShootout(int x, int z, int axis) {
    if (gTimeOfDay != TIME_NIGHT || GameType == GAME_SECRET || num_pedestrians + 2 > MAX_PLACED_PEDS ||
        !inRange(x, z, MainPlayer.pos[1]))
        return false;
    const int unit = CityUnitsPerMetre(GameLevel);
    int type, height;
    if (!ground(x, z, MainPlayer.pos[1], type, height) || !footpath(type))
        return false;
    for (int angle : {axis, axis + 1024, axis + 512, axis + 1536}) {
        Road line{x, z, height, angle};
        VECTOR marks[4];
        bool marked = type == SURF_ALLEY, valid = true;
        for (int i = 0; i < 4; ++i) {
            auto& p = marks[i];
            p = line.at(0, (2 * i - 3) * 2 * unit);
            int surface, h;
            if (!ground(p.vx, p.vz, height, surface, h) || !footpath(surface) || std::abs(h - height) > unit / 2 ||
                !clear(p.vx, p.vz, h, unit)) {
                valid = false;
                break;
            }
            p.vy = h + unit / 2;
            if (!CellEmpty(&p, 65, true)) {
                valid = false;
                break;
            }
            p.vy = h;
            marked |= surface == SURF_ALLEY;
        }
        if (!valid)
            continue;
        auto chest = [unit](VECTOR p) { return VECTOR_NOPAD{p.vx, -p.vy - unit / 2, p.vz}; };
        if (QuestTraceBuildingWalls(chest(marks[0]), chest(marks[3])).fraction < 1.f)
            continue;
        const auto mid = chest(line.at(0, 0));
        const int reach = (marked ? 12 : 8) * unit;
        const auto flank = [&](int side) {
            const auto end = line.at(side * reach, 0);
            const float hit = QuestTraceBuildingWalls(mid, chest(end)).fraction;
            if (hit >= 1.f)
                return 0;
            const int width = int(hit * reach);
            for (int across = unit; across < width; across += unit) {
                const auto p = line.at(side * across, 0);
                int surface, h;
                if (!ground(p.vx, p.vz, height, surface, h) || surface >= 32)
                    return 0;
            }
            return width;
        };
        const int left = flank(-1);
        if (!left)
            continue;
        const int right = flank(1);
        if (!right || left + right > (marked ? 18 : 12) * unit)
            continue;
        scene = {};
        scene.kind = Event::alleyShootout;
        scene.road = line;
        scene.escape[0] = marks[0];
        scene.escape[1] = marks[3];
        scene.seed = next(256);
        if (!addActor(0, marks[1], (angle + 2048) & 4095) || !addActor(1, marks[2], angle & 4095)) {
            rollback();
            return false;
        }
        stage(Stage::work);
        return true;
    }
    return false;
}

void beginTrafficStop(CAR_DATA& suspect, CAR_DATA& police) {
    scene = {};
    scene.kind = Event::chase;
    scene.vehicles[0].car = &police;
    scene.vehicles[1].car = &suspect;
    scene.sign = -1;
    scene.travel = 1;
    stage(Stage::pullOver);
}

bool trafficStopActive() {
    return scene.kind == Event::chase;
}

bool startIncident(Event kind, const Road& r, int sign) {
    if (kind == Event::alleyShootout) {
        const int unit = CityUnitsPerMetre(GameLevel);
        for (int inset : {3, 6, 10}) {
            auto p = r.at(sign * (r.halfWidth + inset * unit), 0);
            if (startAlleyShootout(p.vx, p.vz, r.angle + 1024))
                return true;
        }
        return false;
    }
    if (!carSpace() ||
        num_pedestrians + (kind == Event::breakdown || kind == Event::accident ? 2 : 1) > MAX_PLACED_PEDS)
        return false;
    const auto& straight = *GET_STRAIGHT(r.id);
    int laneIdx = sign > 0 ? 0 : r.lanes - 1;
    if (ROAD_IS_PARKING_ALLOWED_AT(&straight, laneIdx))
        laneIdx += sign;
    if (!ROAD_IS_AI_LANE(&straight, laneIdx))
        return false;
    const int travel = ROAD_LANE_DIR(&straight, laneIdx) ? -1 : 1;
    VECTOR pavement;
    if (!sidewalk(r, sign, pavement))
        return false;
    const int lane = sign * (r.halfWidth - (laneIdx * 512 + 256)), curb = r.halfWidth - 205;
    if (lane < 0 || curb < 140)
        return false;
    if (kind == Event::accident) {
        const int along = FIXED((r.x - straight.Midx) * RSIN(r.angle) + (r.z - straight.Midz) * RCOS(r.angle));
        if (straight.length / 2 - std::abs(along) > 4800)
            return false;
        bool junction = false;
        for (int id : straight.ConnectIdx)
            if (id >= 0 && IS_JUNCTION_SURFACE(id))
                junction = true;
        if (!junction)
            return false;
    }
    scene = {};
    scene.kind = kind;
    scene.road = r;
    scene.sign = sign;
    scene.travel = travel;
    scene.pavement = pavement;
    scene.curb = curb;
    scene.lane = std::min(lane, curb - 220);
    const int model =
        kind == Event::taxi ? passengerCarModel() : kind == Event::spill ? spillVehicle() : bodyModel(kind == Event::roadworks);
    const bool stationary = kind == Event::roadworks || kind == Event::breakdown;
    VECTOR start = at(kind == Event::roadworks ? curb : scene.lane, stationary ? 0 : -1450), end = at(curb, 950);
    if (model < 0 || !roadPoint(r, end) || !clear(end.vx, end.vz, end.vy, 650) || !addCar(0, start, model)) {
        scene = {};
        return false;
    }
    bool success = true;
    scene.seed = next(1u << 24);
    stage(Stage::approach);
    switch (kind) {
    case Event::accident: {
        // The rear vehicle closes the gap under wheel power before both drivers pull aside.
        auto tail = at(scene.lane, -3100);
        const int second = bodyModel(false);
        success = second >= 0 && carSpace() && addCar(1, tail, second);
        if (success) {
            aim(0, at(scene.lane, -1080), 15);
            aim(1, at(scene.lane, -1090), 36);
        }
        break;
    }
    case Event::taxi:
        success = addActor(0, pavement, (heading() + 2048) & 4095);
        if (success && !realTaxi(model))
            taxiSigns[scene.vehicles[0].car->id] = true;
        aim(0, at(curb, 0), 37);
        break;
    case Event::parallelPark:
        aim(0, at(scene.lane, 930), 34);
        break;
    case Event::spill:
        aim(0, at(curb, 620), 39);
        break;
    case Event::breakdown:
        success = addActor(0, door(0, curbSide()), heading(), true) && addActor(1, pavement, heading());
        stage(Stage::leaveSeat);
        break;
    case Event::roadworks: {
        scene.hole = at(std::max(90, curb - 180), -850);
        success = roadPoint(r, scene.hole) && addActor(0, at(curb, -920), heading());
        constexpr int across[] = {-340, -315, 180, 170}, along[] = {-350, 280, -270, 260};
        for (int i = 0; success && i < 4; ++i) {
            VECTOR cone = at(curb - 185 + across[i], -850 + along[i]);
            success = roadPoint(r, cone);
            if (success) {
                scene.objects[i] = QuestPlaceRoadCone(cone, heading());
                success = scene.objects[i] != 0;
            }
        }
        if (success)
            look(0, scene.hole);
        stage(Stage::work);
        break;
    }
    default:
        success = false;
    }
    if (!success)
        rollback();
    return success;
}

bool driveIncidentCar(CAR_DATA* c) {
    if (!ambientCar(c))
        return false;
    for (auto& v : scene.vehicles)
        if (v.car == c) {
            const auto& p = c->hd.where.t;
            const int dx = v.goal.vx - p[0], dz = v.goal.vz - p[2], d = distance(dx, dz, 0, 0);
            const int signedSpeed = c->hd.wheel_speed < 0 ? -c->hd.speed : c->hd.speed;
            const bool backing = v.speed < 0;
            int target = std::min(std::abs(v.speed), std::max(0, (d - 40) / 9));
            // Keep the original collision bodies authoritative. Yield while a
            // passing car occupies the manoeuvre, including behind a reversing car.
            const int sn = RSIN(c->hd.direction), cs = RCOS(c->hd.direction);
            for (int i = 0; target && i < MAX_CARS; ++i) {
                const auto& other = car_data[i];
                if (&other == c || other.controlType == CONTROL_TYPE_NONE || !other.ap.carCos)
                    continue;
                if (scene.kind == Event::accident && scene.stage == Stage::approach &&
                    &other == scene.vehicles[0].car && c == scene.vehicles[1].car)
                    continue;
                const auto& q = other.hd.where.t;
                if (std::abs(q[0] - p[0]) > 1700 || std::abs(q[2] - p[2]) > 1700 || std::abs(q[1] - p[1]) > 230)
                    continue;
                const int fore = (backing ? -1 : 1) * FIXED((q[0] - p[0]) * sn + (q[2] - p[2]) * cs);
                const int across = FIXED((q[0] - p[0]) * cs - (q[2] - p[2]) * sn);
                if (fore <= 0 || std::abs(across) >= c->ap.carCos->colBox.vx + other.ap.carCos->colBox.vx)
                    continue;
                const int clearance = fore - c->ap.carCos->colBox.vz - other.ap.carCos->colBox.vz - 45;
                target = std::min(target, std::max(0, clearance / 8));
            }
            const int bearing = (ratan2(dx, dz) + (backing ? 2048 : 0)) & 4095;
            const int turn = DIFF_ANGLES(c->hd.direction, bearing);
            if (std::abs(turn) > 1450 || d < 105)
                target = 0;
            const int steer = target ? std::clamp(turn * (backing ? -1 : 1), -390, 390) : 0;
            c->wheel_angle += std::clamp(steer - c->wheel_angle, -60, 60);
            c->thrust = std::clamp(((backing ? -target : target) - signedSpeed) * 255, -5300, 5700);
            c->ai.c.brakeLight = std::abs(signedSpeed) > target + 1 || !v.speed;
            return true;
        }
    return false;
}
bool incidentHazards(const CAR_DATA* c) {
    if (ambientCar(c) && c->id >= 0 && c->id < MAX_CARS && disabledVehicles[c->id] &&
        c->ai.c.thrustState == CIV_AI_THRUST_STOP)
        return true;
    return ambientCar(c) && (scene.vehicles[0].car == c || scene.vehicles[1].car == c) &&
           (scene.kind == Event::breakdown || scene.kind == Event::roadworks ||
            ((scene.kind == Event::accident || scene.kind == Event::spill) && scene.stage >= Stage::leaveSeat));
}
bool incidentCar(const CAR_DATA* c) {
    for (const auto& v : scene.vehicles)
        if (c && v.car == c)
            return true;
    return false;
}
void forgetIncidentCar(CAR_DATA* c) {
    if (c >= car_data && c < car_data + MAX_CARS)
        taxiSigns[c - car_data] = disabledVehicles[c - car_data] = false;
    for (auto& v : scene.vehicles)
        if (v.car == c)
            v.car = nullptr;
}
void swapIncidentCars(int first, int second) {
    for (auto& vehicle : scene.vehicles)
        swapCarRef(vehicle.car, first, second);
    std::swap(taxiSigns[first], taxiSigns[second]);
    std::swap(disabledVehicles[first], disabledVehicles[second]);
}
void finishIncident() {
    for (auto& a : scene.actors)
        if (a.ped && a.ped->fpRestState == advanceActor)
            walkOn(a.ped);
    for (auto& v : scene.vehicles)
        if (ambientCar(v.car)) {
            auto& c = *v.car;
            Road current;
            const bool parked = (scene.kind == Event::parallelPark && scene.stage == Stage::straighten) ||
                                (scene.kind == Event::breakdown && scene.stage == Stage::board);
            if (!parked && (scene.kind==Event::chase || modernStreetEvents())) {
                rejoinTraffic(c);
            } else if (!parked && roadAt(c.hd.where.t[0], c.hd.where.t[2], current)) {
                planFromCurrentPosition(c, current);
            } else {
                const bool broken = parked && scene.kind == Event::breakdown;
                c.ai.c.ctrlState = broken ? CIV_AI_CTRL_EMPTY : CIV_AI_CTRL_PARKED;
                c.ai.c.thrustState = CIV_AI_THRUST_STOP;
                if (broken)
                    disabledVehicles[c.id] = true;
                c.controlFlags |= CONTROL_FLAG_WAS_PARKED;
            }
            c.ai.c.brakeLight = 0;
        }
    for (auto id : scene.objects) {
        VECTOR p;
        if (QuestFindEventProp(id, p))
            abandoned.push_back({id, tick + 900 + id % 600});
    }
    scene = {};
}
void resetIncidents() {
    scene = {};
    audience = {};
    taxiSigns = {};
    disabledVehicles = {};
    abandoned.clear();
    lastCrash = 0;
}

void collectAbandonedProps() {
    if (abandoned.empty() || tick % 30)
        return;
    abandoned.erase(std::remove_if(abandoned.begin(), abandoned.end(),
                                   [](const auto& item) {
                                       if (tick < item.collectAt)
                                           return false;
                                       VECTOR p;
                                       if (!QuestFindEventProp(item.handle, p))
                                           return true;
                                       if (distance(p.vx, p.vz, MainPlayer.pos[0], MainPlayer.pos[2]) < 64 * 256)
                                           return false;
                                       QuestRemoveEventProp(item.handle);
                                       return true;
                                   }),
                    abandoned.end());
}

namespace {
VECTOR doorFor(int i) { return door(i, curbSide(), scene.kind == Event::taxi ? -90 : 55); }
VECTOR behind(int side) {
    auto& car = *scene.vehicles[0].car;
    return offset(car, side, -rearDistance(car));
}
bool stepShootout() {
    auto& a = scene.actors[0];
    auto& b = scene.actors[1];
    if (!a.ped || !b.ped || a.ped->fpRestState != advanceActor || b.ped->fpRestState != advanceActor ||
        a.ped->fpAgitatedState || b.ped->fpAgitatedState || gTimeOfDay != TIME_NIGHT ||
        distance(scene.road.x, scene.road.z, MainPlayer.pos[0], MainPlayer.pos[2]) >
            76 * CityUnitsPerMetre(GameLevel))
        return true;
    if (scene.stage == Stage::depart)
        return (arrived(0) && arrived(1)) || age() > 70;
    if (age() >= 127 + (scene.seed % 35)) {
        for (auto& actor : scene.actors) {
            if (ThisMotion > PED_ACTION_CIVRUN) {
                actor.ped->type = PED_ACTION_CIVRUN;
                SetupPedMotionData(actor.ped);
            }
        }
        go(0, scene.escape[0], 30);
        go(1, scene.escape[1], 30);
        stage(Stage::depart);
    } else if (age() % 19 == 8) {
        const int i = (age() / 19 + scene.seed) % 2;
        auto target = scene.actors[1 - i].ped->position;
        target.vy -= CityLength(GameLevel, 55);
        QuestFireStreetShot(*scene.actors[i].ped, target, false);
    }
    return false;
}

bool stepTrafficStop() {
    auto& officer = scene.actors[0];
    const auto& police = *scene.vehicles[0].car;
    const auto& suspect = *scene.vehicles[1].car;
    if (scene.stage == Stage::pullOver) {
        if (age() > 90)
            return true;
        if (police.hd.speed > 9 || suspect.hd.speed > 9)
            return false;
        if (!addActor(0, door(0, curbSide()), police.hd.direction, true)) {
            scene.sign = -scene.sign;
            if (!addActor(0, door(0, curbSide()), police.hd.direction, true))
                return true;
        }
        officer.ped->pallet = 85;
        cue(StreetSound::latch, door(0, curbSide()));
        stage(Stage::leaveSeat);
    } else if (!officer.ped || officer.ped->fpAgitatedState) {
        return true;
    } else if (scene.stage == Stage::leaveSeat && age() >= 24) {
        officer.doorClip = -1;
        go(0, door(1, curbSide()), 25);
        stage(Stage::meet);
    } else if (scene.stage == Stage::meet) {
        if (age() > 120)
            return true;
        if (arrived(0, 100)) {
            look(0, offset(suspect, 0, 0));
            stage(Stage::work);
        }
    } else if (scene.stage == Stage::work && age() >= 56) {
        go(0, door(0, curbSide()), 25);
        stage(Stage::returnLoad);
    } else if (scene.stage == Stage::returnLoad) {
        if (age() > 120)
            return true;
        if (arrived(0, 90)) {
            board(0);
            stage(Stage::board);
        }
    } else if (scene.stage == Stage::board && age() >= 24) {
        cue(StreetSound::latch, door(0, curbSide()));
        DestroyPedestrian(officer.ped);
        return true;
    }
    return false;
}

bool stepTaxi() {
    auto* car = scene.vehicles[0].car;
    const auto& p = car->hd.where.t;
    auto& a = scene.actors[0];
    if (!a.ped)
        return true;
    if (scene.stage == Stage::approach) {
        look(0, {p[0], p[1], p[2]});
        if (nearGoal(0, 200) && car->hd.speed < 16) {
            stop(0);
            go(0, doorFor(0));
            stage(Stage::meet);
        }
    } else if (scene.stage == Stage::meet) {
        go(0, doorFor(0), 13);
        if (arrived(0)) {
            look(0, {p[0], p[1], p[2]});
            board(0);
            stage(Stage::board);
        }
    } else if (scene.stage == Stage::board && age() >= 25) {
        cue(StreetSound::latch, doorFor(0));
        DestroyPedestrian(a.ped);
        startDeparture();
    }

    return false;
}
bool stepParallelPark() {
    auto* car = scene.vehicles[0].car;
    const auto& p = car->hd.where.t;
    if (scene.stage == Stage::approach && nearGoal(0, 180)) {
        stop(0);
        stage(Stage::contact);
    } else if (scene.stage == Stage::contact && age() > 23) {
        aim(0, at(scene.curb, -200), -16);
        stage(Stage::reverse);
    } else if (scene.stage == Stage::reverse && nearGoal(0, 220)) {
        aim(0, at(scene.curb, 400), 15);
        stage(Stage::straighten);
    } else if (scene.stage == Stage::straighten && nearGoal(0, 210)) {
        stop(0);
        if (car->hd.speed < 4)
            return true;
    }
    if (!scene.horn && scene.stage == Stage::reverse && age() > 23) {
        for (auto& follower : car_data) {
            if (&follower == car || !ambientCar(&follower) || follower.hd.speed > 22)
                continue;
            const auto& f = follower.hd.where.t;
            auto rear = behind(0);
            const int forward =
                FIXED((f[0] - p[0]) * RSIN(car->hd.direction) + (f[2] - p[2]) * RCOS(car->hd.direction));
            if (forward < 0 && distance(rear.vx, rear.vz, f[0], f[2]) < 2400 &&
                std::abs(DIFF_ANGLES(car->hd.direction, follower.hd.direction)) < 400) {
                horn(follower);
                scene.horn = true;
                break;
            }
        }
    }

    return false;
}
bool stepAccident() {
    auto* car = scene.vehicles[0].car;
    const auto& p = car->hd.where.t;
    auto& a = scene.actors[0];
    auto& b = scene.actors[1];
    auto& other = *scene.vehicles[1].car;
    if (scene.stage == Stage::approach) {
        const auto& tail = other.hd.where.t;
        const int bumperGap =
            distance(p[0], p[2], tail[0], tail[2]) - car->ap.carCos->colBox.vz - other.ap.carCos->colBox.vz;
        if (bumperGap < 700)
            scene.vehicles[1].speed = 11;
        if (scene.touchedBumpers) {
            scene.collisionDamage = car->totalDamage;
            stop(0);
            stop(1);
            horn(other);
            Start3DSoundVolPitch(-1, SOUND_BANK_SFX, 4, p[0], p[1], p[2], -2300, 3870);
            stage(Stage::contact);
        }
    } else if (scene.stage == Stage::contact && age() > 23) {
        aim(0, at(scene.curb, 1300), 27);
        aim(1, at(scene.curb, -230), 20);
        stage(Stage::pullOver);
    } else if (scene.stage == Stage::pullOver && nearGoal(0, 260) && nearGoal(1, 260)) {
        stop(0);
        stop(1);
        if (!addActor(0, doorFor(0), heading(), true) || !addActor(1, doorFor(1), heading(), true))
            return true;
        stage(Stage::leaveSeat);
    } else if (scene.stage == Stage::leaveSeat && age() > 24) {
        if (!a.ped || !b.ped)
            return true;
        a.doorClip = b.doorClip = -1;
        go(0, at(scene.curb + 240, 620));
        go(1, at(scene.curb + 240, 390));
        stage(Stage::meet);
    } else if (scene.stage == Stage::meet || scene.stage == Stage::work) {
        if (!a.ped || !b.ped)
            return true;
        if (scene.stage == Stage::meet && arrived(0) && arrived(1))
            stage(Stage::work);
        if (scene.stage == Stage::work) {
            look(0, {b.ped->position.vx, 0, b.ped->position.vz});
            look(1, {a.ped->position.vx, 0, a.ped->position.vz});
            for (int i : {0, 1}) {
                auto& pos = scene.actors[i].ped->position;
                QuestVoiceTurn(tick, scene.seed, scene.seed + i, i, pos.vx, pos.vy - 65, pos.vz);
            }
            if (age() > 310) {
                go(0, doorFor(0));
                go(1, doorFor(1));
                stage(Stage::returnLoad);
            }
        }
    } else if (scene.stage == Stage::returnLoad && arrived(0) && arrived(1)) {
        board(0);
        board(1);
        stage(Stage::board);
    } else if (scene.stage == Stage::board && age() >= 25) {
        if (!a.ped || !b.ped)
            return true;
        DestroyPedestrian(a.ped);
        DestroyPedestrian(b.ped);
        aim(1, at(scene.lane, 1550), 25);
        startDeparture();
    }

    return false;
}
bool stepSpill() {
    auto* car = scene.vehicles[0].car;
    const auto& p = car->hd.where.t;
    auto& a = scene.actors[0];
    if (scene.stage == Stage::approach && (nearGoal(0, 1500) || age() > 55)) {
        for (int i = 0; i < 2 + int(scene.seed % 2); ++i) {
            VECTOR pos = behind(-85 + i * 88);
            pos.vy += 125 + i * 19;
            int lateral = (i - 1) * 370 + int(next(230)) - 115, along = 150 + int(next(330));
            VECTOR v{FIXED(lateral * RCOS(car->hd.direction) + along * RSIN(car->hd.direction)),
                     65 + int(next(210)),
                     FIXED(-lateral * RSIN(car->hd.direction) + along * RCOS(car->hd.direction))};
            scene.objects[i] = QuestPlaceEventCrate(pos, heading() + i * 472, v,
                                                   (int(next(700)) - 350) * .01f);
        }
        cue(StreetSound::cart, behind(0));
        stage(Stage::pullOver);
    } else if (scene.stage == Stage::pullOver && nearGoal(0, 200) && car->hd.speed < 16) {
        stop(0);
        if (!addActor(0, doorFor(0), heading(), true))
            return true;
        stage(Stage::leaveSeat);
    } else if (scene.stage == Stage::leaveSeat && age() > 24) {
        if (!a.ped)
            return true;
        a.doorClip = -1;
        stage(Stage::collect);
    } else if (scene.stage == Stage::collect) {
        if (!a.ped)
            return true;
        VECTOR crate;
        if (scene.collected >= int(scene.objects.size())) {
            go(0, doorFor(0));
            stage(Stage::meet);
            return false;
        }
        if (!QuestFindEventProp(scene.objects[scene.collected], crate) ||
            distance(crate.vx, crate.vz, p[0], p[2]) > 4000) {
            collectNext();
            return false;
        }
        go(0, crate);
        if (arrived(0, 95)) {
            look(0, crate);
            stage(Stage::lift);
        }
    } else if (scene.stage == Stage::lift && age() >= 16) {
        if (!a.ped)
            return true;
        QuestRemoveEventProp(scene.objects[scene.collected]);
        scene.carrying = true;
        go(0, behind(0), 12);
        stage(Stage::returnLoad);
    } else if (scene.stage == Stage::returnLoad && arrived(0)) {
        cue(StreetSound::latch, behind(0), .28f);
        scene.carrying = false;
        collectNext();
    } else if (scene.stage == Stage::meet && arrived(0)) {
        board(0);
        stage(Stage::board);
    } else if (scene.stage == Stage::board && age() >= 25) {
        if (!a.ped)
            return true;
        DestroyPedestrian(a.ped);
        startDeparture();
    }

    return false;
}
bool stepBreakdown() {
    auto* car = scene.vehicles[0].car;
    auto& a = scene.actors[0];
    auto& b = scene.actors[1];
    if (!a.ped || !b.ped)
        return true;
    if (scene.stage == Stage::leaveSeat && age() > 25) {
        a.doorClip = -1;
        go(0, behind(-68));
        go(1, behind(68));
        stage(Stage::meet);
    } else if (scene.stage == Stage::meet && arrived(0, 120) && arrived(1, 120)) {
        aim(0, at(scene.curb, 1500), 9);
        stage(Stage::work);
    } else if (scene.stage == Stage::work) {
        for (int i : {0, 1}) {
            auto& actor = scene.actors[i];
            go(i, behind(i ? 68 : -68), 14);
            actor.face = (car->hd.direction + 2048) & 4095;
        }
        if (nearGoal(0, 200)) {
            stop(0);
            go(0, doorFor(0));
            go(1, scene.pavement);
            stage(Stage::returnLoad);
        }
    } else if (scene.stage == Stage::returnLoad && arrived(0)) {
        board(0);
        stage(Stage::board);
    } else if (scene.stage == Stage::board && age() > 25) {
        DestroyPedestrian(a.ped);
        return true;
    }

    return false;
}
bool stepRoadworks() {
    auto* car = scene.vehicles[0].car;
    const auto& p = car->hd.where.t;
    auto& a = scene.actors[0];
    if (!a.ped)
        return true;
    if (scene.stage == Stage::work) {
        if (age() % 105 == 36)
            cue(StreetSound::latch, scene.hole, .36f);
        if (GameLevel == 0 && age() % 10 == 0) {
            VECTOR steam{scene.hole.vx, -scene.hole.vy - 8, scene.hole.vz}, drift{1, -5, 0};
            Setup_Smoke(&steam, 25, 100, SMOKE_WHITE, 0, &drift, 1);
        }
        if (age() > 500)
            stage(Stage::collect);
    } else if (scene.stage == Stage::collect) {
        VECTOR cone;
        if (scene.collected == 4) {
            go(0, doorFor(0));
            stage(Stage::meet);
        } else if (QuestFindEventProp(scene.objects[scene.collected], cone) &&
                   distance(cone.vx, cone.vz, p[0], p[2]) < 3200) {
            go(0, cone);
            if (arrived(0, 100)) {
                QuestRemoveEventProp(scene.objects[scene.collected]);
                collectNext();
            }
        } else
            collectNext();
    } else if (scene.stage == Stage::meet && arrived(0)) {
        board(0);
        stage(Stage::board);
    } else if (scene.stage == Stage::board && age() >= 25) {
        DestroyPedestrian(a.ped);
        startDeparture();
    }

    return false;
}
} // namespace

// The doors, pickup points and pushers track the actual cars and loose bodies,
// including displacement by the player while a scene is in progress.
bool stepIncident() {
    if (scene.kind == Event::alleyShootout)
        return stepShootout();
    auto* car = scene.vehicles[0].car;
    if (!ambientCar(car) ||
        ((scene.kind == Event::accident || trafficStopActive()) && !ambientCar(scene.vehicles[1].car)))
        return true;
    const auto& p = car->hd.where.t;
    const bool bumperContact =
        scene.kind == Event::accident && scene.stage == Stage::approach && scene.touchedBumpers;
    if (distance(MainPlayer.pos[0], MainPlayer.pos[2], p[0], p[2]) > 76 * 256 ||
        (!bumperContact && car->totalDamage - scene.collisionDamage > 2200))
        return true;
    auto& a = scene.actors[0];
    auto& b = scene.actors[1];
    const bool needsActor =
        scene.kind == Event::taxi || scene.kind == Event::breakdown || scene.kind == Event::roadworks ||
        ((scene.kind == Event::spill || scene.kind == Event::accident) && scene.stage >= Stage::leaveSeat);
    if (scene.stage != Stage::depart && needsActor &&
        (!a.ped || ((scene.kind == Event::accident || scene.kind == Event::breakdown) && !b.ped)))
        return true;
    if ((a.ped && a.ped->fpRestState != advanceActor) || (b.ped && b.ped->fpRestState != advanceActor))
        return true;
    if (scene.stage == Stage::depart)
        return age() > 90 || nearGoal(0, 420);
    switch (scene.kind) {
    case Event::chase:
        return stepTrafficStop();
    case Event::taxi:
        return stepTaxi();
    case Event::parallelPark:
        return stepParallelPark();
    case Event::accident:
        return stepAccident();
    case Event::spill:
        return stepSpill();
    case Event::breakdown:
        return stepBreakdown();
    case Event::roadworks:
        return stepRoadworks();
    default:
        return true;
    }
}
} // namespace street_events

using namespace street_events;

bool QuestEventReversing(const CAR_DATA* car) {
    return ambientCar(car) && scene.kind == Event::parallelPark && scene.vehicles[0].car == car &&
           scene.stage == Stage::reverse && scene.vehicles[0].speed < 0;
}
void QuestForgetEventPed(PEDESTRIAN* p) {
    audience[p - pedestrians] = {};
    for (auto& a : scene.actors)
        if (a.ped == p)
            a = {};
}
bool QuestEventDoorPose(const PEDESTRIAN& ped, float fraction) {
    for (const auto& a : scene.actors) {
        if (a.ped != &ped || a.doorClip < 0 || ped.fpAgitatedState)
            continue;
        PEDESTRIAN pose = ped;
        pose.type = PED_ACTION_TYPE(a.doorClip);
        pose.pedType = OTHER_SPRITE;
        SetupPedMotionData(&pose);
        if (!pose.motion)
            return false;
        const int count = std::max(1, int(reinterpret_cast<const unsigned short*>(pose.motion)[2]) - 1);
        const float phase = std::clamp((float(tick - a.doorTick) + fraction) / 24.f, 0.f, 1.f);
        const int seat = scene.kind == Event::accident && &a == &scene.actors[1] ? 1 : 0;
        const auto* car = scene.vehicles[seat].car;
        if (car) {
            float inside = pose.type == PED_ACTION_GETINCAR ? phase : 1.f - phase;
            inside = inside * inside * (3.f - 2.f * inside);
            const float across = curbSide() * inside * (car->ap.carCos->colBox.vx + 15);
            pose.position.vx -= int(across * RCOS(car->hd.direction) / ONE);
            pose.position.vz += int(across * RSIN(car->hd.direction) / ONE);
            pose.position.vy -= int((car->ap.carCos->wheelSize * .5f + 20.f) * inside);
        }
        const float t = phase * (count - 1);
        QuestPreviewCivilian(&ped - pedestrians, pose, int(t), std::min(int(t) + 1, count - 1), t - int(t), 0, 0,
                             0, {});
        return true;
    }
    return false;
}
bool QuestIncidentGesture(const PEDESTRIAN& p, float& left, float& right) {
    if (scene.kind != Event::accident || scene.stage != Stage::work)
        return false;
    for (int i : {0, 1})
        if (scene.actors[i].ped == &p) {
            QuestTalkGesture(tick, scene.seed, scene.seed + i, i, left, right);
            return true;
        }
    return false;
}
bool QuestIncidentJob(const PEDESTRIAN& p, float fraction, StreetPerformance& job) {
    const bool first = scene.actors[0].ped == &p;
    if ((!first && scene.actors[1].ped != &p) || p.fpAgitatedState)
        return false;
    const float t = float(age()) + fraction;
    if (scene.kind == Event::alleyShootout && scene.stage == Stage::work)
        job = {StreetJob::shooting,t};
    else if (scene.kind == Event::taxi && scene.stage == Stage::approach)
        job = {StreetJob::hitchhiker, t, 1.f};
    else if (scene.kind == Event::breakdown && scene.stage == Stage::work)
        job = {StreetJob::pushCar, t};
    else if (scene.kind == Event::roadworks && scene.stage == Stage::work)
        job = {StreetJob::repair, t};
    else if (scene.kind == Event::spill && (scene.stage == Stage::lift || scene.carrying))
        job = {StreetJob::carryParcel,
               t,
               scene.carrying ? 1.f : 0.f,
               0,
               0,
               scene.carrying ? std::max(0.f, 1.f - t / 14.f) : std::min(1.f, t / 14.f)};
    else
        return false;
    return true;
}
void QuestDrawIncident() {
    QuestDrawStreetGunfire();
    if (scene.kind == Event::roadworks && scene.stage == Stage::work) {
        auto pos = scene.hole;
        pos.vy = -pos.vy - 5;
        // Follow the road plane on hills and bridge approaches.
        int type, hx, hz;
        MATRIX basis = identity;
        if (ground(pos.vx + 128, pos.vz, scene.hole.vy, type, hx) &&
            ground(pos.vx, pos.vz + 128, scene.hole.vy, type, hz)) {
            basis.m[1][0] = std::clamp((scene.hole.vy - hx) * 32, -2048, 2048);
            basis.m[1][2] = std::clamp((scene.hole.vy - hz) * 32, -2048, 2048);
        }
        QuestDrawStreetObject(StreetObject::manhole, basis, pos);
    }
    for (int i = 0; i < MAX_CARS; ++i)
        if (taxiSigns[i] && car_data[i].controlType != CONTROL_TYPE_NONE) {
            const auto& c = car_data[i];
            const auto& m = c.hd.drawCarMat;
            const auto& box = c.hd.oBox;
            VECTOR pos{box.location.vx, -box.location.vy, box.location.vz};
            const int height = box.length[1] + 16;
            pos.vx -= FIXED(height * m.m[0][1]);
            pos.vy -= FIXED(height * m.m[1][1]);
            pos.vz -= FIXED(height * m.m[2][1]);
            QuestDrawStreetObject(StreetObject::taxiSign, m, pos);
        }
}
void QuestWitnessImpact(int x, int y, int z) {
    if (!QuestIncidentReactionsEnabled() || (lastCrash && tick - lastCrash < 180))
        return;
    crash = {x, y, z};
    lastCrash = tick;
    int count = 0;
    for (auto* p = pUsedPeds; p && count < 5; p = p->pNext) {
        if (p->pedType != CIVILIAN || p->type != PED_ACTION_CIVWALK || p->fpAgitatedState ||
            p->fpRestState == advanceActor || std::abs(p->position.vy + y) > 540)
            continue;
        int d = distance(x, z, p->position.vx, p->position.vz);
        if (d < 480 || d > 4400)
            continue;
        auto& w = audience[p - pedestrians];
        const unsigned variation = (unsigned(p - pedestrians) * 31 + tick) % 59;
        w = {tick + 3 + variation % 12, tick + 82 + variation, p->dir.vy, p->speed};
        ++count;
    }
}
bool QuestIsWitness(const PEDESTRIAN& p) {
    const auto& w = audience[&p - pedestrians];
    return w.end && tick >= w.start && tick < w.end;
}
bool QuestWatchingCrash(PEDESTRIAN* p) {
    auto& w = audience[p - pedestrians];
    if (!w.end || tick < w.start)
        return false;
    if (tick >= w.end) {
        p->dir.vy = w.heading;
        p->speed = w.speed;
        p->head_rot = 0;
        w = {};
        return false;
    }
    const int dir = ratan2(crash.vx - p->position.vx, crash.vz - p->position.vz) + 2048;
    // Existing shop visits keep their precise standing spot. Walkers may take
    // a couple of steps toward the commotion while remaining on the sidewalk.
    const int desired = (tick + 14 >= w.end) ? w.heading : dir;
    p->dir.vy = (p->dir.vy + std::clamp(DIFF_ANGLES(p->dir.vy, desired), -94, 94)) & 4095;
    p->speed = 0;
    if (w.speed && ((p - pedestrians) & 1) && tick - w.start < 27 &&
        distance(p->position.vx, p->position.vz, crash.vx, crash.vz) > 1050) {
        const int x = p->position.vx - FIXED(8 * RSIN(p->dir.vy)), z = p->position.vz - FIXED(8 * RCOS(p->dir.vy));
        int s, h;
        if (ground(x, z, -p->position.vy - 130, s, h) && footpath(s) && std::abs(h + p->position.vy + 130) < 48) {
            VECTOR check{x, h + 90, z};
            if (CellEmpty(&check, 65, true)) {
                p->position = {x, -h - 130, z};
                p->speed = 8;
                p->frame1 = (p->frame1 + 1) % 31;
            }
        }
    }
    return true;
}
bool QuestActorOwnVehicle(const PEDESTRIAN& ped, const CAR_DATA* car) {
    if (!ambientCar(car) || car->hd.speed > 44)
        return false;
    for (const auto& a : scene.actors)
        if (a.ped == &ped)
            return scene.vehicles[0].car == car || scene.vehicles[1].car == car;
    return false;
}

void QuestEventCarContact(const CAR_DATA& a, const CAR_DATA& b) {
    if (scene.kind != Event::accident || scene.stage != Stage::approach)
        return;
    auto* lead = scene.vehicles[0].car;
    auto* tail = scene.vehicles[1].car;
    if ((&a == lead && &b == tail) || (&b == lead && &a == tail))
        scene.touchedBumpers = true;
}
