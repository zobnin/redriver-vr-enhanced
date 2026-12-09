#include "driver2.h"
#include "roadblock.h"
#include "story.h"
#include "C/cars.h"
#include "C/civ_ai.h"
#include "C/convert.h"
#include "C/cosmetic.h"
#include "C/dr2roads.h"
#include "C/mission.h"
#include "C/objcoll.h"
#include "C/players.h"

namespace Driver1 {
namespace {
constexpr int laneWidth = 1500, rowGap = 950;

bool placeCruiser(VECTOR position, int direction, int model) {
    const auto& chassis = car_cosmetics[3];
    position.vy = MapHeight(&position) - chassis.wheelDisp[0].vy;
    const auto& box = chassis.colBox;
    const int parkedClearanceSq = 4 * (box.vx * box.vx + box.vz * box.vz);
    for (const CAR_DATA* car = car_data; car < car_data + MAX_CARS; ++car) {
        if (!car->controlType || ABS(position.vy - car->hd.where.t[1]) > box.vy + car->ap.carCos->colBox.vy)
            continue;
        // The original reserves 2000 units around traffic before placing a block.
        // Between cruisers, clearance is the sum of their bounding radii.
        const int clearanceSq = IS_ROADBLOCK_CAR(car) ? parkedClearanceSq : 2000 * 2000;
        const int64_t dx = position.vx - car->hd.where.t[0], dz = position.vz - car->hd.where.t[2];
        if (dx * dx + dz * dz <= clearanceSq) return false;
    }
    if (QuickBuildingCollisionCheck(&position, direction, box.vz, box.vx, box.vz)) return false;
    LONGVECTOR4 spawn{position.vx, position.vy, position.vz};
    return CreateStationaryCivCar(direction, 0, 0, &spawn, model, 0, CONTROL_FLAG_COP_SLEEPING) >= 0;
}
} // namespace

bool placeRoadblock(const VECTOR& centre, int across, int lanes, int model) {
    if (lanes < 1 || Driver1Story::nearRoadblockDestination(centre.vx, centre.vz,
            lanes * laneWidth / 2 + rowGap + car_cosmetics[3].colBox.vz)) return false;
    const int sn = RSIN(across), cs = RCOS(across);
    const int dx = MainPlayer.pos[0] - centre.vx, dz = MainPlayer.pos[2] - centre.vz;
    const int ahead = int64_t(dx) * cs - int64_t(dz) * sn > 0 ? -1 : 1;
    bool placed = false;
    uint32_t seed = Random2(0);
    const int rows = gCopDifficultyLevel ? 2 : 1;
    for (int row = 0; row < rows; ++row) {
        for (int i = 0; i < lanes - row && numCivCars < maxCivCars; ++i) {
            const int side = (2 * i + 1 + row - lanes) * (laneWidth / 2);
            const int along = ahead * row * rowGap;
            const int x = centre.vx + FIXEDH(side * sn + along * cs);
            const int z = centre.vz + FIXEDH(side * cs - along * sn);
            seed = RAND(seed);
            const int turn = seed >> 16;
            const int angle = row ? across + (gCopDifficultyLevel == 1 ? 1024 * ahead : 0) + 64 - (turn & 31)
                                  : across + 512 - (turn & 1023);
            if (placeCruiser({x, centre.vy, z}, angle, model)) placed = true;
        }
    }
    return placed;
}
} // namespace Driver1
