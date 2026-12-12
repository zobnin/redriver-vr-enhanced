#include "actor_appearance.h"
#include "driver2.h"
#include "C/camera.h"
#include "C/cars.h"
#include "C/cutscene.h"
#include "C/main.h"
#include "C/map.h"
#include "C/mission.h"
#include "C/players.h"
#include "C/traffic_distances.h"
#include "scenery.h"
#include <array>

namespace QuestAppearance {
unsigned char drawing = 255;
namespace {
std::array<int, MAX_CARS> born;
std::array<unsigned char, MAX_CARS> visibility;
}
void resetCars() {
    born.fill(-1);
    visibility.fill(255);
}
int spawnFrame(int x, int z) {
    if (gInGameCutsceneActive) return -1;
    const int nearSpawnRadius = 40 * CityUnitsPerMetre(GameLevel);
    const float dx = float(x) - MainPlayer.pos[0], dz = float(z) - MainPlayer.pos[2];
    return dx*dx + dz*dz >= float(nearSpawnRadius)*nearSpawnRadius ? FrameCnt : -1;
}
void createdCar(int id) {
    if (unsigned(id) >= born.size()) return;
    const auto& pos = car_data[id].hd.where.t;
    born[id] = spawnFrame(pos[0], pos[2]);
}
unsigned char car(int id) { return unsigned(id) < visibility.size() ? visibility[id] : 255; }

void beginFrame(float fraction) {
    const auto& eye = DriveViewCentre();
    const float clock = FrameCnt - 1 + fraction;
    for (int id = 0; id < MAX_CARS; ++id) {
        const auto& c = car_data[id];
        visibility[id] = 255;
        if (c.controlType == CONTROL_TYPE_NONE || c.controlType == CONTROL_TYPE_PLAYER ||
            id == MainPlayer.cameraCarId || gInGameCutsceneActive) continue;
        const auto& pos = c.hd.where.t;
        const float distance = std::hypot(float(pos[0]-eye.vx), float(pos[2]-eye.vz));
        float amount = QuestHasCity() ? inside(distance, CityViewRadius(GameLevel), 24 * CityUnitsPerMetre(GameLevel)) : 1.f;
        amount = std::min(amount, spawnEntrance(born[id], clock));
        // Only ordinary civilians are retired at the traffic streaming boundary.
        if (c.controlType == CONTROL_TYPE_CIV_AI && !c.inform && id != MainPlayer.targetCarId && MainPlayer.spoolXZ &&
            !HasScriptedTrafficLifetime(id)) {
            const auto& centre = *MainPlayer.spoolXZ;
            const float streamed = std::hypot(float(pos[0]-centre.vx), float(pos[2]-centre.vz));
            const auto distances = CarTrafficDistances(c);
            amount = std::min(amount, inside(streamed, distances.carRange(), 14 * distances.metre()));
        }
        visibility[id] = opacity(amount);
    }
}
}
