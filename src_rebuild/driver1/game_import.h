#pragma once
#include "driving_games.h"
#include "mission_rules.h"
#include <vector>
namespace Driver1 {
DrivingGame readDrivingGame(const std::vector<unsigned char>& archive, int script,
                            PoliceRules* police = nullptr, ChaseRange* range = nullptr);
}
