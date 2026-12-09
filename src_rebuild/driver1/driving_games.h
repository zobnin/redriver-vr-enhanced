#pragma once
#include "cities.h"
#include <cstdint>

namespace Driver1 {
// Script indices on the PS1 disc are stable across retries and saved replays.
constexpr int gameBase = 1000;
constexpr bool drivingGame(int mission) {
    int n = mission - gameBase;
    return (n >= 56 && n < 88) || (n >= 106 && n < 114);
}
constexpr int gameCity(int n) {
    if (n >= 106) return CITY_TRAIN;
    if (n < 60) return CITY_MIAMI + n - 56;
    if (n < 76) return CITY_MIAMI + (n - 60) % 8 / 2;
    if (n < 80) return CITY_MIAMI + n - 76;
    return CITY_MIAMI + (n - 80) / 2;
}
struct GamePoint { int32_t x, z, radius; };
struct DrivingGame {
    uint32_t version = 2;
    int32_t script{}, x{}, z{}, heading{}, seconds{}, heat{}, cops{}, minimumCops{};
    int32_t copSpeed = 4096, copPower = 4096, damage = 22000, targetDamage = 15000;
    int32_t ambushX{}, ambushZ{}, ambushHeading{}, laps{}, count{};
    GamePoint points[100]{};
    char instruction[64]{}, finish[64]{};
    int32_t chaseCar = 2, chaseColour = 3; // All eight original Pursuit courses in version 1 packs.
};
}
