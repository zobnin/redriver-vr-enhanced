#include "driver2.h"
#include "taxi.h"
#include "C/cars.h"
#include "C/convert.h"
#include "C/dr2roads.h"
#include "C/felony.h"
#include "C/gamesnd.h"
#include "C/objcoll.h"
#include <algorithm>

namespace Driver1Story {
int TaxiScare::score(const CAR_DATA& car) {
    // Original SLUS-00842 stunt table. Duration and diminishing returns are
    // tracked separately for each stunt, even when several happen together.
    constexpr int duration[] = {0, 20, 20, 35, 0, 0, 0, 20, 0, 0, 20};
    const auto& p = car.hd.where.t;
    VECTOR position{p[0], p[1], p[2]};
    const int speed = car.hd.speed, yaw = ABS(car.st.n.angularVelocity[1]);
    const bool nearCar = speed > 90 && std::any_of(car_data, car_data + MAX_CARS, [&](const CAR_DATA& other) {
                             if (&other == &car || other.controlType == CONTROL_TYPE_NONE) return false;
                             const int64_t dx = p[0] - other.hd.where.t[0];
                             const int64_t dy = p[1] - other.hd.where.t[1];
                             const int64_t dz = p[2] - other.hd.where.t[2];
                             return dx * dx + dy * dy + dz * dz < 500 * 500;
                         });
    const bool active[] = {speed > 180,
                           yaw > 0xfa000,
                           car.hd.wheel_speed < -0x64000 && yaw > 0xc8000,
                           yaw > 0x12c000,
                           previousDamage >= 0 && car.totalDamage > previousDamage,
                           p[1] > MapHeight(&position) + 204,
                           pedJump,
                           speed > 120 && felonyData.occurrenceDelay[8].current > 0,
                           nearCar,
                           speed > 90 && !CellEmpty(&position, 580, true),
                           car.wheelspin || ABS(car.hd.rear_vel) > 16000};
    previousDamage = car.totalDamage;
    pedJump = false;
    int points = 0;
    for (size_t i = 0; i < awards.size(); ++i) {
        if (!active[i]) {
            ticks[i] = 0;
            continue;
        }
        if (++ticks[i] < duration[i]) continue;
        ticks[i] = 0;
        if (awards[i] < 11) continue;
        points += awards[i];
        awards[i] /= 2;
        PlaySpeech(&gSpeechQueue, 100 + Random2(0) % 7);
    }
    return points;
}
} // namespace Driver1Story
