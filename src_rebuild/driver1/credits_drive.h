#pragma once
#include <array>
#include <cstdint>

namespace Driver1 {
// One 30 Hz frame of the US credits drive, generated from the owner's disc.
// Slot zero is Tanner. Slots 1..22 are the original civilian slots.
struct CreditCar {
    std::int32_t position[3];
    std::int16_t rotation[4];
    std::int16_t heading, steer, speed, wheelSpeed;
    std::uint8_t model, palette, compression[4];
    std::uint16_t damage;
};
static_assert(sizeof(CreditCar) == 36);
using CreditFrame = std::array<CreditCar, 23>;
constexpr unsigned char absentCreditCar = 255;
}
