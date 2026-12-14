#include "cabin_test.h"
#include "driver2.h"
#include "drive.h"
#include "scenery.h"
#include "world_quad.h"
#include "C/camera.h"
#include "C/cars.h"
#include "C/civ_ai.h"
#include "C/dr2roads.h"
#include "C/draw.h"
#include "C/mission.h"
#include "C/system.h"
#include <algorithm>
#include <cmath>

namespace CabinTest {
namespace {
// Use a flat concrete apron in Chicago so the cars, doors, lighting and
// mirrors all run in the normal driving simulation. Both rows face the aisle.
constexpr int centreX = -185472, centreZ = -150624;
struct Bay {
    int x, z, heading, palette;
};
constexpr Bay bay(int i) {
    return {centreX + (i % 3 - 1) * 1120, centreZ + (i < 3 ? -1280 : 1280),
            i < 3 ? 0 : 2048, i == 1 || i == 2 || i == 4 ? i : 0};
}
static_assert(bays == MAX_CAR_RESIDENT_MODELS);
int paintY;

void stripe(int x, int z, int width, int length, unsigned colour) {
    if (!QuestEyeSphereInView({x, paintY, z}, std::max(width, length))) return;
    auto eye = [&](int dx, int dz) -> QuestEyePoint {
        const auto& m = inv_camera_matrix.m;
        auto axis = [&](int row) {
            return (m[row][0] * float(x + dx - camera_position.vx) +
                    m[row][1] * float(paintY - camera_position.vy) +
                    m[row][2] * float(z + dz - camera_position.vz)) / ONE;
        };
        return {axis(0), axis(1), axis(2)};
    };
    const int w = width / 2, h = length / 2;
    auto& q = QuestAddWorldQuad(current->ot + std::clamp(int(eye(0, 0).z / 8), 1, OTSIZE - 3));
    q.points[0] = eye(-w, -h);
    q.points[1] = eye(w, -h);
    q.points[2] = eye(w, h);
    q.points[3] = eye(-w, h);
    q.tpage = questFlatPage;
    q.tag.pad0 = colour >> 16;
    q.tag.pad1 = colour >> 8;
    q.tag.pad2 = colour;
}
}

void prepare() {
    // Load the school bus in the special slot alongside the five standard cars.
    residentCarModels[SPECIAL_CAR_SLOT] = 10;
    const int i = startBay();
    const auto b = bay(i);
    auto& start = *PlayerStartInfo[0];
    start.model = residentCarModels[i];
    start.palette = b.palette;
    start.rotation = b.heading;
    start.position.vx = b.x;
    start.position.vz = b.z;
}

void parkCars() {
    VECTOR p{centreX, 0, centreZ};
    paintY = -MapHeight(&p) - 2;
    for (int i = 0; i < bays; ++i) {
        if (i == startBay()) continue;
        const auto b = bay(i);
        LONGVECTOR4 pos{b.x, 0, b.z};
        const int id = CreateStationaryCivCar(b.heading, 0, 0, &pos, residentCarModels[i], b.palette,
                                              CONTROL_FLAG_PLAYER_START_CAR, i);
        // The parked patrol car is an unlocked exhibit, never a roadblock.
        if (id >= 0) car_data[id].controlFlags &= ~CONTROL_FLAG_COP_SLEEPING;
    }
}

void drawMarkings() {
    constexpr unsigned white = 0xd8d8d0, yellow = 0xe6ae44;
    // Seven-segment bay numbers face someone walking down the middle.
    constexpr int digits[bays] = {0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d};
    constexpr int segments[][4] = {
        {0, 96, 96, 16}, {48, 48, 16, 80}, {48, -48, 16, 80}, {0, -96, 96, 16},
        {-48, -48, 16, 80}, {-48, 48, 16, 80}, {0, 0, 96, 16}
    };
    for (int i = 0; i < bays; ++i) {
        const auto b = bay(i);
        const int side = b.z > centreZ ? 1 : -1;
        for (int dx : {-414, 414}) stripe(b.x + dx, b.z, 16, 1792, white);
        stripe(b.x, b.z + side * 888, 812, 16, white);
        for (int j = 0; j < 7; ++j) {
            if (!(digits[i] & (1 << j))) continue;
            const auto& s = segments[j];
            stripe(b.x + side * s[0], centreZ + side * (228 + s[1]), s[2], s[3], yellow);
        }
    }
    // One perceived metre per tick, with longer marks at five metres.
    const float metre = DriveView::firstPersonScale * CityUnitsPerMetre(city);
    for (int i = -10; i <= 10; ++i)
        stripe(centreX + std::lround(i * metre), centreZ, 12, i % 5 ? 64 : 144, white);
}
}
