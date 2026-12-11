#include "driver2.h"
#include "story.h"
#include "metro.h"
#include "monorail.h"
#include "surface.h"
#include "cargo.h"
#include "C/players.h"
#include "C/cars.h"
#include "C/camera.h"
#include "C/convert.h"
#include "C/debris.h"
#include "C/draw.h"
#include "C/dr2roads.h"
#include "C/map.h"
#include "C/mission.h"
#include "C/models.h"
#include "C/system.h"
#include "rigid_render_pose.h"
#include "scenery.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>
#include <cstring>
#include <vector>

namespace {
struct Route {
    short speed, height;
    XYPAIR points[Driver1::MonorailPath::capacity];
};
static_assert(offsetof(Route, points) == 4 && sizeof(XYPAIR) == 8);
// Both the monorail and streetcar meshes are built along local X.
constexpr int railModelYaw = -1024;
enum class Service { other, missionTrain, shuttle };
struct Train {
    Driver1::MonorailPath path;
    double travel{};
    bool shuttle{};
    int halfWheelbase{};
    int pitch{};
};

struct Vehicle {
    Route route{};
    int count{}, from{}, to{1}, heading{}, modelIndex{-1};
    double along{};
    VECTOR_NOPAD position{};
    RigidRenderPose previous{}, frame{};

    std::optional<Train> train;

    bool load(const char* file, Service service = Service::other) {
        *this = Vehicle{};
        char path[64];
        snprintf(path, sizeof(path), "D1PACK1\\EVENTS\\%s.BIN", file);
        if (!FileExists(path)) return false;
        const int length = LoadfileSeg(path, reinterpret_cast<char*>(&route), 0, sizeof(route));
        if (length < 20 || (length - 4) % 8 || route.speed <= 0) return false;
        count = (length - 4) / 8;
        if (service != Service::other) {
            train.emplace();
            if (!train->path.build(route.points, count)) {
                count = 0;
                train.reset();
                return false;
            }
            train->shuttle = service == Service::shuttle;
        }
        position = {route.points[0].x, route.height, route.points[0].y};
        heading = ratan2(route.points[1].x - position.vx, route.points[1].y - position.vz);
        rememberPose();
        prepareFrame(1.f);
        return true;
    }

    void placeOnRails() {
        const auto p = train->path.sample(train->travel, train->shuttle);
        position = {p.x, route.height, p.z};
        heading = p.heading;
        if (!train->halfWheelbase) return;
        const int dx = FIXEDH(train->halfWheelbase * RSIN(heading));
        const int dz = FIXEDH(train->halfWheelbase * RCOS(heading));
        auto railY = [&](int x, int z) {
            int normal[3], height;
            if (Driver1::groundContact(x, z, normal, height)) return -height;
            VECTOR point{x, 0, z};
            return -MapHeight(&point);
        };
        const int front = railY(p.x + dx, p.z + dz), back = railY(p.x - dx, p.z - dz);
        position.vy += (front + back) / 2;
        train->pitch = DIFF_ANGLES(0, ratan2(front - back, 2 * train->halfWheelbase));
    }

    void useTramModel(const char* name, int halfWheelbase) {
        if (!train) return;
        modelIndex = FindModelIdxWithName(name);
        train->halfWheelbase = halfWheelbase;
        placeOnRails();
        rememberPose();
        prepareFrame(1);
    }

    RigidRenderPose simulationPose() const {
        return {position, heading, train ? train->pitch : 0};
    }

    void rememberPose() {
        previous = simulationPose();
    }

    void advance() {
        if (train) {
            train->travel += route.speed;
            if (!train->shuttle)
                train->travel = std::min(train->travel, train->path.length());
            placeOnRails();
            return;
        }
        if (!count || to < 0 || to >= count) return;
        along += route.speed;
        for (int i = 0; i < count; ++i) {
            const auto a = route.points[from], b = route.points[to];
            const int dx = b.x - a.x, dz = b.y - a.y;
            const double length = std::hypot(double(dx), double(dz));
            if (length > 0) heading = ratan2(dx, dz);
            if (along < length) {
                position.vx = a.x + int(along * dx / length);
                position.vz = a.y + int(along * dz / length);
                return;
            }
            position.vx = b.x;
            position.vz = b.y;
            along -= length;
            from = to++;
            if (to >= count) return;
        }
    }

