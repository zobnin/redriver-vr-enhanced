#pragma once
#include <array>
#include <cstdint>

namespace SkyReflection {
constexpr int width = 128, height = 32;
using Pixels = std::array<std::array<uint8_t, 3>, width * height>;
void update(const Pixels& pixels);
void bind(unsigned program);
void release();
}
