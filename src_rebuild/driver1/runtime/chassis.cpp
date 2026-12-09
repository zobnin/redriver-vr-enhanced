#include "driver1/cities.h"
#include "driver2.h"
#include "chassis.h"
#include "surface.h"
#include "C/cars.h"
#include <algorithm>
#include "C/cosmetic.h"
#include "C/glaunch.h"
#include "C/handling.h"
#include "C/mission.h"
#include "C/system.h"

namespace Driver1 {
namespace {
// Layout of the USA executable's cosmetics and chassis contact tables, extracted by importDisc.
struct DiscCar {
    SVECTOR headLight, frontInd, backInd, brakeLight, revLight, exhaust, smoke, fire;
    SVECTOR wheels[4];
    short power, flags;
};
struct DiscCars {
    DiscCar city[6][8];
    SVECTOR contacts[12];
};
static_assert(sizeof(DiscCar) == 100 && sizeof(DiscCars) == 4896);

DiscCars disc;
bool loaded;
bool cargoBody[MAX_CAR_RESIDENT_MODELS]{};
int cameraLift[MAX_CAR_RESIDENT_MODELS]{};

int cityBank() {
    switch (GameLevel) {
    case CITY_FRISCO: return 1;
    case CITY_GARAGE: return 2;
    case CITY_LA: return 3;
    case CITY_NEWYORK: return 4;
    case CITY_NEWCASTLE: return 5;
    default: return 0; // Miami also supplies the desert chassis.
    }
}
} // namespace

void setReplayStartPose(CAR_DATA& car, int heading, int fallbackHeight) {
    // The recorder starts on the city's player chassis, even when a different car replays its inputs.
    const auto& wheels = loaded ? disc.city[cityBank()][0].wheels : car_cosmetics[0].wheelDisp;
    const int axleOffset = wheels[0].vz + wheels[1].vz;
    int height, normal[3];
    const auto& position = car.hd.where.t;
    car.st.n.fposition[1] = (groundContact(position[0], position[2], normal, height) ? height + 163 : fallbackHeight) * 16;
    SetCarSpawnOrientation(car, heading & 4095, axleOffset);
    for (int i = 0; i < 4; ++i)
        car.hd.wheel[i].susCompression = DRIVER1_WHEEL_REST + ((i & 1) ? 1 + axleOffset / 32 : -axleOffset / 32);
    RebuildCarMatrix(&car.st, &car);
}

int followCameraLift(const CAR_DATA& car) {
    const unsigned slot = car.ap.model;
    if (slot >= MAX_CAR_RESIDENT_MODELS || !cameraLift[slot]) return 3 * car.ap.carCos->colBox.vy;
    return ActiveCheats.cheat13 ? cameraLift[slot] / 2 : cameraLift[slot];
}

bool hasCargoBed(int slot) {
    return unsigned(slot) < MAX_CAR_RESIDENT_MODELS && cargoBody[slot];
}

void loadChassis() {
    memset(cargoBody, 0, sizeof(cargoBody));
    memset(cameraLift, 0, sizeof(cameraLift));
    char path[] = "D1PACK1\\CARS.BIN";
    loaded =
        FileExists(path) && LoadfileSeg(path, reinterpret_cast<char*>(&disc), 0, sizeof(disc)) == sizeof(disc);
}

void setupChassis(int slot, int body, int externalModel) {
    cameraLift[slot] = 0;
    MODEL* mesh = gCarCleanModelPtr[slot];
    if (!mesh || !mesh->num_vertices) return;
    // Driver 2 places the chase eye one body height above the roof, then applies
    // its camera offset. Driver 1's shared collision box does not follow the roofline.
    const auto* vertices = GET_MODEL_DATA(SVECTOR, mesh, vertices);
    const auto bounds = std::minmax_element(vertices, vertices + mesh->num_vertices,
        [](const SVECTOR& a, const SVECTOR& b) { return a.vy < b.vy; });
    const int roofY = bounds.first->vy, floorY = bounds.second->vy;
    cameraLift[slot] = (floorY - roofY) - roofY;
    // Body IDs refer to the mesh actually selected, including old packs and mission substitutions.
    cargoBody[slot] = (GameLevel == CITY_FRISCO && body == 10) || (GameLevel == CITY_LA && body == 1);
    auto& car = car_cosmetics[slot];
    int bank = cityBank();
    int row = chassisRow(body);
    if (GameLevel == CITY_GARAGE && body == Driver1::garageParkedModel) {
        bank = 3; // The importer borrowed PLAYER1LA for the second parked car.
        row = 0;
    }
    car.cog = {};
    if (loaded && unsigned(row) < 8) {
        const auto& native = disc.city[bank][row];
        car.headLight = native.headLight;
        car.frontInd = native.frontInd;
        car.backInd = native.backInd;
        car.brakeLight = native.brakeLight;
        car.revLight = native.revLight;
        car.exhaust = native.exhaust;
        car.smoke = native.smoke;
        car.fire = native.fire;
        memcpy(car.wheelDisp, native.wheels, sizeof(car.wheelDisp));
        memcpy(car.cPoints, disc.contacts, sizeof(car.cPoints));
        car.powerRatio = native.power;
    } else {
        // Older user packs did not extract CARS.BIN. Keep the native body and
        // convert the donor contacts and attachments to the same world units.
        auto scale = [](SVECTOR& v) {
            v.vx = Driver1Length(v.vx);
            v.vy = Driver1Length(v.vy);
            v.vz = Driver1Length(v.vz);
        };
        for (auto& v : car.wheelDisp)
            scale(v);
        for (auto& v : car.cPoints)
            scale(v);
        SVECTOR* lights[] = {&car.headLight, &car.frontInd, &car.backInd, &car.brakeLight,
                             &car.revLight,  &car.exhaust,  &car.smoke,   &car.fire};
        for (auto* v : lights)
            scale(*v);
        car.powerRatio = 4096;
    }
    // The PS1 vehicle-to-vehicle test uses the same half-extents for each chassis.
    car.colBox = {186, 90, 520};
    car.wheelSize = 70;
    car.twistRateX = car.twistRateY = 110;
    car.twistRateZ = 550;
    car.mass = car.traction = 4096;
    FixCarCos(&car, externalModel);
}
} // namespace Driver1