    void prepareFrame(float fraction) {
        frame = InterpolateRigidPose(previous, simulationPose(), fraction);
    }

    void draw() const {
        if (modelIndex < 0) return;
        MODEL* mesh = modelpointers[modelIndex];
        const auto& centre = frame.position;
        if (!mesh || !mesh->num_vertices) return;
        const int64_t dx = centre.vx - camera_position.vx, dz = centre.vz - camera_position.vz;
        const int64_t range = CityViewRadius(GameLevel) + mesh->bounding_sphere;
        if (dx * dx + dz * dz > range * range || !QuestEyeSphereInView(centre, mesh->bounding_sphere)) return;
        MATRIX rotation = identity, eye;
        if (frame.pitch) RotMatrixZ(frame.pitch, &rotation);
        RotMatrixY(frame.heading + (train ? railModelYaw : 0), &rotation);
        MulMatrix0(&inv_camera_matrix, &rotation, &eye);
        gte_SetRotMatrix(&eye);
        QuestTranslateScenery(centre);
        QuestDrawRigidMesh(mesh, GetMapSceneryColour());
    }
};
// Objects on the PS1 event lists: Miami's bridge cars, blimp and airliner, the two Los Angeles
// airliners and the speedboat of Case for a Key. PS1 0x31df4 moves them and 0x31844 adds the
// boat's spray; only the flags they use are kept.
struct CityEvent {
    enum : unsigned {
        bankDamping = 0x1, fixedHeading = 0x2, missionHeld = 0x8, restartAtEnd = 0x10, steered = 0x40,
        spray = 0x200, reverseAtEnd = 0x1000, descend = 0x2000, climb = 0x4000,
    };
    // An end delay of 0x7D00 holds the object until its mission starts it.
    static constexpr int heldDelay = 0x7d00;
    static constexpr int startDelay = 100, slowRadius = 6000, slowSpeed = 160, arrivalRadius = 1500;
    static constexpr int landedY = 300, ceilingY = -40000;
    struct Record {
        char model[12];
        uint32_t flags;
        int16_t speed, height, angle[3], endDelay, count, pad;
    };
    static_assert(sizeof(Record) == 32);
    Record record{};
    XYPAIR points[Driver1::MonorailPath::capacity]{};
    int modelIndex{-1}, target{}, speed{}, delay{}, bank{};
    bool waiting{}, reverse{}, finished{};
    VECTOR_NOPAD position{};
    short angle[3]{}; // X, Y and Z rotation; Y is the heading back along the path
    RigidRenderPose previous{}, frame{};

    RigidRenderPose pose() const { return {position, angle[1] + 1024, angle[0], angle[2]}; }

    void restart() {
        position = {points[0].x, record.height, points[0].y};
        speed = record.flags & restartAtEnd ? record.speed : 0;
        target = 1;
        delay = record.endDelay == heldDelay ? heldDelay : startDelay;
        waiting = true;
        finished = false;
        reverse = false;
        bank = 0;
        previous = frame = pose();
    }

