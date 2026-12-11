#include "driver2.h"
#include "story.h"
#include "driver1/cities.h"
#include "driver1/mission_rules.h"
#include "garage.h"
#include "cargo.h"
#include "taxi.h"
#include "car_textures.h"
#include "chase_replay.h"
#include "C/cars.h"
#include "C/camera.h"
#include "flyby.h"
#include "C/convert.h"
#include "C/gamesnd.h"
#include "C/sound.h"
#include "C/cell.h"
#include "C/models.h"
#include "C/civ_ai.h"
#include "C/cop_ai.h"
#include "C/glaunch.h"
#include "C/handling.h"
#include "C/main.h"
#include "C/mission.h"
#include "C/overlay.h"
#include "C/overmap.h"
#include "C/pedest.h"
#include "C/players.h"
#include "C/replays.h"
#include "C/system.h"
#include "C/dr2roads.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <cmath>

namespace Driver1Story {
namespace {
constexpr int ticcosRide = base + 2;
constexpr int clockUnitsPerSecond = 16384;
constexpr int clockUnitsPerTick = clockUnitsPerSecond / 30;
// Values set by Driver 1 mission scripts.
enum class Objective { none = 0, scarePassenger = 4, chase = 5, damageCar = 6 };
const Script* current;
struct Target {
    int x = 0, z = 0, radius = 0, car = -1;
    int outer = 24000;
    bool active = false;
    const char* hint = nullptr;
    int hintTicks = 0;
};
struct SceneActor {
    PEDESTRIAN* ped = nullptr;
    int dx = 0, dz = 0, stride = CIV_PED_WALK_STRIDE, appearance = 0;
    XZPAIR from{}, to{};
    int startTick = 0, duration = 0;
};
struct Runtime {
    size_t pc = 0;
    const Record* finalDrivingObjective = nullptr;
    Objective objective = Objective::none;
    int delay = 0, earlyLimit = 0, cops = 1, linked = 0, lead = -1, scare = 0;
    int vars[80]{};
    const char* strings[80]{};
    Target targets[10]{};
    int parked[12], hinted = -1, gangCar = -1;
    const int* speech = nullptr;
    int speechDelay = 0;
    TaxiScare passenger;
    Driver1::PoliceRules policeRules;
    int clock = 0, clockStart = 0;
    bool clockRunning = false, countUp = false, restoreCar = false;
    bool scriptStopsPlayer = false;
    int sceneSize = 0, sceneFrame = 0, sceneLength = 0;
    int actorTrack = 0, cameraTrack = 1;
    bool sceneFollowsEvent = false; // Opcode 111 0: the scene camera looks at the mission's object.
    struct SoundCue {
        int ticks = -1, sample = 0, volume = 0, pitch = 4096;
        bool speech = false;
    } cues[3];
    const int* garageDoor = nullptr;
    int route[4][4]{};
    VECTOR sceneEye[2]{};
    SceneActor actors[8]{};
    bool police = false, early = false, leadEnded = false, leadCaught = false;
    Runtime() {
        vars[9] = vars[45] = 1;
        vars[31] = 100;
        std::fill(std::begin(parked), std::end(parked), -1);
    }
} vm;

void message(const char* text, int priority = 2, int seconds = 2) {
    if (text && *text) SetMissionMessage(const_cast<char*>(text), priority, seconds);
}
bool tracked(int slot) {
    if (slot < 0) return false;
    if (std::find(std::begin(vm.parked), std::end(vm.parked), slot) != std::end(vm.parked)) return true;
    for (const auto& t : vm.targets)
        if (t.car == slot) return true;
    return false;
}
// Busy streets can fill every slot. Make room by removing the farthest plain traffic car.
bool freeTrafficSlot() {
    CAR_DATA* farthest = nullptr;
    int64_t best = -1;
    for (int i = 0; i < MAX_CARS; ++i) {
        auto& c = car_data[i];
        if (c.controlType != CONTROL_TYPE_CIV_AI || reservedSlots[i] || tracked(i) ||
            (c.controlFlags & (CONTROL_FLAG_COP | CONTROL_FLAG_COP_SLEEPING)) || Driver1::recordedTrafficCar(i))
            continue;
        const int64_t dx = int64_t(c.hd.where.t[0]) - MainPlayer.pos[0], dz = int64_t(c.hd.where.t[2]) - MainPlayer.pos[2];
        if (dx * dx + dz * dz > best) {
            best = dx * dx + dz * dz;
            farthest = &c;
        }
    }
    return farthest && PingOutCar(farthest);
}
int spawnParked(int heading, int x, int z, int model, int palette, int flags = 0, int residentSlot = -1) {
    LONGVECTOR4 pos{x, 10000, z, 0};
    int slot = CreateStationaryCivCar(heading, 0, 0, &pos, model, palette, flags, residentSlot);
    if (slot < 0 && freeTrafficSlot()) slot = CreateStationaryCivCar(heading, 0, 0, &pos, model, palette, flags, residentSlot);
    return slot;
}
int carAt(int x, int z, int heading, int model, int palette, int flags = 0) {
    return spawnParked(heading, x, z, model, palette, flags);
}
void updatePolice() {
    CopsAllowed = vm.police && vm.cops > 0;
    maxCopCars = CopsAllowed ? vm.cops : 0;
    gMinimumCops = std::min(maxCopCars, vm.vars[46]);
}
void setPoint(int index, int radius, int x, int z) {
    if (unsigned(index) >= std::size(vm.targets)) return;
    vm.targets[index] = {x, z, radius, -1, std::max(24000, radius), true, nullptr};
    auto& mark = MissionTargets[index];
    mark = {};
    mark.type = Target_Point;
    mark.s.display_flags = 0x70;
    mark.s.target_flags = TARGET_FLAG_ACTIVE_P1 | TARGET_FLAG_VISIBLE_P1;
    mark.s.point.posX = x;
    mark.s.point.posZ = z;
    mark.s.point.radius = radius;
    mark.s.point.loseTailMessage = -1;
}
void clearPoint(int i) {
    vm.targets[i].active = false;
    MissionTargets[i] = {};
}
void updateMarker(int i) {
    MissionTargets[i].s.target_flags |= TARGET_FLAG_ACTIVE_P1 | TARGET_FLAG_VISIBLE_P1;
    auto& t = vm.targets[i];
    if (t.car >= 0 && car_data[t.car].controlType != CONTROL_TYPE_NONE) {
        t.x = car_data[t.car].hd.where.t[0];
        t.z = car_data[t.car].hd.where.t[2];
        auto& mark = MissionTargets[i];
        mark.type = Target_Car;
        mark.s.car.slot = t.car;
        mark.s.car.posX = t.x;
        mark.s.car.posZ = t.z;
    }
}
int targetDistance(int x, int z) {
    VECTOR position{MainPlayer.pos[0], 0, MainPlayer.pos[2]}, dest{x, 0, z};
    return Long2DDistance(&position, &dest);
}
bool hasPoliceTail(const CAR_DATA& car) {
    return copsAreInPursuit && car.felonyRating >= 659;
}
void saveCondition(CarCondition& state, const CAR_DATA& car) {
    std::copy_n(car.ap.damage, 6, state.panels);
    state.damage = car.totalDamage;
    state.felony = car.felonyRating;
    state.clock = vm.clock;
}
void restoreCondition(CAR_DATA& car, const CarCondition& state) {
    std::copy_n(state.panels, 6, car.ap.damage);
    car.totalDamage = state.damage;
    car.ap.needsDenting = 1;
}
void sceneIdle(PEDESTRIAN*) {}
VECTOR scenePosition(const int* point, const CAR_DATA& playerCar) {
    VECTOR offset{point[0], point[1], point[2]};
    const int mode = point[3] & 7;
    if (mode == 2)
        return {camera_position.vx + offset.vx, camera_position.vy + offset.vy, camera_position.vz + offset.vz};
    if (mode != 1 && mode != 3 && mode != 4 && mode != 6) return offset;
    const auto& baseCar = (mode == 3 || mode == 6) && vm.lead >= 0 ? car_data[vm.lead] : playerCar;
    if (mode == 4 || mode == 6) {
        SVECTOR local{short(offset.vx), short(offset.vy), short(offset.vz)};
        MATRIX rotation = baseCar.hd.drawCarMat;
        ApplyMatrix(&rotation, &local, &offset);
    }
    return {baseCar.hd.where.t[0] + offset.vx, offset.vy - baseCar.hd.where.t[1], baseCar.hd.where.t[2] + offset.vz};
}
void beginScene() {
    vm.sceneFrame = 0;
    vm.sceneLength = 1;
    vm.sceneFollowsEvent = false;
    gStopPadReads = 1;
    const auto& car = car_data[MainPlayer.playerCarId];
    vm.sceneEye[0] = scenePosition(vm.route[2 * vm.cameraTrack], car);
    vm.sceneEye[1] = scenePosition(vm.route[2 * vm.cameraTrack + 1], car);
    const auto& a = vm.route[2 * vm.actorTrack];
    const auto& b = vm.route[2 * vm.actorTrack + 1];
    // Flag 8 sends an actor to the door facing the other point, flag 16 to the door on the far side
    // (the PS1 route resolver picks the nearer or farther door). The Rescue's passengers use 16.
    const bool fromCar = (a[3] & 0x18) || (!a[0] && !a[2]);
    const bool toCar = (b[3] & 0x18) || (!b[0] && !b[2]);
    const auto& outside = fromCar ? b : a;
    const bool farDoor = ((fromCar ? a : b)[3] & 0x18) == 0x10;
    const int cs = RCOS(car.hd.direction), sn = RSIN(car.hd.direction);
    int side =
        int64_t(outside[0] - car.hd.where.t[0]) * cs - int64_t(outside[2] - car.hd.where.t[2]) * sn < 0 ? -1 : 1;
    if (farDoor) side = -side;
    const int offset = side * (car.ap.carCos->colBox.vx + CityLength(GameLevel, 45));
    const XZPAIR door{car.hd.where.t[0] + FIXED(offset * cs), car.hd.where.t[2] - FIXED(offset * sn)};
    int start = 0;
    for (int i = 0; i < vm.sceneSize; ++i) {
        auto& actor = vm.actors[i];
        actor.from = fromCar ? door : XZPAIR{a[0] + actor.dx, a[2] + actor.dz};
        actor.to = toCar ? door : XZPAIR{b[0] + actor.dx, b[2] + actor.dz};
        const double distance = std::hypot(double(actor.to.x - actor.from.x), double(actor.to.z - actor.from.z));
        actor.duration = std::max(1, int(std::ceil(distance / CityLength(GameLevel, actor.stride))));
        actor.startTick = start;
        vm.sceneLength = std::max(vm.sceneLength, start + actor.duration + 1);
        start += actor.stride > 20 ? 22 : 40;
    }
}
bool advanceScene() {
    if (!vm.sceneLength) return true;
    for (int i = 0; i < vm.sceneSize; ++i) {
        auto& actor = vm.actors[i];
        const int tick = vm.sceneFrame - actor.startTick;
        if (tick < 0 || tick > actor.duration) continue;
        if (tick == 0) {
            actor.ped = CreatePedestrian();
            if (!actor.ped) continue;
            auto& ped = *actor.ped;
            ped.pedType = CIVILIAN;
            ped.type = actor.stride > 20 ? PED_ACTION_CIVRUN : PED_ACTION_CIVWALK;
            ped.padId = -1;
            ped.pallet = actor.appearance;
            ped.fpRestState = sceneIdle;
            SetupCivPedWalk(&ped);
            ped.dir.vy = ratan2(actor.from.x - actor.to.x, actor.from.z - actor.to.z);
        }
        auto* ped = actor.ped;
        if (!ped) continue;
        ped->position.vx = actor.from.x + int(int64_t(actor.to.x - actor.from.x) * tick / actor.duration);
        ped->position.vz = actor.from.z + int(int64_t(actor.to.z - actor.from.z) * tick / actor.duration);
        VECTOR ground{ped->position.vx, MainPlayer.pos[1], ped->position.vz};
        ped->position.vy = -MapHeight(&ground) - 130;
        ped->frame1 = tick % 31;
        if (tick == actor.duration) DestroyPedestrian(ped);
    }
    if (++vm.sceneFrame < vm.sceneLength) return false;
    for (auto& actor : vm.actors) {
        if (actor.ped && actor.ped->fpRestState == sceneIdle) DestroyPedestrian(actor.ped);
        actor = {};
    }
    vm.sceneSize = vm.sceneLength = 0;
    gStopPadReads = vm.scriptStopsPlayer;
    return true;
}
bool linkCar(int i, int id) {
    if (unsigned(i) >= std::size(vm.targets)) return false;
    int slot = -1;
    const auto& prev = vm.targets[0];
    if (id == 23) {
        slot = vm.lead;
    } else if (id == -1) {
        activateEventMarker(i);
        return true;
    } else if (id == -2) {
        slot = vm.gangCar >= 0 ? vm.gangCar : vm.parked[i];
        if (vm.gangCar < 0 && (slot < 0 || car_data[slot].controlType == CONTROL_TYPE_NONE ||
            targetDistance(car_data[slot].hd.where.t[0], car_data[slot].hd.where.t[2]) >= 45000))
            slot = vm.parked[i] = carAt(prev.x, prev.z, 0, 2, 0);
    } else if (unsigned(id) < std::size(vm.parked))
        slot = vm.parked[id];
    if (slot >= 0) {
        int r = vm.targets[i].radius, outer = vm.targets[i].outer;
        setPoint(i, r ? r : 1500, car_data[slot].hd.where.t[0], car_data[slot].hd.where.t[2]);
        vm.targets[i].outer = outer;
        vm.targets[i].car = slot;
        if (slot == vm.gangCar) {
            car_data[slot].inform = &MissionTargets[i].s.target_flags;
            MissionTargets[i].s.target_flags |= TARGET_FLAG_CAR_PINGED_IN;
        }
        vm.linked = i;
        updateMarker(i);
    }
    return slot >= 0;
}
// The script asks traffic for a car coming towards Tanner. Both drivers
// must see the other ahead. The original retries until traffic supplies one.
int oncomingCar(const CAR_DATA& playerCar) {
    for (int i = 0; i < MAX_CARS; ++i) {
        const auto& other = car_data[i];
        if (other.controlType != CONTROL_TYPE_CIV_AI || other.ai.c.ctrlState != CIV_AI_CTRL_DRIVE ||
            (other.controlFlags & CONTROL_FLAG_COP) || other.totalDamage >= 8192) continue;
        const int dx = other.hd.where.t[0] - playerCar.hd.where.t[0];
        const int dz = other.hd.where.t[2] - playerCar.hd.where.t[2];
        auto forward = [&](int yaw) { return int64_t(dx)*RSIN(yaw) + int64_t(dz)*RCOS(yaw); };
        if (forward(playerCar.hd.direction) > 0 && forward(other.hd.direction) < 0) return i;
    }
    return -1;
}

void nearestHint() {
    int nearest = -1, best = INT_MAX;
    for (unsigned i = 0; i < std::size(vm.targets); ++i) {
        const auto& t = vm.targets[i];
        if (!t.active || !t.hint) continue;
        const int d = targetDistance(t.x, t.z);
        if (d < best) { best = d; nearest = i; }
    }
    if (nearest < 0 || nearest == vm.hinted || Mission.message_timer[0] > 0) return;
    vm.hinted = nearest;
    const auto& t = vm.targets[nearest];
    message(t.hint, 1, std::max(1,t.hintTicks / 30));
}

void displayChaseClock() {
    vm.clock = int(int64_t(Driver1::chaseFramesLeft()) * clockUnitsPerSecond / 30);
    Driver1::showChaseTimer();
}

bool reached(CAR_DATA& car) {
    if (vm.objective == Objective::scarePassenger) {
        vm.scare += vm.passenger.score(car);
        int limit = vm.vars[16] > 0 ? vm.vars[16] : 1650;
        EnablePercentageBar(&DamageBar, limit);
        DamageBar.tag = "Scare";
        DamageBar.position = std::min(limit, vm.scare);
        return vm.scare >= limit;
    }
    if (vm.objective == Objective::chase || vm.objective == Objective::damageCar) {
        auto& target = vm.targets[vm.linked];
        if (target.car < 0) return false;
        if (vm.objective == Objective::damageCar && vm.gangCar >= 0 &&
            car_data[vm.gangCar].inform != &MissionTargets[vm.linked].s.target_flags) {
            message(failureText(), 3);
            SetMissionFailed(FAILED_MESSAGESET);
            return false;
        }
        auto& other = car_data[target.car];
        const int limit = vm.vars[31];
        if (vm.objective == Objective::chase || vm.vars[56]) {
            EnablePercentageBar(&DamageBar, limit);
            DamageBar.position = std::min<int>(limit, other.totalDamage);
        } else {
            DamageBar.active = 0;
        }
        if (vm.objective == Objective::chase) {
            vm.clockRunning = false;
            displayChaseClock();
            const Driver1::ChaseRange range{target.radius, target.outer};
            const auto result = range.check(int64_t(target.x) - MainPlayer.pos[0], int64_t(target.z) - MainPlayer.pos[2],
                                            Driver1::chaseFramesLeft() == 0, other.totalDamage >= limit);
            if (result == Driver1::ChaseRange::escaped) {
                message(vm.strings[23] ? vm.strings[23] : "You lost him!", 3);
                SetMissionFailed(FAILED_MESSAGESET);
            }
            return result == Driver1::ChaseRange::caught;
        }
        return other.totalDamage >= limit;
    }
    nearestHint();
    for (unsigned i = 0; i < std::size(vm.targets); ++i) {
        const auto& t = vm.targets[i];
        if (!t.active) continue;
        const int distance = targetDistance(t.x, t.z);
        if (distance >= t.outer) continue;
        if (vm.vars[13] && hasPoliceTail(car)) {
            message(vm.strings[20], 1);
            continue;
        }
        const bool inside = distance < t.radius;
        if (vm.early && vm.clock > vm.earlyLimit) {
            message(vm.strings[7], 1);
            if (inside) car.felonyRating = std::min(4096, car.felonyRating + 34);
            continue;
        }
        if (!inside || (vm.vars[32] && car.hd.speed > vm.vars[33])) continue;
        clearPoint(i);
        return true;
    }
    // Bait for a Trap keeps monitoring slot zero while slot one is the destination.
    if (vm.vars[71] && vm.targets[0].car >= 0) {
        const auto& t = vm.targets[0];
        const auto& p = car_data[t.car].hd.where.t;
        const int64_t dx = int64_t(p[0]) - MainPlayer.pos[0], dz = int64_t(p[2]) - MainPlayer.pos[2];
        if (dx * dx + dz * dz > t.outer) {
            message(vm.strings[23] ? vm.strings[23] : "You lost him!", 3);
            SetMissionFailed(FAILED_MESSAGESET);
            return false;
        }
    }
    return false;
}
} // namespace
int loadSpeechBank(int number) {
    // The retail sound loader groups ladder mission IDs by their upper bound.
    constexpr unsigned char banks[][2] = {{1,3},{3,5},{11,4},{17,3},{18,6},{20,9},{21,3},
                                          {37,9},{43,7},{44,8},{54,4},{62,9},{174,2}};
    const int id = discMissionId(number);
    char path[] = "D1PACK1\\VOICES.BLK";
    for (const auto& range : banks) {
        if (id > range[0]) continue;
        unsigned offsets[2];
        if (LoadfileSeg(path, (char*)offsets, range[1]*4, sizeof(offsets)) != sizeof(offsets) ||
            offsets[1] <= offsets[0] || offsets[1] > 1102180) break;
        std::vector<char> bytes(offsets[1]-offsets[0]);
        if (bytes.size() < 4 || LoadfileSeg(path, bytes.data(), offsets[0], bytes.size()) != int(bytes.size())) break;
        int samples;
        memcpy(&samples, bytes.data(), sizeof(samples));
        if (samples <= 0 || samples > 16 || bytes.size() < 4 + size_t(samples) * 16) break;
        LoadSoundBankDynamic(bytes.data(), bytes.size(), SOUND_BANK_MISSION);
        return samples;
    }
    return 0;
}

bool nearRoadblockDestination(int x, int z, int footprint) {
    if (!mission(gCurrentMissionNumber) || !current) return false;
    // Protect the approach before the script activates its final, smaller stop marker.
    for (const auto& r : current->records) {
        if (r.op != 25 && r.op != 69) continue;
        const int* point = r.args + (r.op == 69);
        if (point[0] <= 0 || point[0] > 16000) continue; // Large triggers only advance the script.
        const int64_t radius = 80 * 256 + point[0] + footprint;
        const int64_t dx = int64_t(x) - point[1], dz = int64_t(z) - point[2];
        if (dx * dx + dz * dz <= radius * radius) return true;
    }
    return false;
}

void clearMission() {
    Driver1::Flyby::reset();
    openGarageDoorModel = -1;
    if (!current) return;
    current = nullptr;
    vm = Runtime{};
    resetCargo();
    resetEvent(-1);
}

bool load(int number) {
    current = script(number);
    if (!current) return false;
    vm.restoreCar = current->resumeCar;
    if (!NoPlayerControl) restartMission();
    resetEvent(number);
    auto& h = *MissionHeader;
    h.city = current->city;
    h.type = 0;
    h.timer = 0;
    h.timerFlags = 0;
    h.cops = {};
    h.cops.speed = h.cops.power = 4096;
    h.time = current->time;
    h.weather = current->weather;
    h.maxDamage = 22000;
    h.playerCarModel = Driver1::playerBody(current->playerCar);
    h.playerCarColour = 0;
    const Spawn& carry = carriedCar();
    h.playerStartPosition = {current->x, current->z};
    h.playerStartRotation = current->heading;
    if (!current->hasStart && carry.valid) {
        h.playerStartPosition = {carry.x, carry.z};
        h.playerStartRotation = carry.heading;
        if (current->playerCar < 0) h.playerCarModel = Driver1LegacyPlayerBody(h.city, carry.model);
        h.playerCarColour = carry.colour;
    }
    for (const auto& r : current->records) {
        if (r.op == 7) vm.finalDrivingObjective = &r;
        if (r.op == 98) vm.garageDoor = r.args;
    }
    memset(MissionTargets, 0, sizeof(MS_TARGET) * MAX_MISSION_TARGETS);
    if (number == interview) D1Garage_Reset();
    return true;
}

bool initChase() {
    // Each story chase has a block of 20 directory entries in REPLAY.BLK, with 15 takes.
    constexpr int chaseScripts[] = {6, 11, 24, 27, 35, 40};
    if (!current) return true;
    const auto group = std::find(std::begin(chaseScripts), std::end(chaseScripts), gCurrentMissionNumber - base);
    if (group == std::end(chaseScripts)) return true;
    const int entry = 20 * int(group - chaseScripts) + unsigned(gRandomChase) % 15;
    if (unsigned(current->chaseCar) > 3) return false;
    vm.lead = Driver1::spawnChaseLead(entry, Driver1::missionResidentSlot(current->chaseCar), current->chaseColour);
    MainPlayer.targetCarId = vm.lead; // Player thrust uses the distance to the lead from the first tick.
    return vm.lead >= 0;
}

int policeModelSlot() {
    // The PS1 selects city slot 2 (first civilian body) for an unmarked pursuer.
    if (!vm.vars[8] || (vm.vars[9] && (Random2(0) & 1))) return 3;
    return gCurrentMissionNumber == presidentsRun ? SPECIAL_CAR_SLOT : 2;
}
static const char* wreckText() {
    return vm.strings[21] ? vm.strings[21] : "Your car is wrecked.";
}
void initGarageDoor() {
    openGarageDoorModel = -1;
    if (mission(gCurrentMissionNumber) && vm.garageDoor) {
        openGarageDoorModel = FindModelIdxWithName("GARAGE");
        openGarageDoorPosition = {vm.garageDoor[0], vm.garageDoor[2]};
    }
}
const char* title() {
    return current ? current->title : nullptr;
}
const char* failureText() {
    return vm.strings[5] ? vm.strings[5] : "Out of time";
}

bool sceneCameraActive() {
    return vm.sceneLength && vm.sceneSize;
}

bool sceneCamera(VECTOR& eye, SVECTOR& direction) {
    if (!sceneCameraActive()) return false;
    const VECTOR& start = vm.sceneEye[0];
    const VECTOR& end = vm.sceneEye[1];
    const int frame = std::min(vm.sceneFrame, vm.sceneLength);
    auto interpolate = [&](int a, int b) { return a + int(int64_t(b-a)*frame/vm.sceneLength); };
    eye = {interpolate(start.vx,end.vx), interpolate(start.vy,end.vy), interpolate(start.vz,end.vz)};
    VECTOR target;
    // PS1 0x3D3C0 aims 300 units above the followed object.
    if (vm.sceneFollowsEvent && eventPosition(target)) {
        target.vy -= 300;
        PointAtTarget(&eye, &target, &direction);
        return true;
    }
    // Follow the first actor on its own timeline; once it boards, keep looking at the door
    // where its pedestrian vanished instead of jumping to the scene-wide interpolation.
    const auto& actor = vm.actors[0];
    const int duration = std::max(1, actor.duration);
    const int tick = std::clamp(vm.sceneFrame - actor.startTick, 0, duration);
    target = {actor.from.x + int(int64_t(actor.to.x - actor.from.x) * tick / duration), MainPlayer.pos[1],
              actor.from.z + int(int64_t(actor.to.z - actor.from.z) * tick / duration)};
    target.vy = -MapHeight(&target) - 130; // Same height advanceScene gives the pedestrian.
    if (actor.ped) {
        const auto& p = actor.ped->position;
        target = {p.vx, p.vy, p.vz};
    }
    PointAtTarget(&eye, &target, &direction);
    return true;
}

bool scenePed(const PEDESTRIAN* ped) {
    return ped->fpRestState == sceneIdle;
}

void taxiPedJump() {
    if (vm.objective == Objective::scarePassenger) vm.passenger.pedJump = true;
}

void forgetPed(PEDESTRIAN* ped) {
    if (!vm.sceneLength) return;
    for (auto& actor : vm.actors)
        if (actor.ped == ped) actor.ped = nullptr;
}

void controlLead(CAR_DATA* car) {
    if (!vm.leadEnded && !vm.leadCaught)
        vm.leadEnded = !Driver1::stepChaseCar(car);
    else
        ProcessCarPad(car, 0, 0, 0);
}

static bool runMissionTick() {
    if (Mission.gameover_delay >= 0 || MainPlayer.playerCarId < 0 || !current) return false;
    auto& car = car_data[MainPlayer.playerCarId];
    if (gCurrentMissionNumber == interview) {
        D1Garage_Step(&car);
        return false;
    }
    for (unsigned i = 0; i < std::size(vm.targets); ++i)
        if (vm.targets[i].active) updateMarker(i);
    if (!stepCargo(car)) {
        message(vm.strings[21], 3);
        SetMissionFailed(FAILED_MESSAGESET);
        return false;
    }
    if (vm.restoreCar) {
        vm.restoreCar = false;
        if (carriedCar().valid) {
            const auto& state = playerCondition();
            restoreCondition(car, state);
            car.felonyRating = state.felony;
            vm.clock = vm.clockStart = state.clock;
        }
    }
    if (car.totalDamage >= MaxPlayerDamage[0]) {
        message(wreckText(), 3);
        SetMissionFailed(FAILED_MESSAGESET);
        return false;
    }
    stepEvent();
    for (auto& cue : vm.cues) {
        if (cue.ticks < 0 || cue.ticks-- > 0) continue;
        if (cue.speech) PlaySpeech(&gSpeechQueue, cue.sample);
        else StartSound(-1, SOUND_BANK_MISSION, cue.sample, -cue.volume, cue.pitch);
    }
    if (vm.speech && (vm.vars[59] & 1)) {
        if (vm.speechDelay > 0) {
            --vm.speechDelay;
        } else if (!(vm.vars[59] & 2) || hasPoliceTail(car)) {
            PlaySpeech(&gSpeechQueue, vm.speech[1 + Random2(0) % vm.speech[0]]);
            vm.speechDelay = vm.vars[60] + (vm.vars[61] > 0 ? Random2(0) % vm.vars[61] : 0);
        }
    }
    if (vm.delay > 0) {
        --vm.delay;
        return false;
    }
    while (vm.pc < current->records.size()) {
        const auto& r = current->records[vm.pc];
        const auto* a = r.args;
        switch (r.op) {
        case 1:
            return true;
        case 2:
            if (unsigned(a[0]) >= std::size(vm.vars)) break;
            if (r.text) {
                vm.strings[a[0]] = r.text;
                break;
            }
            vm.vars[a[0]] = a[1];
            if (vm.policeRules.set(a[0], a[1])) vm.policeRules.apply();
            switch (a[0]) {
            case 1:
                car.felonyRating = a[1];
                break;
            case 3:
                vm.objective = static_cast<Objective>(a[1]);
                break;
            case 12:
                gPlayerDamageFactor = a[1];
                break;
            case 37:
                if (a[1]) startEvent();
                break;
            case 67:
                gPuppyDogCop = a[1];
                break;
            case 46:
                updatePolice();
                break;
            case 10:
                MaxPlayerDamage[0] = a[1];
                break;
            }
            break;
        case 4:
            if (unsigned(a[0]) < std::size(vm.cues) && a[1] == 4)
                vm.cues[a[0]] = {a[5], a[2], a[3], a[4], false};
            break;
        case 7:
            if (!reached(car)) return false;
            if (&r == vm.finalDrivingObjective) {
                // Some endings wait for dialogue or an event before STOPPLAYER, or omit it entirely.
                vm.scriptStopsPlayer = true;
                gStopPadReads = 1;
            }
            if (vm.objective == Objective::chase) {
                Mission.timer[0].flags = 0;
                vm.leadCaught = true;
                if (MainPlayer.targetCarId == vm.lead) MainPlayer.targetCarId = -1;
                Driver1::resetChase();
            }
            if (vm.objective == Objective::damageCar && vm.gangCar >= 0) {
                car_data[vm.gangCar].inform = nullptr;
                clearPoint(vm.linked);
                vm.gangCar = -1;
            }
            vm.objective = Objective::none;
            DamageBar.active = 0;
            break;
        case 8:
        case 9:
            vm.countUp = r.op == 8;
            vm.clock = vm.clockStart = vm.countUp ? 0 : a[0];
            vm.clockRunning = true;
            Mission.timer[0].flags = TIMER_FLAG_ACTIVE | TIMER_FLAG_PAUSED;
            break;
        case 10: // STOPPLAYER
        case 11: // RELEASEPLAYER
            vm.scriptStopsPlayer = r.op == 10;
            gStopPadReads = vm.scriptStopsPlayer || vm.sceneLength;
            break;
        case 20:
            for (int j = 0; j < a[0]; ++j) {
                const int* pos = a + 1 + 3 * j;
                const int body = policeModelSlot();
                // An index left from an earlier car would link the objective to whatever traffic now holds its slot.
                if (unsigned(j) < std::size(vm.parked)) vm.parked[j] = -1;
                int slot = spawnParked(pos[0], pos[1], pos[2], residentCarModels[body], 0, CONTROL_FLAG_COP, body);
                if (slot >= 0) {
                    InitCopState(&car_data[slot], nullptr);
                    car_data[slot].ai.p.justPinged = 0;
                    --numCivCars;
                    ++numActiveCops;
                    if (unsigned(j) < std::size(vm.parked)) vm.parked[j] = slot;
                }
            }
            break;
        case 22:
            message(r.text, 2, std::max(1, a[0] / 30));
            break;
        case 24:
            vm.delay = a[0] * 30;
            ++vm.pc;
            return false;
        case 25:
            setPoint(0, a[0], a[1], a[2]);
            break;
        case 28:
            vm.clockRunning = false;
            break;
        case 58:
            vm.clockRunning = false;
            Mission.timer[0].flags = 0;
            break;
        case 29:
            vm.clockRunning = true;
            break;
        case 35:
            vm.earlyLimit = a[0];
            break;
        case 36:
            vm.early = true;
            break;
        case 37:
            vm.early = false;
            break;
        case 38:
            vm.cops = a[0];
            updatePolice();
            break;
        case 49:
        case 50:
            cop_respawn_timer = 0;
            vm.police = r.op == 50;
            updatePolice();
            break;
        case 53:
            car.felonyRating = std::max<int>(car.felonyRating, std::min(4096, 659 + 430 * (a[0] - 1)));
            break;
        case 54:
            if (unsigned(a[0]) < std::size(vm.parked))
                vm.parked[a[0]] = carAt(a[4], a[5], a[3], Driver1::missionBody(a[1], residentCarModels[0]), a[2]);
            break;
        case 63:
            loadCargo(car);
            break;
        case 65:
            std::fill(std::begin(car.ap.damage), std::end(car.ap.damage), a[0]);
            car.totalDamage = a[0] * 6;
            car.ap.needsDenting = 1;
            break;
        case 69:
            setPoint(a[0], a[1], a[2], a[3]);
            break;
        case 70:
            if (unsigned(a[0]) < std::size(vm.targets)) {
                vm.targets[a[0]].hint = r.text;
                vm.targets[a[0]].hintTicks = a[1];
            }
            break;
        case 74:
            vm.sceneSize = std::clamp(a[0], 0, 8);
            break;
        case 77:
            beginScene();
            break;
        case 78:
            if (!advanceScene()) return false;
            break;
        case 80:
            if (unsigned(a[0]) < std::size(vm.actors)) {
                int stride = a[3] > 20 ? std::min(a[3], int(CIV_PED_RUN_STRIDE)) : CIV_PED_WALK_STRIDE;
                if (gCurrentMissionNumber == ticcosRide) stride = CIV_PED_RUN_STRIDE;
                vm.actors[a[0]] = {nullptr, a[1], a[2], stride, a[5]};
            }
            break;
        case 82:
            if (unsigned(a[0]) < std::size(vm.route)) memcpy(vm.route[a[0]], a + 1, sizeof(vm.route[0]));
            break;
        case 83:
            if (unsigned(a[0]) < 2) {
                if ((a[1] & 3) == 1) vm.actorTrack = a[0];
                if ((a[1] & 3) == 2) vm.cameraTrack = a[0];
            }
            break;
        case 87:
            if (!eventFinished()) return false;
            break;
        case 111:
            // The PS1 selects what the scene camera follows: 0 is the mission's object, 1-3 the actors.
            vm.sceneFollowsEvent = a[0] == 0;
            break;
        case 88:
            saveCondition(playerCondition(), car);
            carriedCar() = {1,
                            MainPlayer.pos[0],
                            MainPlayer.pos[2],
                            car.hd.direction,
                            residentCarModels[car.ap.model],
                            car.ap.palette};
            break;
        case 92:
            if (unsigned(a[0]) < std::size(vm.targets)) vm.targets[a[0]].outer = a[1];
            break;
        case 96:
            if (unsigned(a[0]) < std::size(vm.targets) && !(a[1] & 1)) clearPoint(a[0]);
            break;
        case 97:
            if (!linkCar(a[0], a[1])) return false; // Retry when a traffic slot becomes available.
            break;
        case 102:
            vm.gangCar = oncomingCar(car);
            if (vm.gangCar < 0) return false;
            break;
        case 103:
            if (unsigned(a[0]) < std::size(vm.cues))
                vm.cues[a[0]] = {a[1], a[2], 0, 4096, true};
            break;
        case 104:
            vm.speech = a[0] > 0 ? a : nullptr;
            vm.speechDelay = vm.vars[60];
            break;
        case 108:
            if (!NoPlayerControl && Driver1::Flyby::start(a[0], Mission.message_timer[0])) {
                Mission.message_timer[0] = 0; // The title is presented by the flyby.
                ++vm.pc;
                return false;
            }
            break;
        case 113: {
            const int slot = a[1] == 23 ? vm.lead : unsigned(a[1]) < std::size(vm.parked) ? vm.parked[a[1]] : -1;
            if (a[0] == 0 && slot >= 0 && car_data[slot].controlType != CONTROL_TYPE_NONE) {
                const auto& t = car_data[slot];
                saveCondition(targetCondition(), t);
                carriedTarget() = {
                    1,           t.hd.where.t[0], t.hd.where.t[2], t.hd.direction, residentCarModels[t.ap.model],
                    t.ap.palette};
            }
            break;
        }
        case 114: {
            const auto& t = carriedTarget();
            if (a[0] == 0 && t.valid) {
                vm.parked[0] = carAt(t.x, t.z, t.heading, t.model, t.colour);
                // A restored mission car can have police livery without belonging to a roadblock.
                if (vm.parked[0] >= 0) {
                    auto& escort = car_data[vm.parked[0]];
                    escort.controlFlags &= ~CONTROL_FLAG_COP_SLEEPING;
                    restoreCondition(escort, targetCondition());
                }
            }
            break;
        }
        }
        ++vm.pc;
        if (!vm.vars[45]) return false;
    }
    return false;
}
static void displayStoryClock() {
    Mission.timer[0].count = int(int64_t(vm.clock) * MR_TIMER::unitsPerSecond / clockUnitsPerSecond);
}

bool depleteChaseTarget() {
    if (vm.objective != Objective::chase && vm.objective != Objective::damageCar) return false;
    const auto& target = vm.targets[vm.linked];
    const int slot = target.car;
    if (!target.active || unsigned(slot) >= MAX_CARS || slot == MainPlayer.playerCarId) return false;
    auto& car = car_data[slot];
    if (car.controlType == CONTROL_TYPE_NONE || car.controlType == CONTROL_TYPE_PLAYER) return false;
    if (vm.objective == Objective::chase && slot != vm.lead) return false;
    if (slot == vm.gangCar && car.inform != &MissionTargets[vm.linked].s.target_flags) return false;
    const int threshold = vm.vars[31];
    if (threshold <= 0 || threshold > UINT16_MAX) return false;
    if (car.totalDamage < threshold) car.totalDamage = threshold;
    return true;
}

bool protectedCar(int slot) {
    if (!current || slot < 0) return false;
    // Losing the gang car is part of the objective, and the script fails the mission when it goes.
    if (slot == vm.gangCar) return false;
    for (unsigned i = 0; i < std::size(vm.targets); ++i) {
        const auto& t = vm.targets[i];
        // Bait for a Trap clears the marker but keeps watching the pursuer in slot zero.
        if (t.car == slot && (t.active || (i == 0 && vm.vars[71]))) return true;
    }
    return false;
}

void forgetCar(int slot) {
    if (!current) return;
    for (int& parked : vm.parked)
        if (parked == slot) parked = -1;
}

void resetTimer() {
    if (gCurrentMissionNumber == interview) {
        D1Garage_ResetTimer();
    } else if (vm.objective == Objective::chase && !vm.clockRunning && Driver1::chaseFramesLeft() > 0) {
        Driver1::resetChaseTimer();
        displayChaseClock();
    } else {
        vm.clock = vm.countUp ? 0 : vm.clockStart;
        displayStoryClock();
    }
}

bool step() {
    if (Driver1::Flyby::active()) return false;
    const bool complete = runMissionTick();
    if (!complete && vm.clockRunning && Mission.gameover_delay < 0) {
        if (vm.countUp) vm.clock = std::min(3600 * clockUnitsPerSecond, vm.clock + clockUnitsPerTick);
        else if (vm.clock > 0) vm.clock = std::max(0, vm.clock - clockUnitsPerTick);
        else {
            vm.clockRunning = false;
            SetMissionFailed(FAILED_OUTOFTIME);
        }
        displayStoryClock();
    }
    return complete;
}
} // namespace Driver1Story
