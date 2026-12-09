#pragma once
#include <array>
typedef struct _CAR_DATA CAR_DATA;

namespace Driver1Story {
struct TaxiScare {
    std::array<int, 11> awards{100, 100, 100, 150, 200, 150, 75, 50, 100, 100, 50};
    std::array<int, 11> ticks{};
    int previousDamage = -1;
    bool pedJump = false;
    int score(const CAR_DATA& car);
};
}