    void step() {
        previous = pose();
        const unsigned flags = record.flags;
        if (!waiting) speed = std::min(speed + 1, int(record.speed));
        const int dx = position.vx - points[target].x, dz = position.vz - points[target].y;
        int distance = 10000;
        if (std::abs(dx) <= 10000 && std::abs(dz) <= 10000) distance = int(std::sqrt(double(dx * dx + dz * dz)));
        if (distance < slowRadius && (speed > slowSpeed || waiting)) speed = std::max(speed - 3, 0);
        int heading;
        if (flags & steered) {
            if (target + 1 >= record.count && speed > 40) speed -= 2;
            heading = angle[1];
            if (!delay && !waiting) {
                const int error = 2048 - ((angle[1] - ratan2(dx, dz) + 2048) & 4095);
                bank = bank > error ? std::max(bank - 32, error) : std::min(bank + 32, error);
                heading += bank >> (flags & bankDamping ? 6 : 4);
                angle[0] = bank >> 2;
            }
            // PS1 0x89B64: the hull's sway, indexed by its X and height.
            static constexpr unsigned char sway[32] = {0, 2, 4, 5, 6, 5, 4, 2, 0, 2, 6, 8, 12, 7, 5, 4,
                                                       2, 1, 4, 0, 3, 6, 9, 12, 17, 20, 15, 10, 8, 6, 4, 2};
            angle[2] = sway[((position.vx + position.vy) >> 8) & 31] - (speed >> 1);
            if (!(flags & fixedHeading)) angle[1] = heading;
        } else {
            heading = ratan2(dx, dz) & 4095;
            if (!(flags & fixedHeading)) angle[1] = heading;
        }
        if (delay) --delay;
        else waiting = false;
        heading &= 4095;
        position.vx -= (speed * RSIN(heading)) >> 12;
        position.vz -= (speed * RCOS(heading)) >> 12;
        if (flags & spray && speed > 60) {
            // Spray drifts up from the water 1,000 units astern.
            const int stern = angle[1] & 4095;
            VECTOR wake{position.vx + ((RSIN(stern) * 125) >> 9) + (rand() & 127), (rand() & 63) - 60,
                        position.vz + ((RCOS(stern) * 125) >> 9) + (rand() & 127)};
            VECTOR drift{0, 10, 0};
            Setup_Smoke(&wake, 200, 400, 5, speed - 60, &drift, 0);
        }
        // The descent rate doubles outside the day variant.
        if (!delay && flags & descend) position.vy = std::min(position.vy + (gTimeOfDay == TIME_DAY ? 10 : 20), landedY);
        if (!delay && flags & climb) position.vy = std::max(position.vy - 40, ceilingY);
        if (distance >= arrivalRadius) return;
        target += reverse ? -1 : 1;
        if (target >= 0 && target < record.count) return;
        if (!(flags & (restartAtEnd | reverseAtEnd)) && (speed < 7 || flags & missionHeld)) {
            // Hold at the last point and coast to a stop.
            target -= reverse ? -1 : 1;
            waiting = finished = true;
            delay = record.endDelay;
            return;
        }
        delay = record.endDelay;
        speed = 0;
        if (flags & reverseAtEnd && !(flags & restartAtEnd)) {
            target += reverse ? 2 : -2;
            reverse = !reverse;
        } else restart();
    }

    // A mission's start command (PS1 flag 0x8).
    void start() { delay = 0; }

    void prepareFrame(float fraction) { frame = InterpolateRigidPose(previous, pose(), fraction); }

    void draw() const {
        if (modelIndex < 0) return;
        MODEL* mesh = modelpointers[modelIndex];
        const auto& centre = frame.position;
        if (!mesh || !mesh->num_vertices) return;
        const int64_t dx = centre.vx - camera_position.vx, dz = centre.vz - camera_position.vz;
        const int64_t range = CityViewRadius(GameLevel) + mesh->bounding_sphere;
        if (dx * dx + dz * dz > range * range || !QuestEyeSphereInView(centre, mesh->bounding_sphere)) return;
        MATRIX rotation = identity, eye;
        RotMatrixX(frame.pitch, &rotation);
        RotMatrixZ(frame.roll, &rotation);
        RotMatrixY(frame.heading, &rotation);
        MulMatrix0(&inv_camera_matrix, &rotation, &eye);
        gte_SetRotMatrix(&eye);
        QuestTranslateScenery(centre);
        QuestDrawRigidMesh(mesh, GetMapSceneryColour());
    }
};

std::vector<CityEvent> loadCityEvents(const char* city) {
    std::vector<CityEvent> events;
    char path[64];
    snprintf(path, sizeof(path), "D1PACK1\\EVENTS\\%s.BIN", city);
    if (!FileExists(path)) return events;
    std::vector<char> data(4096);
    const int length = LoadfileSeg(path, data.data(), 0, int(data.size()));
    if (length < 4) return events;
    int count, offset = 4;
    memcpy(&count, data.data(), 4);
    for (int i = 0; i < count; ++i) {
        CityEvent event;
        if (offset + int(sizeof(event.record)) > length) break;
        memcpy(&event.record, data.data() + offset, sizeof(event.record));
        offset += sizeof(event.record);
        const int points = event.record.count;
        if (points < 2 || points > int(std::size(event.points)) || offset + points * 8 > length) break;
        memcpy(event.points, data.data() + offset, points * 8);
        offset += points * 8;
        event.record.model[sizeof(event.record.model) - 1] = 0;
        event.modelIndex = FindModelIdxWithName(event.record.model);
        std::copy_n(event.record.angle, 3, event.angle);
        event.restart();
        events.push_back(event);
    }
    return events;
}
// Case for a Key's speedboat, from the route of US descriptor 0x7A034: flags 0x248, the hull
// turned back along the path (0x800) and held until the mission starts it.
std::optional<CityEvent> loadSpeedboat() {
    Route route{};
    char path[] = "D1PACK1\\EVENTS\\SPEEDBOAT.BIN";
    if (!FileExists(path)) return std::nullopt;
    const int length = LoadfileSeg(path, reinterpret_cast<char*>(&route), 0, sizeof(route));
    if (length < 20 || (length - 4) % 8 || route.speed <= 0) return std::nullopt;
    CityEvent boat;
    boat.record = {"SPEEDBOAT", CityEvent::spray | CityEvent::steered | CityEvent::missionHeld, route.speed, route.height,
                   {0, 2048, 0}, CityEvent::heldDelay, int16_t((length - 4) / 8), 0};
    std::copy_n(route.points, boat.record.count, boat.points);
    std::copy_n(boat.record.angle, 3, boat.angle);
    // The mission script loads before the city; stepEvent finds the model once it is resident.
    boat.restart();
    return boat;
}
Vehicle scripted, metro[6];
std::optional<CityEvent> speedboat;
bool speedboatStarted;
std::vector<CityEvent> cityEvents;
constexpr int hydeStreetPickup = Driver1Story::base + 23;
std::optional<int> roofY;
constexpr int movingPointRadius = 1887436800;
const char* modelName;
int altitude, marker;
bool moving;
} // namespace

