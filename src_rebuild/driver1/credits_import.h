#pragma once
#include <cstdint>
#include <filesystem>

namespace Driver1 {
// RAM addresses in one pressing of SLUS_008.42: the GameLaunch entry that the credits
// request replaces, the game state, the frame tick and the car and traffic tables.
struct CreditProgram { uint32_t launch, gameState, tick, cars, traffic; };
void importCreditDrive(int disc, const std::filesystem::path& work, int frames, const CreditProgram& program);
}