namespace Driver1Story {
void resetEvent(int number) {
    modelName = number == base + 47 ? "SPEEDBOAT" : number == base + 12 ? "MONORAIL1"
              : number == base + 19 ? "HELICOPTER" : number == base + 23 ? "TRAM2" : nullptr;
    marker = -1;
    altitude = 0;
    moving = number == base + 23;
    scripted = Vehicle{};
    speedboat.reset();
    speedboatStarted = false;
    roofY.reset();
    if (number == base + 47) speedboat = loadSpeedboat();
    else if (modelName) scripted.load(modelName, number == base + 12 || number == hydeStreetPickup ? Service::missionTrain : Service::other);
}

void activateEventMarker(int slot) {
    marker = slot;
    moving = true;
}

bool eventTargetPosition(const MS_TARGET* target, VECTOR& position) {
    if (!mission(gCurrentMissionNumber) || (!scripted.count && !speedboat) || marker < 0 ||
        target != &MissionTargets[marker] || target->type != Target_Point || target->s.point.radius != movingPointRadius)
        return false;
    const auto& centre = speedboat ? speedboat->frame.position : scripted.frame.position;
    position = {centre.vx, centre.vy + roofY.value_or(0), centre.vz};
    return true;
}

void startEvent() { moving = true; }

void captureEventStep() {
    scripted.rememberPose();
}

void prepareEventFrame(float fraction) {
    scripted.prepareFrame(fraction);
    if (speedboat) speedboat->prepareFrame(fraction);
}

bool eventFinished() {
    if (speedboat) {
        if (speedboat->finished) marker = -1;
        return speedboat->finished;
    }
    if (!scripted.count) return true;
    const bool arrived = scripted.train ? scripted.train->travel >= scripted.train->path.length()
                                        : scripted.to >= scripted.count;
    const bool ready = gCurrentMissionNumber == base + 19 ? altitude >= 6000 : arrived;
    if (ready) marker = -1;
    return ready;
}

void stepEvent() {
    if (!scripted.count && !speedboat) return;
    if (speedboat && speedboat->modelIndex < 0) speedboat->modelIndex = FindModelIdxWithName(speedboat->record.model);
    if (!speedboat && scripted.modelIndex < 0) scripted.modelIndex = FindModelIdxWithName(modelName);
    const int modelIndex = speedboat ? speedboat->modelIndex : scripted.modelIndex;
    if (!roofY && modelIndex >= 0) {
        MODEL* mesh = modelpointers[modelIndex];
        if (mesh && mesh != &dummyModel && mesh->instance_number >= 0)
            mesh = mesh->instance_number < num_models_in_pack ? modelpointers[mesh->instance_number] : nullptr;
        if (mesh && mesh->num_vertices) {
            const auto* vertices = GET_MODEL_DATA(SVECTOR, mesh, vertices);
            roofY = std::min_element(vertices, vertices + mesh->num_vertices,
                [](const SVECTOR& a, const SVECTOR& b) { return a.vy < b.vy; })->vy;
        }
    }
    if (speedboat) {
        // The boat waits at its mooring until the mission starts it.
        if (moving && !speedboatStarted) {
            speedboat->start();
            speedboatStarted = true;
        }
        speedboat->step();
    } else if (moving) {
        scripted.advance();
        if (gCurrentMissionNumber == base + 19 && altitude < 12000) altitude += 20;
        if (altitude) scripted.position.vy = scripted.route.height - altitude;
    }
    if (marker >= 0) {
        // A point command replaces the moving blip with the drop-off location.
        auto& t = MissionTargets[marker];
        if (t.type != Target_Point || t.s.point.radius != movingPointRadius) {
            marker = -1;
            return;
        }
        const auto& centre = speedboat ? speedboat->position : scripted.position;
        t.s.point.posX = centre.vx;
        t.s.point.posZ = centre.vz;
    }
}

void drawEvent() {
    scripted.draw();
    if (speedboat) speedboat->draw();
    if (MainPlayer.playerCarId >= 0) drawCargo(car_data[MainPlayer.playerCarId]);
}
} // namespace Driver1Story

namespace Driver1 {
void initMetro() {
    for (auto& vehicle : metro) vehicle = {};
    cityEvents.clear();
    if (GameLevel == CITY_MIAMI) cityEvents = loadCityEvents("MIAMI");
    if (GameLevel == CITY_LA) {
        cityEvents = loadCityEvents("LA");
        return;
    }
    if (GameLevel == CITY_FRISCO) {
        // The disc has two opposing tracks on each of three streets. Hyde Street
        // Pickup takes control of the second waterfront car for the rendezvous.
        const char* files[] = {"TRAM1", "TRAM2", "TRAM3", "TRAM4", "TRAM5", "TRAM6"};
        for (int i = 0; i < 6; ++i) {
            if (i == 1 && gCurrentMissionNumber == hydeStreetPickup) {
                scripted.useTramModel("TRAM2", 1500);
                continue;
            }
            if (metro[i].load(files[i], Service::shuttle))
                metro[i].useTramModel(i < 2 ? "TRAM2" : "TRAM1", i < 2 ? 1500 : 750);
        }
        return;
    }
    const int mesh = FindModelIdxWithName("MONORAIL1");
    for (int i = 0; i < 2; ++i) {
        bool loaded = metro[i].load(i ? "METRO2" : "METRO1", Service::shuttle);
        // Older packs contain the main line extracted for the story.
        if (!loaded && !i && gCurrentMissionNumber != Driver1Story::base + 12)
            loaded = metro[i].load("MONORAIL1", Service::shuttle);
        if (loaded) metro[i].modelIndex = mesh;
    }
}

void stepMetro() {
    for (auto& vehicle : metro) {
        vehicle.rememberPose();
        vehicle.advance();
    }
    for (auto& event : cityEvents) event.step();
}

void prepareMetroFrame(float fraction) {
    for (auto& vehicle : metro) vehicle.prepareFrame(fraction);
    for (auto& event : cityEvents) event.prepareFrame(fraction);
}

void drawMetro() {
    for (const auto& train : metro) train.draw();
    for (const auto& event : cityEvents) event.draw();
}

int writeTramColliders(CELL_OBJECT* output, int capacity) {
    int count = 0;
    auto append = [&](const Vehicle& vehicle) {
        if (count >= capacity || !vehicle.train || !vehicle.train->halfWheelbase || vehicle.modelIndex < 0) return;
        auto& object = output[count++];
        object = {};
        object.type = vehicle.modelIndex;
        object.pos = vehicle.position;
        object.yang = ((vehicle.heading + railModelYaw) & 4095) >> 6;
    };
    for (const auto& vehicle : metro) append(vehicle);
    append(scripted);
    return count;
}
} // namespace Driver1
